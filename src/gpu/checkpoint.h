// Reading a model's weights from the file PyTorch wrote (torch.save): the
// .th and .ckpt files of the separation models, as they are downloaded. No
// conversion step and no Python: the file is a zip archive (nothing in it
// compressed) holding one Python pickle, which says what the saved object
// was made of, and one entry of raw numbers per tensor.
//
// The pickle is read as plain data: nothing in it is run. Its values come
// back as a tree (numbers, text, lists, dicts); a Python object it would
// have built (a tensor, a Fraction, a class) comes back as "this function
// called with these arguments", and the few kinds the models use are then
// told apart by name.
//
// Covered: what PyTorch itself writes with pickle protocol 2 and what the
// installed models hold. Anything else stops with an error that names it.

#ifndef VSG_GPU_CHECKPOINT_H
#define VSG_GPU_CHECKPOINT_H

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <torch/torch.h>

#include "gpu/input.h"

namespace vsg::gpu {

struct Value;
using ValuePtr = std::shared_ptr<Value>;

struct Value {
    enum class Kind {
        None,
        Bool,
        Int,
        Float,
        Text, // a str (or a Python 2 byte string)
        Tuple,
        List,
        Dict,    // pairs, in the file's order
        Global,  // a name the pickle refers to: text is "module name" ("torch FloatStorage")
        Call,    // an object as pickled: items[0] called with the tuple items[1]; items[2], when there, its state
        Storage, // a tensor's numbers: items are the pickle's storage record
    };
    Kind kind = Kind::None;
    bool boolean = false;
    int64_t integer = 0;
    double number = 0;
    std::string text;
    std::vector<ValuePtr> items;
    std::vector<std::pair<ValuePtr, ValuePtr>> pairs;

    // The value under a text key of a dict; null when it is not there.
    const Value *find(const std::string &key) const;
    // Whether this is a call of the function named ("torch._utils _rebuild_tensor_v2").
    bool is_call_of(const std::string &global) const;
};

class Checkpoint {
  public:
    // Throws std::runtime_error when the file is not what PyTorch writes.
    explicit Checkpoint(const std::string &path);

    const Value &root() const { return *root_; }

    static bool is_tensor(const Value &value) { return value.is_call_of("torch._utils _rebuild_tensor_v2"); }
    // The tensor as it was saved (its own type, on the CPU), copied out of the file.
    torch::Tensor tensor(const Value &value) const;

  private:
    Input file_;
    std::string prefix_;                                       // the archive's top folder
    std::map<std::string, std::pair<size_t, size_t>> entries_; // name -> where its bytes are, how many
    ValuePtr root_;
};

} // namespace vsg::gpu

#endif
