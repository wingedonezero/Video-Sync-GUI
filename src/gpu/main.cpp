// vsg-gpu: the GPU worker. The only program that links torch, and the only
// sources that include its headers. The engine starts it for one task, reads
// its messages (base/worker_protocol.h) and it exits when the task is done.
//
//   vsg-gpu info                  torch's version, whether the GPU is usable, and a
//                                 small transform there and back on the GPU as a self check
//   vsg-gpu correlate <request>   the delay between two pieces of audio, window by
//                                 window (correlate.h)
//
// The other tasks (frame matching, OCR, source separation) are added here as
// they are ported; each is one command.

#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

#include <torch/torch.h>

#include "base/worker_protocol.h"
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
        vsg::worker::send_error(std::string("unknown task ") + argv[1]);
        return 2;
    } catch (const std::exception &e) {
        // torch reports its failures as exceptions; the engine gets the text.
        vsg::worker::send_error(e.what());
        return 1;
    }
}
