#include "engine/gpu_worker.h"

#include <cstdlib>
#include <deque>

#include <unistd.h>

#include <json.hpp>

#include "base/log.h"
#include "base/process.h"

namespace vsg {

namespace {

LogLevel level_from(const std::string &name) {
    if (name == "error") return LogLevel::Error;
    if (name == "warning") return LogLevel::Warning;
    if (name == "ok") return LogLevel::Ok;
    if (name == "detail") return LogLevel::Detail;
    return LogLevel::Info;
}

} // namespace

Result<void> run_gpu_worker(const std::vector<std::string> &arguments, int device, const std::atomic<bool> &cancel,
                            const GpuWorkerCallbacks &callbacks) {
    std::string program = program_dir() + "/vsg-gpu";
    if (::access(program.c_str(), X_OK) != 0)
        return fail(Msg::GpuWorkerMissing,
                    std::format("GPU features are unavailable: the GPU worker is not installed ({}). It is built "
                                "when torch is present (./build.sh torch).",
                                program));

    std::vector<std::string> argv = {program};
    argv.insert(argv.end(), arguments.begin(), arguments.end());

    ProcessOptions options;
    options.cancel = &cancel;
    // An explicit HIP_VISIBLE_DEVICES in the environment wins over the setting.
    if (std::getenv("HIP_VISIBLE_DEVICES") == nullptr)
        options.env.emplace_back("HIP_VISIBLE_DEVICES", std::to_string(device));

    bool got_result = false;
    std::string failure;
    std::deque<std::string> last_lines; // of standard error, for a crash report

    options.on_stdout_line = [&](std::string_view line) {
        nlohmann::json message = nlohmann::json::parse(line, nullptr, /*allow_exceptions=*/false);
        if (!message.is_object() || !message.contains("type") || !message["type"].is_string()) {
            log_msg(Msg::GpuWorkerBadMessage, LogLevel::Warning, "GPU worker: a line that is no message: {}", line);
            return;
        }
        const std::string type = message["type"];
        if (type == "log") {
            log_line({level_from(message.value("level", "info")), Msg::None, "gpu", message.value("text", ""), false});
        } else if (type == "progress") {
            if (callbacks.on_progress) callbacks.on_progress(message.value("done", 0.0));
        } else if (type == "result") {
            got_result = true;
            if (callbacks.on_result) callbacks.on_result(message.dump());
        } else if (type == "error") {
            failure = message.value("text", "the GPU worker reported a failure without a text");
        } else {
            log_msg(Msg::GpuWorkerBadMessage, LogLevel::Warning, "GPU worker: unknown message type '{}'", type);
        }
    };
    options.on_stderr_line = [&](std::string_view line) {
        last_lines.emplace_back(line);
        if (last_lines.size() > 20) last_lines.pop_front();
        log_line({LogLevel::Detail, Msg::None, "gpu", std::string(line), false});
    };

    auto status = run_process(argv, options);
    if (!status) return std::unexpected(status.error());
    if (status->cancelled) return fail(Msg::GpuWorkerFailed, "GPU worker: cancelled");
    if (!failure.empty()) return fail(Msg::GpuWorkerFailed, "GPU worker: " + failure);
    if (!status->ok()) {
        // It died without saying why: its last lines are the only account there is.
        for (const std::string &line : last_lines)
            log_line({LogLevel::Error, Msg::None, "gpu", line, false});
        return fail(Msg::GpuWorkerCrashed, std::format("GPU worker ended abnormally: {}", status->describe()));
    }
    if (!got_result) return fail(Msg::GpuWorkerFailed, "GPU worker ended without a result");
    return {};
}

} // namespace vsg
