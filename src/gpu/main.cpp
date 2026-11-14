// vsg-gpu: the GPU worker. The only program that links torch, and the only
// sources that include its headers. The engine starts it for one task, reads
// its messages (base/worker_protocol.h) and it exits when the task is done.
//
//   vsg-gpu info                  torch's version, whether the GPU is usable, and a
//                                 small transform there and back on the GPU as a self check
//   vsg-gpu correlate <request>   the delay between two pieces of audio, window by
//                                 window (correlate.h)
//   vsg-gpu weights <file>        what a model's weights file holds (checkpoint.h):
//                                 every tensor's name, type, shape and a checksum of
//                                 its numbers, and everything else in it as it is
//
// The other tasks (frame matching, OCR, source separation) are added here as
// they are ported; each is one command.

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <vector>

#include <torch/torch.h>

#include "base/worker_protocol.h"
#include "gpu/checkpoint.h"
#include "gpu/correlate.h"

namespace {

// Everything the GPU needs set before torch first touches it lives here, in
// one place, and nowhere else in the app.
void prepare_gpu_environment() {
    // On a machine with a discrete card and an integrated one, torch must
    // never start on the integrated one (it crashes on the first kernel).
    // The engine passes the configured device; this default is the fallback
    // when the worker is run by hand. An explicit value always wins.
    ::setenv("HIP_VISIBLE_DEVICES", "0", /*overwrite=*/0);
}

int task_info() {
    using vsg::worker::send_log;
    const char *visible = std::getenv("HIP_VISIBLE_DEVICES");
    nlohmann::json result = {{"torch_version", VSG_TORCH_VERSION},
                             {"available", false},
                             {"device_count", 0},
                             {"visible_devices", visible ? visible : ""},
                             {"self_check_error", 0.0}};

    if (!torch::cuda::is_available()) {
        send_log("warning", "torch reports no usable GPU");
        vsg::worker::send_result(result);
        return 0;
    }
    result["available"] = true;
    result["device_count"] = static_cast<int>(torch::cuda::device_count());
    vsg::worker::send_progress(0.5);

    // A real-to-complex transform and back must return the signal it was given.
    torch::NoGradGuard no_grad;
    torch::Device device(torch::kCUDA, 0);
    const int64_t n = 1 << 16;
    torch::Tensor signal = torch::sin(torch::arange(n, torch::kFloat32) * 0.01f).to(device);
    torch::Tensor back = torch::fft::irfft(torch::fft::rfft(signal), n);
    result["self_check_error"] = (back - signal).abs().max().item<double>();
    vsg::worker::send_progress(1.0);
    vsg::worker::send_result(result);
    return 0;
}

// CRC-32 (the zip and zlib one) over a tensor's bytes: a checksum every
// language has at hand.
std::string checksum(const torch::Tensor &tensor) {
    static const auto table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    const torch::Tensor flat = tensor.contiguous();
    const auto *bytes = static_cast<const uint8_t *>(flat.data_ptr());
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < flat.nbytes(); i++) crc = table[(crc ^ bytes[i]) & 0xFF] ^ (crc >> 8);
    char text[9];
    std::snprintf(text, sizeof text, "%08x", crc ^ 0xFFFFFFFFu);
    return text;
}

// A value of the file as JSON. Tensors go to `tensors` under their path
// ("state.encoder.0.conv.weight") and leave their path in their place.
nlohmann::json describe(const vsg::gpu::Checkpoint &file, const vsg::gpu::Value &value, const std::string &path, nlohmann::json &tensors) {
    using vsg::gpu::Value;
    switch (value.kind) {
    case Value::Kind::None: return nullptr;
    case Value::Kind::Bool: return value.boolean;
    case Value::Kind::Int: return value.integer;
    case Value::Kind::Float: return value.number;
    case Value::Kind::Text: return value.text;
    case Value::Kind::Global: return {{"global", value.text}};
    case Value::Kind::Storage: return {{"storage", value.items.size() > 2 ? value.items[2]->text : ""}};
    case Value::Kind::Tuple:
    case Value::Kind::List: {
        nlohmann::json list = nlohmann::json::array();
        for (size_t i = 0; i < value.items.size(); i++) list.push_back(describe(file, *value.items[i], path + "." + std::to_string(i), tensors));
        return list;
    }
    case Value::Kind::Dict: {
        nlohmann::json object = nlohmann::json::object();
        for (const auto &[key, item] : value.pairs) {
            const std::string name = key->kind == Value::Kind::Text ? key->text : describe(file, *key, path, tensors).dump();
            object[name] = describe(file, *item, path.empty() ? name : path + "." + name, tensors);
        }
        return object;
    }
    case Value::Kind::Call:
        if (vsg::gpu::Checkpoint::is_tensor(value)) {
            const torch::Tensor tensor = file.tensor(value);
            std::vector<int64_t> shape(tensor.sizes().begin(), tensor.sizes().end());
            tensors.push_back({{"name", path}, {"dtype", torch::toString(tensor.scalar_type())}, {"shape", shape}, {"checksum", checksum(tensor)}});
            return {{"tensor", path}};
        }
        nlohmann::json call = {{"call", value.items[0]->text}, {"args", describe(file, *value.items[1], path, tensors)}};
        if (value.items.size() > 2) call["state"] = describe(file, *value.items[2], path, tensors);
        return call;
    }
    return nullptr;
}

int task_weights(const char *path) {
    const vsg::gpu::Checkpoint file(path);
    nlohmann::json tensors = nlohmann::json::array();
    nlohmann::json content = describe(file, file.root(), "", tensors);
    vsg::worker::send_result({{"tensors", tensors}, {"content", content}});
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    prepare_gpu_environment();
    if (argc < 2) {
        vsg::worker::send_error("no task given");
        return 2;
    }
    try {
        if (std::strcmp(argv[1], "info") == 0) return task_info();
        if (std::strcmp(argv[1], "correlate") == 0 && argc == 3) return vsg::gpu::task_correlate(argv[2]);
        if (std::strcmp(argv[1], "weights") == 0 && argc == 3) return task_weights(argv[2]);
        vsg::worker::send_error(std::string("unknown task ") + argv[1]);
        return 2;
    } catch (const std::exception &e) {
        // torch reports its failures as exceptions; the engine gets the text.
        vsg::worker::send_error(e.what());
        return 1;
    }
}
