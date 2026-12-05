// The models the app uses and does not carry: which files each is made of,
// where each file is fetched from, its size and its SHA-256, and which of
// the app's folders it goes into. And what of a model is on the machine.
//
// The list is this app's own (the Python app got its models through three
// other programs: huggingface_hub, torch.hub and audio-separator). It names
// only what the native code runs:
//
//   ocr          PaddleOCR-VL 1.5: the weights and the tokenizer, from the
//                model's page on Hugging Face, at one fixed revision
//   frame-match  SSCD disc_mixup (video-verified sync's picture model)
//   separation   HTDemucs (source separation before the correlation)
//   speech       Silero VAD (stepping correction: is anyone speaking where
//                a cut falls)
//
// A file is taken for the right one by its size and, when it is hashed, by
// its SHA-256; nothing else is trusted, whatever server sent it.

#ifndef VSG_NET_MODELS_H
#define VSG_NET_MODELS_H

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"

namespace vsg::net {

struct ModelFile {
    std::string name;    // the file's name in the model's folder
    std::string url;     // where it is fetched from; empty for a file the app writes itself
    std::string content; // ... what it writes (a model list of a line)
    int64_t bytes = 0;
    std::string sha256; // 64 hex digits, small letters
};

struct Model {
    std::string id;     // "ocr", "frame-match", "separation", "speech"
    std::string title;  // its name
    std::string use;    // what the app does with it
    std::string source; // where it comes from, for the eye
    std::string folder; // which of the app's folders it goes into: "ocr_model", "frame_models", "separation_models",
                        // "speech_model"
    std::vector<ModelFile> files;
};

// The app's own list.
const std::vector<Model> &builtin_models();
// A list of one's own (a mirror on the local network, a test's server):
// {"models": [{"id", "title", "use", "source", "folder", "files": [{"name",
// "url" or "content", "bytes", "sha256"}]}], "jmdict": [addresses]}. Fails
// with ModelListInvalid. `jmdict`: where the romaji list's dictionary is
// fetched from, when the list says.
struct ModelList {
    std::vector<Model> models;
    std::vector<std::string> jmdict;
};
Result<ModelList> read_model_list(std::string_view json_text);

enum class FileState {
    Missing,
    Partial,   // a fetch was begun and not finished ("<file>.part" is there)
    WrongSize, // a file of that name, of another size
    Present,   // there, of the right size (not hashed)
    Verified,  // ... and of the right SHA-256
    Damaged,   // of the right size and another SHA-256
};
std::string_view
file_state_name(FileState state); // "missing", "partial", "wrong_size", "present", "verified", "damaged"

struct FileStatus {
    ModelFile file;
    std::string path;
    FileState state = FileState::Missing;
    int64_t have = 0; // the bytes that are there (of the file, or of its part)
};

struct ModelStatus {
    Model model;
    std::string folder; // the folder's path
    std::vector<FileStatus> files;
    std::string state;    // "installed", "missing", "incomplete", "damaged"
    std::string said;     // "Installed", "Not downloaded", "1 of 2 files", "Damaged: model.safetensors"
    int64_t bytes = 0;    // all its files together
    int64_t to_fetch = 0; // what a fetch would still bring
    std::string size;     // "1.80 GB"
};
// What of a model is in `folder`. `sha256_of`: a file's SHA-256 (the caller
// hashes: this module has no hash); given, every file of the right size is
// hashed and is Verified or Damaged; not given, it is Present.
ModelStatus model_status(const Model &model, const std::string &folder,
                         const std::function<std::string(const std::string &)> &sha256_of = {});
// The same once the files' states are known (after a fetch).
void sum_up(ModelStatus &status);

// A size for the eye: "1.79 GB", "94.2 MB", "21 bytes".
std::string size_text(int64_t bytes);

} // namespace vsg::net

#endif
