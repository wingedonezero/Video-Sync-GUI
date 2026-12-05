#include "gpu/checkpoint.h"

#include <bit>
#include <cstring>
#include <stdexcept>

namespace vsg::gpu {

namespace {

[[noreturn]] void bad(const std::string &what) {
    throw std::runtime_error("not a PyTorch weights file: " + what);
}

// ---------------------------------------------------------------- the zip archive

struct Bytes {
    const uint8_t *data;
    size_t size;
    uint64_t le(size_t at, int width) const {
        if (at + static_cast<size_t>(width) > size) bad("the archive ends inside a record");
        uint64_t v = 0;
        for (int i = width - 1; i >= 0; i--) v = (v << 8) | data[at + static_cast<size_t>(i)];
        return v;
    }
};

// Every entry of the archive: its name, and where its bytes are. PyTorch
// stores entries as they are (no compression), which is what lets a tensor
// be read straight out of the file.
std::map<std::string, std::pair<size_t, size_t>> read_directory(const Bytes &file) {
    // the end record is the last thing in the file, but for a comment
    if (file.size < 22) bad("too short");
    size_t end = file.size - 22;
    while (file.le(end, 4) != 0x06054b50) {
        if (end == 0 || file.size - end > 22 + 65535) bad("no zip directory");
        end--;
    }
    uint64_t count = file.le(end + 10, 2), offset = file.le(end + 16, 4);
    if (count == 0xFFFF || offset == 0xFFFFFFFF) {
        // an archive past 4 GB or 65,535 entries keeps the real numbers in a second record
        if (end < 20 || file.le(end - 20, 4) != 0x07064b50) bad("the large-archive record is missing");
        const size_t large = static_cast<size_t>(file.le(end - 20 + 8, 8));
        if (file.le(large, 4) != 0x06064b50) bad("the large-archive record is damaged");
        count = file.le(large + 32, 8);
        offset = file.le(large + 48, 8);
    }
    std::map<std::string, std::pair<size_t, size_t>> entries;
    size_t at = static_cast<size_t>(offset);
    for (uint64_t i = 0; i < count; i++) {
        if (file.le(at, 4) != 0x02014b50) bad("the zip directory is damaged");
        const uint64_t method = file.le(at + 10, 2);
        uint64_t size = file.le(at + 24, 4), local = file.le(at + 42, 4);
        const size_t name_len = static_cast<size_t>(file.le(at + 28, 2)),
                     extra_len = static_cast<size_t>(file.le(at + 30, 2));
        const size_t comment_len = static_cast<size_t>(file.le(at + 32, 2));
        const std::string name(reinterpret_cast<const char *>(file.data + at + 46), name_len);
        // sizes and places past 4 GB are in an extra field, in this order
        const uint64_t stored = file.le(at + 20, 4);
        for (size_t x = at + 46 + name_len; x + 4 <= at + 46 + name_len + extra_len;) {
            const uint64_t id = file.le(x, 2), len = file.le(x + 2, 2);
            if (id == 1) {
                size_t field = x + 4;
                if (size == 0xFFFFFFFF) size = file.le(field, 8), field += 8;
                if (stored == 0xFFFFFFFF) field += 8;
                if (local == 0xFFFFFFFF) local = file.le(field, 8);
            }
            x += 4 + static_cast<size_t>(len);
        }
        if (method != 0) bad("the entry " + name + " is compressed");
        const size_t header = static_cast<size_t>(local);
        if (file.le(header, 4) != 0x04034b50) bad("the entry " + name + " is damaged");
        const size_t data =
            header + 30 + static_cast<size_t>(file.le(header + 26, 2)) + static_cast<size_t>(file.le(header + 28, 2));
        if (data + size > file.size) bad("the entry " + name + " runs past the end of the file");
        entries[name] = {data, static_cast<size_t>(size)};
        at += 46 + name_len + extra_len + comment_len;
    }
    return entries;
}

// ---------------------------------------------------------------- the pickle

ValuePtr make(Value::Kind kind) {
    auto v = std::make_shared<Value>();
    v->kind = kind;
    return v;
}

// Reads a pickle of protocol 2 (and the few later instructions PyTorch may
// use) into a tree of values. A pickle is a little program for a stack
// machine: each instruction pushes a value, or builds one from what is on
// the stack. Instructions that would call Python code make a Call value.
ValuePtr read_pickle(const Bytes &p) {
    std::vector<ValuePtr> stack;
    std::vector<size_t> marks;
    std::map<uint64_t, ValuePtr> memo;
    size_t at = 0;
    auto need = [&](size_t n) {
        if (at + n > p.size) bad("the pickle ends inside a value");
    };
    auto text = [&](size_t n) {
        need(n);
        std::string s(reinterpret_cast<const char *>(p.data + at), n);
        at += n;
        return s;
    };
    auto line = [&] {
        const size_t start = at;
        while (at < p.size && p.data[at] != '\n') at++;
        need(1);
        std::string s(reinterpret_cast<const char *>(p.data + start), at - start);
        at++;
        return s;
    };
    auto number = [&](int width) {
        need(static_cast<size_t>(width));
        const uint64_t v = p.le(at, width);
        at += static_cast<size_t>(width);
        return v;
    };
    auto pop = [&] {
        if (stack.empty()) bad("the pickle takes a value that is not there");
        ValuePtr v = stack.back();
        stack.pop_back();
        return v;
    };
    auto pop_mark = [&] {
        if (marks.empty()) bad("the pickle closes a group it never opened");
        const size_t from = marks.back();
        marks.pop_back();
        std::vector<ValuePtr> items(stack.begin() + static_cast<std::ptrdiff_t>(from), stack.end());
        stack.resize(from);
        return items;
    };
    auto push_int = [&](int64_t i) {
        auto v = make(Value::Kind::Int);
        v->integer = i;
        stack.push_back(v);
    };
    auto push_text = [&](std::string s) {
        auto v = make(Value::Kind::Text);
        v->text = std::move(s);
        stack.push_back(v);
    };
    auto tuple_of = [&](std::vector<ValuePtr> items) {
        auto v = make(Value::Kind::Tuple);
        v->items = std::move(items);
        stack.push_back(v);
    };
    while (true) {
        need(1);
        const uint8_t op = p.data[at++];
        switch (op) {
        case 0x80: number(1); break;                               // PROTO
        case '.': return pop();                                    // STOP
        case '(': marks.push_back(stack.size()); break;            // MARK
        case 'N': stack.push_back(make(Value::Kind::None)); break; // NONE
        case 0x88:                                                 // NEWTRUE
        case 0x89: {                                               // NEWFALSE
            auto v = make(Value::Kind::Bool);
            v->boolean = op == 0x88;
            stack.push_back(v);
            break;
        }
        case 'K': push_int(static_cast<int64_t>(number(1))); break;                        // BININT1
        case 'M': push_int(static_cast<int64_t>(number(2))); break;                        // BININT2
        case 'J': push_int(static_cast<int32_t>(static_cast<uint32_t>(number(4)))); break; // BININT
        case 0x8a: { // LONG1: a whole number of n bytes
            const size_t n = static_cast<size_t>(number(1));
            if (n > 8) bad("a whole number longer than 8 bytes");
            need(n);
            uint64_t v = n && (p.data[at + n - 1] & 0x80) ? ~uint64_t{0} : 0;
            for (size_t i = n; i-- > 0;) v = (v << 8) | p.data[at + i];
            at += n;
            push_int(static_cast<int64_t>(v));
            break;
        }
        case 'G': { // BINFLOAT: 8 bytes, the high one first
            need(8);
            uint64_t raw = 0;
            for (int i = 0; i < 8; i++) raw = (raw << 8) | p.data[at + static_cast<size_t>(i)];
            at += 8;
            auto v = make(Value::Kind::Float);
            v->number = std::bit_cast<double>(raw);
            stack.push_back(v);
            break;
        }
        case 'X': push_text(text(static_cast<size_t>(number(4)))); break;  // BINUNICODE
        case 0x8c: push_text(text(static_cast<size_t>(number(1)))); break; // SHORT_BINUNICODE
        case 'T': push_text(text(static_cast<size_t>(number(4)))); break;  // BINSTRING
        case 'U': push_text(text(static_cast<size_t>(number(1)))); break;  // SHORT_BINSTRING
        case 'c': {                                                        // GLOBAL
            auto v = make(Value::Kind::Global);
            const std::string module = line();
            v->text = module + " " + line();
            stack.push_back(v);
            break;
        }
        case ')': tuple_of({}); break;         // EMPTY_TUPLE
        case 't': tuple_of(pop_mark()); break; // TUPLE
        case 0x85:                             // TUPLE1
        case 0x86:                             // TUPLE2
        case 0x87: {                           // TUPLE3
            std::vector<ValuePtr> items(static_cast<size_t>(op - 0x84));
            for (size_t i = items.size(); i-- > 0;) items[i] = pop();
            tuple_of(std::move(items));
            break;
        }
        case ']': stack.push_back(make(Value::Kind::List)); break; // EMPTY_LIST
        case '}': stack.push_back(make(Value::Kind::Dict)); break; // EMPTY_DICT
        case 'a': {                                                // APPEND
            ValuePtr item = pop();
            if (stack.empty() || stack.back()->kind != Value::Kind::List) bad("a value added to what is no list");
            stack.back()->items.push_back(item);
            break;
        }
        case 'e': { // APPENDS
            std::vector<ValuePtr> items = pop_mark();
            if (stack.empty() || stack.back()->kind != Value::Kind::List) bad("values added to what is no list");
            stack.back()->items.insert(stack.back()->items.end(), items.begin(), items.end());
            break;
        }
        case 's':   // SETITEM
        case 'u': { // SETITEMS
            std::vector<ValuePtr> items;
            if (op == 's') {
                ValuePtr value = pop(), key = pop();
                items = {key, value};
            } else {
                items = pop_mark();
            }
            if (stack.empty() || stack.back()->kind != Value::Kind::Dict || items.size() % 2)
                bad("entries set on what is no dict");
            for (size_t i = 0; i < items.size(); i += 2) stack.back()->pairs.emplace_back(items[i], items[i + 1]);
            break;
        }
        case 'q': // BINPUT
        case 'r': // LONG_BINPUT
            if (stack.empty()) bad("the pickle remembers a value that is not there");
            memo[number(op == 'q' ? 1 : 4)] = stack.back();
            break;
        case 'h':   // BINGET
        case 'j': { // LONG_BINGET
            const auto found = memo.find(number(op == 'h' ? 1 : 4));
            if (found == memo.end()) bad("the pickle recalls a value it never remembered");
            stack.push_back(found->second);
            break;
        }
        case 'R': { // REDUCE: call the function below the tuple of its arguments
            ValuePtr args = pop(), callable = pop();
            if (callable->kind == Value::Kind::Global && callable->text == "collections OrderedDict") {
                stack.push_back(make(Value::Kind::Dict)); // an ordered dict is a dict here: both keep their order
                break;
            }
            auto v = make(Value::Kind::Call);
            v->items = {callable, args};
            stack.push_back(v);
            break;
        }
        case 'b': { // BUILD: what an object's attributes are set to
            ValuePtr state = pop();
            if (stack.empty()) bad("attributes set on a value that is not there");
            // (a state dict carries its version notes this way; they are not weights)
            if (stack.back()->kind == Value::Kind::Call) stack.back()->items.push_back(state);
            break;
        }
        case 'Q': { // BINPERSID: a tensor's numbers, kept outside the pickle
            auto v = make(Value::Kind::Storage);
            v->items = pop()->items;
            stack.push_back(v);
            break;
        }
        default:
            bad("pickle instruction " + std::to_string(op) + " at byte " + std::to_string(at - 1) +
                " is not one PyTorch writes");
        }
    }
}

struct StorageType {
    const char *name;
    torch::Dtype dtype;
    size_t bytes;
};
const StorageType kStorageTypes[] = {
    {"torch FloatStorage", torch::kFloat32, 4},
    {"torch HalfStorage", torch::kFloat16, 2},
    {"torch DoubleStorage", torch::kFloat64, 8},
    {"torch LongStorage", torch::kInt64, 8},
    {"torch IntStorage", torch::kInt32, 4},
    {"torch ShortStorage", torch::kInt16, 2},
    {"torch CharStorage", torch::kInt8, 1},
    {"torch ByteStorage", torch::kUInt8, 1},
    {"torch BoolStorage", torch::kBool, 1},
    {"torch BFloat16Storage", torch::kBFloat16, 2},
    {"torch ComplexFloatStorage", torch::kComplexFloat, 8},
};

} // namespace

const Value *Value::find(const std::string &key) const {
    for (const auto &[k, v] : pairs)
        if (k->kind == Kind::Text && k->text == key) return v.get();
    return nullptr;
}

bool Value::is_call_of(const std::string &global) const {
    return kind == Kind::Call && items.size() >= 2 && items[0]->kind == Kind::Global && items[0]->text == global;
}

Checkpoint::Checkpoint(const std::string &path) : file_(path) {
    const Bytes bytes{static_cast<const uint8_t *>(file_.data()), file_.size()};
    entries_ = read_directory(bytes);
    for (const auto &[name, where] : entries_) {
        const size_t slash = name.find('/');
        if (slash != std::string::npos && name.substr(slash) == "/data.pkl") prefix_ = name.substr(0, slash);
    }
    const auto pickle = entries_.find(prefix_ + "/data.pkl");
    if (prefix_.empty() || pickle == entries_.end()) bad("no data.pkl in " + path);
    if (const auto order = entries_.find(prefix_ + "/byteorder"); order != entries_.end()) {
        const std::string said(reinterpret_cast<const char *>(bytes.data + order->second.first), order->second.second);
        if (said != "little") bad("its numbers are stored the other way round (" + said + ")");
    }
    root_ = read_pickle({bytes.data + pickle->second.first, pickle->second.second});
}

torch::Tensor Checkpoint::tensor(const Value &value) const {
    // _rebuild_tensor_v2(storage, offset, size, stride, requires_grad, hooks)
    if (!is_tensor(value)) bad("a value read as a tensor is none");
    const std::vector<ValuePtr> &args = value.items[1]->items;
    if (args.size() < 4 || args[0]->kind != Value::Kind::Storage || args[0]->items.size() < 5)
        bad("a tensor record is incomplete");
    // the storage record: ("storage", type, entry name, where it was, how many numbers)
    const std::vector<ValuePtr> &storage = args[0]->items;
    const StorageType *type = nullptr;
    for (const StorageType &t : kStorageTypes)
        if (storage[1]->text == t.name) type = &t;
    if (!type) bad("numbers of a kind not known (" + storage[1]->text + ")");
    const auto entry = entries_.find(prefix_ + "/data/" + storage[2]->text);
    if (entry == entries_.end()) bad("the numbers of a tensor are missing (" + storage[2]->text + ")");
    std::vector<int64_t> sizes, strides;
    for (const ValuePtr &v : args[2]->items) sizes.push_back(v->integer);
    for (const ValuePtr &v : args[3]->items) strides.push_back(v->integer);
    // the furthest number the tensor reaches must be inside the entry
    int64_t last = args[1]->integer;
    bool empty = false;
    for (size_t i = 0; i < sizes.size(); i++) {
        empty = empty || sizes[i] == 0;
        last += (sizes[i] - 1) * strides[i];
    }
    if (!empty &&
        (args[1]->integer < 0 || last < 0 || static_cast<size_t>(last + 1) * type->bytes > entry->second.second))
        bad("a tensor reaches past its numbers (" + storage[2]->text + ")");
    const uint8_t *data = static_cast<const uint8_t *>(file_.data()) + entry->second.first;
    // (torch wants a pointer it could write through; the file is only read, and the result is a copy)
    void *start = const_cast<uint8_t *>(data) + static_cast<size_t>(args[1]->integer) * type->bytes;
    return torch::from_blob(start, sizes, strides, torch::TensorOptions().dtype(type->dtype)).clone();
}

} // namespace vsg::gpu
