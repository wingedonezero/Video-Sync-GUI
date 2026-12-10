// vsg-gpu: the GPU worker. The only program that links torch, and the only
// sources that include its headers. The engine starts it for one task, reads
// its messages (base/worker_protocol.h) and it exits when the task is done.
//
//   vsg-gpu info                  torch's version, whether the GPU is usable, and a
//                                 small transform there and back on the GPU as a self check
//   vsg-gpu correlate <request>   the delay between two pieces of audio, window by
//                                 window (correlate.h)
//   vsg-gpu separate <request>    the vocals of a piece of audio, or everything but them
//                                 (separate.h)
//   vsg-gpu describe <request>    a descriptor for each of a list of pictures, for the
//                                 frame matcher of video-verified sync (describe.h)
//   vsg-gpu describe-session <request>
//                                 the same, batch after batch as they are asked for on
//                                 standard input, the model made ready once
//   vsg-gpu ocr <request>         the text of subtitle pictures, read by PaddleOCR-VL
//                                 (paddle_ocr.h)
//   vsg-gpu ocr-session <request>
//                                 the same, picture after picture as they are asked
//                                 for on standard input, the model made ready once
//   vsg-gpu vad <request>         how likely speech is in each 32 ms of a piece of audio,
//                                 by the Silero model, on the CPU (vad.h)
//   vsg-gpu vad-session <request>
//                                 the same, piece after piece as they are asked for on
//                                 standard input, the model loaded once
//   vsg-gpu compare-session <request>
//                                 two videos' pictures held against each other point by
//                                 point, piece after piece as asked for on standard
//                                 input: no model (compare.h)
//   vsg-gpu htdemucs-forward <request>
//                                 one pass of the HTDemucs network over a block of
//                                 audio, with the value after every stage (htdemucs.h):
//                                 for checking the network against the Python model
//   vsg-gpu weights <file>        what a model's weights file holds (checkpoint.h):
//                                 every tensor's name, type, shape and a checksum of
//                                 its numbers, and everything else in it as it is
//
// Each task is one command.

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include <torch/torch.h>

#include "base/worker_protocol.h"
#include "gpu/checkpoint.h"
#include "gpu/compare.h"
#include "gpu/correlate.h"
#include "gpu/describe.h"
#include "gpu/htdemucs.h"
#include "gpu/paddle_ocr.h"
#include "gpu/separate.h"
#include "gpu/vad.h"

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
nlohmann::json describe(const vsg::gpu::Checkpoint &file, const vsg::gpu::Value &value, const std::string &path,
                        nlohmann::json &tensors) {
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
        for (size_t i = 0; i < value.items.size(); i++)
            list.push_back(describe(file, *value.items[i], path + "." + std::to_string(i), tensors));
        return list;
    }
    case Value::Kind::Dict: {
        nlohmann::json object = nlohmann::json::object();
        for (const auto &[key, item] : value.pairs) {
            const std::string name =
                key->kind == Value::Kind::Text ? key->text : describe(file, *key, path, tensors).dump();
            object[name] = describe(file, *item, path.empty() ? name : path + "." + name, tensors);
        }
        return object;
    }
    case Value::Kind::Call:
        if (vsg::gpu::Checkpoint::is_tensor(value)) {
            const torch::Tensor tensor = file.tensor(value);
            std::vector<int64_t> shape(tensor.sizes().begin(), tensor.sizes().end());
            tensors.push_back({{"name", path},
                               {"dtype", torch::toString(tensor.scalar_type())},
                               {"shape", shape},
                               {"checksum", checksum(tensor)}});
            return {{"tensor", path}};
        }
        nlohmann::json call = {{"call", value.items[0]->text},
                               {"args", describe(file, *value.items[1], path, tensors)}};
        if (value.items.size() > 2) call["state"] = describe(file, *value.items[2], path, tensors);
        return call;
    }
    return nullptr;
}

