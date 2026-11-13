// Starting the GPU worker (vsg-gpu) for one task and reading what it reports.
// The worker is a program of its own, next to the app: it is the only one
// that links torch, so the app starts and works without torch installed, and
// when the task ends the worker exits, which frees the GPU memory.

#ifndef VSG_ENGINE_GPU_WORKER_H
#define VSG_ENGINE_GPU_WORKER_H

#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "base/error.h"

namespace vsg {

struct GpuWorkerCallbacks {
    std::function<void(double done)> on_progress;
    // The worker's result message, as the JSON text it sent.
    std::function<void(const std::string &json)> on_result;
};

// Runs `vsg-gpu <arguments>` with the GPU pinned to device (unless
// HIP_VISIBLE_DEVICES is already set) and waits for it. The worker's log
// messages become log lines; whatever it or a library prints to standard
// error becomes detail lines. An error is returned when the worker is not
// there, could not be started, crashed, reported a failure or sent no result.
Result<void> run_gpu_worker(const std::vector<std::string> &arguments, int device, const std::atomic<bool> &cancel,
                            const GpuWorkerCallbacks &callbacks);

} // namespace vsg

#endif
