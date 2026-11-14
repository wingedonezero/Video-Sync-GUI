// `vsg-unit pytext <cases.json>`: runs base/pytext.h on the cases of
// tests/data/pytext.json and prints what each gave, one JSON value per line.
// tests/test_pytext.py compares that with what Python itself gave.
//
// Texts travel as hex of their UTF-8 bytes, so nothing depends on how JSON
// escapes them, and the decoder's input can be bytes that are not UTF-8.

#include <bit>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "base/pycodecs.h"
#include "base/pytext.h"
#include "media/hash.h"

namespace {

using nlohmann::json;

std::string unhex(const std::string &hex) {
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    return out;
}

std::string hexed(const std::string &text) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (unsigned char c : text) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

json hexed_list(const std::vector<std::string> &items) {
    json out = json::array();
    for (const std::string &item : items) out.push_back(hexed(item));
    return out;
}

// A whole number in decimal, up to 128 bits.
__int128 wide(const std::string &text) {
    __int128 value = 0;
    for (char c : text)
        if (c != '-') value = value * 10 + (c - '0');
    return text.starts_with('-') ? -value : value;
}

json run(const json &c) {
    namespace py = vsg::py;
    const std::string op = c["op"];
    if (op == "round_half_even") return py::round_half_even(std::stod(c["in"].get<std::string>()));
    // tests/data/pycodecs.json: the codecs, and the rules the subtitle reader needs
    if (op == "decode_each") {
        // every single byte and every pair of bytes on its own: "!" for a refusal, "=" and the text otherwise
        const py::Codec codec = *py::codec_by_name(c["arg"].get<std::string>());
        vsg::media::Sha256 sum;
        const auto one = [&](const std::string &raw) {
            const auto text = py::decode(raw, codec);
            const std::string line = text ? "=" + *text + "\n" : std::string("!\n");
            sum.update({reinterpret_cast<const uint8_t *>(line.data()), line.size()});
        };
        for (int a = 0; a < 256; a++) one(std::string(1, static_cast<char>(a)));
        for (int a = 0; a < 256; a++)
            for (int b = 0; b < 256; b++) one(std::string{static_cast<char>(a), static_cast<char>(b)});
        return sum.hex();
    }
    if (op == "encode_each") {
        // every character but the surrogates on its own: "!" or "=" and the bytes in hex
        const py::Codec codec = *py::codec_by_name(c["arg"].get<std::string>());
        vsg::media::Sha256 sum;
        for (char32_t cp = 0; cp < 0x110000; cp++) {
            if (cp >= 0xD800 && cp <= 0xDFFF) continue;
            std::string text;
            py::append_utf8(text, cp);
            const auto raw = py::encode(text, codec);
            const std::string line = raw ? "=" + hexed(*raw) + "\n" : std::string("!\n");
            sum.update({reinterpret_cast<const uint8_t *>(line.data()), line.size()});
        }
        return sum.hex();
    }
    if (op == "digits_each") {
        // for every character: its value as a decimal digit ("-" for none) and whether isdigit() accepts it
        vsg::media::Sha256 sum;
        for (char32_t cp = 0; cp < 0x110000; cp++) {
            std::string text;
            py::append_utf8(text, cp);
            const int value = py::decimal_digit(cp);
            // (a surrogate cannot be written as UTF-8 text: it is no digit of either kind)
            const bool surrogate = cp >= 0xD800 && cp <= 0xDFFF;
            const std::string line = (value < 0 ? std::string("-") : std::to_string(value)) + (!surrogate && py::is_digit_text(text) ? "1\n" : "0\n");
            sum.update({reinterpret_cast<const uint8_t *>(line.data()), line.size()});
        }
        return sum.hex();
    }
    const std::string in = unhex(c["in"]);
    if (op == "decode" || op == "encode") { // (their argument is a codec's name, not hex)
        const py::Codec codec = *py::codec_by_name(c["arg"].get<std::string>());
        const auto out = op == "decode" ? py::decode(in, codec) : py::encode(in, codec);
        return out ? json(hexed(*out)) : json(nullptr);
    }
    const std::string arg = c.contains("arg") ? unhex(c["arg"]) : std::string();
    if (op == "is_blank") return py::is_blank(in);
    if (op == "strip") return hexed(py::strip(in));
    if (op == "rstrip") return hexed(py::rstrip(in));
    if (op == "rstrip_newlines") return hexed(py::rstrip_newlines(in));
    if (op == "split") return hexed_list(py::split(in));
    if (op == "splitlines_keepends") return hexed_list(py::splitlines_keepends(in));
    if (op == "shell_quote") return hexed(py::shell_quote(in));
    if (op == "universal_newlines") return hexed(py::universal_newlines(in));
    if (op == "decode_utf8_replace") return hexed(py::decode_utf8_replace(in));
    if (op == "to_float") {
        const auto value = py::to_float(in);
        if (!value) return nullptr;
        if (std::isnan(*value)) return "nan";
        char text[17];
        std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(*value)));
        return std::string(text);
    }
    if (op == "is_digit") return py::is_digit_text(in);
    if (op == "lower_equals") return py::lower_for_compare(in) == arg;
    if (op == "lower_startswith") return py::lower_for_compare(in).starts_with(arg);
    if (op == "splitlines") return hexed_list(py::splitlines(in));
    if (op == "to_int") {
        const auto value = py::to_int(in);
        return value ? json(*value) : json(nullptr);
    }
    if (op == "capitalize_ascii") return hexed(py::capitalize_ascii(in));
    if (op == "upper_ascii") return hexed(py::upper_ascii(in));
    if (op == "lower_ascii") return hexed(py::lower_ascii(in));
    if (op == "path_str") return hexed(py::path_str(in));
    if (op == "path_name") return hexed(py::path_name(in));
    if (op == "path_stem") return hexed(py::path_stem(in));
    if (op == "path_with_suffix") return hexed(py::path_with_suffix(in, arg));
    if (op == "path_join") return hexed(py::path_join(in, arg));
    if (op == "repr_str") return hexed(py::repr_str(in));
    if (op == "round_digits") {
        char text[17];
        const double rounded = py::round_digits(std::bit_cast<double>(std::stoull(in, nullptr, 16)), std::stoi(arg));
        std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(rounded)));
        return std::string(text);
    }
    if (op == "repr_float") return hexed(py::repr_float(std::bit_cast<double>(std::stoull(in, nullptr, 16))));
    if (op == "sum") {
        // the values as 16 hex digits each; the sum the same way
        std::vector<double> values;
        for (size_t i = 0; i + 16 <= in.size(); i += 16) values.push_back(std::bit_cast<double>(std::stoull(in.substr(i, 16), nullptr, 16)));
        char text[17];
        std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(py::sum(values))));
        return std::string(text);
    }
    if (op == "int_true_divide") {
        // both numbers in decimal; the answer as the hex of the double's 8 bytes
        const double value = py::int_true_divide(wide(in), static_cast<int64_t>(wide(arg)));
        char text[17];
        std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(value)));
        return std::string(text);
    }
    return "unknown op " + op;
}

} // namespace

int run_pytext_cases(const char *path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
    for (const json &c : data["cases"]) std::printf("%s\n", run(c).dump().c_str());
    return 0;
}