// The request (JSON in a file):
//   {"weights": "...",              the model's weights file
//    "input": "...", "channels": 2, "samples": N,   32-bit floats, channel after channel
//    "output": "...",               where the stems are written: stem after stem, channel after channel
//    "tap_dir": "..."}              optional: every stage's value is written there, one file each
// The result names every stage with its shape and the checksum of its numbers.
int task_htdemucs_forward(const char *request_path) {
    std::ifstream in(request_path, std::ios::binary);
    if (!in) throw std::runtime_error(std::string("cannot read the request ") + request_path);
    const nlohmann::json request =
        nlohmann::json::parse(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
    const int64_t channels = request.at("channels").get<int64_t>(), samples = request.at("samples").get<int64_t>();
    if (request.contains("memory_share"))
        ::setenv("PYTORCH_ALLOC_CONF",
                 ("per_process_memory_fraction:" + std::to_string(request.at("memory_share").get<double>())).c_str(),
                 0);
    torch::NoGradGuard no_grad;
    const torch::Device device(torch::cuda::is_available() ? torch::kCUDA : torch::kCPU);
    const vsg::gpu::Checkpoint file(request.at("weights").get<std::string>());
    const vsg::gpu::HTDemucs model(file, device);
    // For measurements only: the GPU library's own attention kernel, which the model turns off (htdemucs.cpp).
    if (request.value("attention", "plain") == "kernel") {
        at::globalContext().setSDPUseFlash(true);
        at::globalContext().setSDPUseMemEfficient(true);
    }
    const vsg::gpu::Input input(request.at("input").get<std::string>(),
                                static_cast<size_t>(channels * samples) * sizeof(float));
    const torch::Tensor mix =
        torch::from_blob(const_cast<void *>(input.data()), {1, channels, samples}, torch::kFloat32).to(device);
    std::vector<std::pair<std::string, torch::Tensor>> taps;
    const torch::Tensor out = model.forward(mix, &taps);
    taps.emplace_back("output", out);

    auto write = [](const std::string &path, const torch::Tensor &value) {
        const torch::Tensor flat = value.to(torch::kCPU).contiguous();
        std::ofstream written(path, std::ios::binary | std::ios::trunc);
        written.write(static_cast<const char *>(flat.data_ptr()), static_cast<std::streamsize>(flat.nbytes()));
        if (!written) throw std::runtime_error("cannot write " + path);
    };
    nlohmann::json stages = nlohmann::json::array();
    for (const auto &[name, value] : taps) {
        const torch::Tensor on_cpu = value.to(torch::kCPU);
        stages.push_back({{"name", name},
                          {"shape", std::vector<int64_t>(on_cpu.sizes().begin(), on_cpu.sizes().end())},
                          {"checksum", checksum(on_cpu)}});
        if (request.contains("tap_dir")) write(request.at("tap_dir").get<std::string>() + "/" + name + ".f32", on_cpu);
    }
    if (request.contains("output")) write(request.at("output").get<std::string>(), out);
    vsg::worker::send_result(
        {{"device", device.is_cuda() ? "cuda" : "cpu"}, {"sources", model.sources()}, {"stages", stages}});
    return 0;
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
        if (std::strcmp(argv[1], "separate") == 0 && argc == 3) return vsg::gpu::task_separate(argv[2]);
        if (std::strcmp(argv[1], "describe") == 0 && argc == 3) return vsg::gpu::task_describe(argv[2]);
        if (std::strcmp(argv[1], "describe-session") == 0 && argc == 3) return vsg::gpu::task_describe_session(argv[2]);
        if (std::strcmp(argv[1], "compare-session") == 0 && argc == 3) return vsg::gpu::task_compare_session(argv[2]);
        if (std::strcmp(argv[1], "ocr") == 0 && argc == 3) return vsg::gpu::task_ocr(argv[2]);
        if (std::strcmp(argv[1], "ocr-session") == 0 && argc == 3) return vsg::gpu::task_ocr_session(argv[2]);
        if (std::strcmp(argv[1], "vad") == 0 && argc == 3) return vsg::gpu::task_vad(argv[2]);
        if (std::strcmp(argv[1], "vad-session") == 0 && argc == 3) return vsg::gpu::task_vad_session(argv[2]);
        if (std::strcmp(argv[1], "htdemucs-forward") == 0 && argc == 3) return task_htdemucs_forward(argv[2]);
        vsg::worker::send_error(std::string("unknown task ") + argv[1]);
        return 2;
    } catch (const std::exception &e) {
        // torch reports its failures as exceptions; the engine gets the text.
        vsg::worker::send_error(e.what());
        return 1;
    }
}
