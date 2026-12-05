#include "net/models.h"

#include <filesystem>
#include <format>

#include <json.hpp>

namespace vsg::net {

namespace {

using nlohmann::json;

Error invalid(std::string why) {
    return Error{Msg::ModelListInvalid, std::move(why)};
}

bool is_sha256(const std::string &text) {
    if (text.size() != 64) return false;
    for (const char c : text)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

} // namespace

const std::vector<Model> &builtin_models() {
    // Sizes and checksums as published (Hugging Face lists both for its
    // large files; a Demucs file's name ends in the first digits of its
    // SHA-256), and held against the copies the Python app's set-up fetched
    // on the maintainer's machine (2026-12-04): the same, file for file.
    static const std::vector<Model> models = {
        {"ocr",
         "PaddleOCR-VL 1.5",
         "reads image subtitles (OCR)",
         "huggingface.co/PaddlePaddle/PaddleOCR-VL-1.5",
         "ocr_model",
         {{"model.safetensors",
           "https://huggingface.co/PaddlePaddle/PaddleOCR-VL-1.5/resolve/1e5216083435c7851caad5d691ef55aab81b5949/"
           "model.safetensors",
           "", 1917255968, "d557c9d8997ae57ed3b1b33bdf347be878cc335687f32ca105341c16973f8958"},
          {"tokenizer.json",
           "https://huggingface.co/PaddlePaddle/PaddleOCR-VL-1.5/resolve/1e5216083435c7851caad5d691ef55aab81b5949/"
           "tokenizer.json",
           "", 11189060, "c8a215a59183d0d0781adc33bacd3ce6162716f7fd568fb30234a74d69803a7d"}}},
        {"frame-match",
         "SSCD disc_mixup",
         "matches pictures of two videos (video-verified sync)",
         "dl.fbaipublicfiles.com/sscd-copy-detection",
         "frame_models",
         {{"sscd_disc_mixup.torchscript.pt",
           "https://dl.fbaipublicfiles.com/sscd-copy-detection/sscd_disc_mixup.torchscript.pt", "", 98791638,
           "9f26bd4c848cc19b73d2ae92eea6e04886f61a7b764ceb7a13aeee62e6a6db56"}}},
        {"separation",
         "HTDemucs",
         "separates voices from music before the audio is compared (source separation)",
         "dl.fbaipublicfiles.com/demucs",
         "separation_models",
         {{"955717e8-8726e21a.th", "https://dl.fbaipublicfiles.com/demucs/hybrid_transformer/955717e8-8726e21a.th", "",
           84141911, "8726e21a993978c7ba086d3872e7608d7d5bfca646ca4aca459ffda844faa8b4"},
          // the Demucs project's list file for the model: a line, written here
          {"htdemucs.yaml", "", "models: ['955717e8']\n", 21,
           "239c445d0b14454d541ad8bd9bb271c9e536d267e8a4625208744cbb2e7bb66c"}}},
        // The release the Python app pins (v6.2.1). Size and checksum are
        // those of the copy the Python app fetched from this address on the
        // maintainer's machine; the project publishes neither.
        {"speech",
         "Silero VAD 6.2.1",
         "hears whether anyone is speaking where a stepped source is cut (stepping correction)",
         "github.com/snakers4/silero-vad",
         "speech_model",
         {{"silero_vad.jit", "https://github.com/snakers4/silero-vad/raw/v6.2.1/src/silero_vad/data/silero_vad.jit", "",
           2272526, "e1122837f4154c511485fe0b9c64455f7b929c96fbb8d79fbdb336383ebd3720"}}},
    };
    return models;
}

Result<ModelList> read_model_list(std::string_view json_text) {
    const json all = json::parse(json_text, nullptr, /*allow_exceptions=*/false);
    if (all.is_discarded() || !all.is_object() || !all.contains("models") || !all["models"].is_array())
        return std::unexpected(invalid("a model list is a JSON object with a list \"models\""));
    ModelList list;
    const auto text = [](const json &in, const char *key, std::string &into) {
        if (!in.contains(key)) return true;
        if (!in[key].is_string()) return false;
        into = in[key].get<std::string>();
        return true;
    };
    for (const json &one : all["models"]) {
        Model model;
        if (!one.is_object() || !text(one, "id", model.id) || !text(one, "title", model.title) ||
            !text(one, "use", model.use) || !text(one, "source", model.source) || !text(one, "folder", model.folder))
            return std::unexpected(invalid("a model's id, title, use, source and folder are texts"));
        if (model.id.empty()) return std::unexpected(invalid("a model has no id"));
        if (model.folder != "ocr_model" && model.folder != "frame_models" && model.folder != "separation_models" &&
            model.folder != "speech_model")
            return std::unexpected(invalid(
                std::format("the model {} goes into ocr_model, frame_models, separation_models or speech_model; not {}",
                            model.id, model.folder)));
        if (!one.contains("files") || !one["files"].is_array() || one["files"].empty())
            return std::unexpected(invalid(std::format("the model {} has no files", model.id)));
        for (const json &entry : one["files"]) {
            ModelFile file;
            if (!entry.is_object() || !text(entry, "name", file.name) || !text(entry, "url", file.url) ||
                !text(entry, "content", file.content) || !text(entry, "sha256", file.sha256))
                return std::unexpected(invalid(std::format("a file of the model {} is not laid out right", model.id)));
            // (a name, not a path: nothing is written outside the model's folder)
            if (file.name.empty() || file.name.find('/') != std::string::npos || file.name == "." || file.name == "..")
                return std::unexpected(
                    invalid(std::format("a file of the model {} has no name, or a path for one", model.id)));
            if (!entry.contains("bytes") || !entry["bytes"].is_number_unsigned())
                return std::unexpected(invalid(std::format("{} of the model {} has no size", file.name, model.id)));
            file.bytes = entry["bytes"].get<int64_t>();
            if (!is_sha256(file.sha256))
                return std::unexpected(invalid(std::format("{} of the model {} has no SHA-256", file.name, model.id)));
            if (file.url.empty() ? static_cast<int64_t>(file.content.size()) != file.bytes : !file.content.empty())
                return std::unexpected(invalid(
                    std::format("{} of the model {} has an address or its own text of the size named, one of the two",
                                file.name, model.id)));
            model.files.push_back(std::move(file));
        }
        for (const Model &other : list.models)
            if (other.id == model.id) return std::unexpected(invalid(std::format("two models are named {}", model.id)));
        list.models.push_back(std::move(model));
    }
    if (all.contains("jmdict")) {
        if (!all["jmdict"].is_array()) return std::unexpected(invalid("\"jmdict\" is a list of addresses"));
        for (const json &address : all["jmdict"]) {
            if (!address.is_string()) return std::unexpected(invalid("\"jmdict\" is a list of addresses"));
            list.jmdict.push_back(address.get<std::string>());
        }
    }
    return list;
}

std::string_view file_state_name(FileState state) {
    switch (state) {
    case FileState::Missing: return "missing";
    case FileState::Partial: return "partial";
    case FileState::WrongSize: return "wrong_size";
    case FileState::Present: return "present";
    case FileState::Verified: return "verified";
    case FileState::Damaged: return "damaged";
    }
    return "missing";
}

std::string size_text(int64_t bytes) {
    const double size = static_cast<double>(bytes);
    if (bytes >= (int64_t{1} << 30)) return std::format("{:.2f} GB", size / static_cast<double>(int64_t{1} << 30));
    if (bytes >= (int64_t{1} << 20)) return std::format("{:.1f} MB", size / static_cast<double>(int64_t{1} << 20));
    if (bytes >= (int64_t{1} << 10)) return std::format("{:.1f} KB", size / 1024.0);
    return std::format("{} bytes", bytes);
}

void sum_up(ModelStatus &status) {
    size_t there = 0;
    std::string damaged;
    status.bytes = status.to_fetch = 0;
    for (const FileStatus &file : status.files) {
        status.bytes += file.file.bytes;
        const bool good = file.state == FileState::Present || file.state == FileState::Verified;
        there += good;
        if (file.state == FileState::Partial)
            status.to_fetch += file.file.bytes > file.have ? file.file.bytes - file.have : file.file.bytes;
        else if (!good)
            status.to_fetch += file.file.bytes;
        if ((file.state == FileState::Damaged || file.state == FileState::WrongSize) && damaged.empty())
            damaged = file.file.name;
    }
    status.size = size_text(status.bytes);
    if (!damaged.empty()) {
        status.state = "damaged";
        status.said = "Damaged: " + damaged;
    } else if (there == status.files.size()) {
        status.state = "installed";
        status.said = "Installed";
    } else if (there == 0 && status.to_fetch == status.bytes) {
        status.state = "missing";
        status.said = "Not downloaded";
    } else {
        status.state = "incomplete";
        status.said = std::format("{} of {} files", there, status.files.size());
    }
}

ModelStatus model_status(const Model &model, const std::string &folder,
                         const std::function<std::string(const std::string &)> &sha256_of) {
    namespace fs = std::filesystem;
    ModelStatus status;
    status.model = model;
    status.folder = folder;
    for (const ModelFile &file : model.files) {
        FileStatus one;
        one.file = file;
        one.path = (fs::path(folder) / file.name).string();
        std::error_code error;
        if (fs::is_regular_file(one.path, error)) {
            one.have = static_cast<int64_t>(fs::file_size(one.path, error));
            if (error || one.have != file.bytes)
                one.state = FileState::WrongSize;
            else if (!sha256_of)
                one.state = FileState::Present;
            else
                one.state = sha256_of(one.path) == file.sha256 ? FileState::Verified : FileState::Damaged;
        } else if (fs::is_regular_file(one.path + ".part", error)) {
            one.have = static_cast<int64_t>(fs::file_size(one.path + ".part", error));
            one.state = FileState::Partial;
        }
        status.files.push_back(std::move(one));
    }
    sum_up(status);
    return status;
}

} // namespace vsg::net
