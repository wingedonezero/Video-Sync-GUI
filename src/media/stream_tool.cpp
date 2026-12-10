#include "media/stream_tool.h"

#include <format>

#include "base/log.h"
#include "base/process.h"
#include "base/pytext.h"

namespace vsg::media {

StreamFailure stream_failure(std::string_view name, std::string_view error_output, int exit_code) {
    StreamFailure failure;
    const std::string text = py::strip(py::decode_utf8_replace(error_output));
    failure.lines.push_back({std::format("[!] Command failed with exit code {}", exit_code), true});
    if (!text.empty()) {
        // The last 2000 characters (not bytes): step back over whole characters.
        size_t start = text.size();
        for (int characters = 0; start > 0 && characters < 2000; characters++) {
            start--;
            while (start > 0 && (static_cast<unsigned char>(text[start]) & 0xC0) == 0x80) start--;
        }
        failure.lines.push_back({"[stderr/tail]\n" + text.substr(start), true});
    }
    failure.message = std::format("{} failed with exit code {}", name, exit_code);
    if (!text.empty()) {
        // The first line, by Python's idea of where a line ends.
        std::string first = py::splitlines_keepends(text).front();
        for (std::string_view ending :
             {"\r\n", "\n", "\r", "\v", "\f", "\x1c", "\x1d", "\x1e", "\xc2\x85", "\xe2\x80\xa8", "\xe2\x80\xa9"})
            if (first.ends_with(ending)) {
                first.resize(first.size() - ending.size());
                break;
            }
        failure.message += ": " + first;
    }
    return failure;
}

Result<void> stream_tool(const std::vector<std::string> &argv, std::string_view name,
                         const std::function<void(std::span<const uint8_t>)> &on_bytes, const std::atomic<bool> *cancel,
                         const std::string &folder, LogLevel said) {
    if (argv.empty()) return fail(Msg::ProcessStartFailed, "no command given");
    std::string pretty;
    for (const std::string &arg : argv) {
        if (!pretty.empty()) pretty += ' ';
        pretty += py::shell_quote(arg);
    }
    log_text(said, "$ {}", pretty);

    std::string error_output;
    ProcessOptions process;
    process.cancel = cancel;
    process.cwd = folder;
    process.on_stdout_bytes = [&](std::string_view bytes) {
        on_bytes({reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size()});
    };
    process.on_stderr_line = [&](std::string_view line) {
        error_output.append(line);
        error_output += '\n';
    };
    const auto status = run_process(argv, process);
    if (!status) {
        log_msg(Msg::ProcessStartFailed, LogLevel::Error, "[!] Failed to execute command: {}", status.error().text);
        return std::unexpected(status.error());
    }
    if (status->cancelled) return fail(Msg::ToolCancelled, std::format("{}: cancelled", name));
    const int exit_code = status->exited ? status->code : -status->signal;
    if (exit_code == 0) return {};
    StreamFailure failure = stream_failure(name, error_output, exit_code);
    for (ToolLogLine &line : failure.lines) log_line({LogLevel::Error, Msg::None, {}, std::move(line.text), false});
    return fail(Msg::ProcessExitNonZero, std::move(failure.message));
}

std::vector<ToolLogLine> binary_run_log(std::string_view error_output, int exit_code) {
    std::vector<ToolLogLine> lines;
    const std::string text = py::strip(py::decode_utf8_replace(error_output));
    if (!text.empty()) lines.push_back({"[ffmpeg stderr] " + text, false});
    if (exit_code != 0) lines.push_back({std::format("[!] Command failed with exit code {}", exit_code), true});
    return lines;
}

Result<void> run_tool_bytes(const std::vector<std::string> &argv,
                            const std::function<void(std::span<const uint8_t>)> &on_bytes,
                            const std::atomic<bool> *cancel) {
    if (argv.empty()) return fail(Msg::ProcessStartFailed, "no command given");
    std::string pretty;
    for (const std::string &arg : argv) {
        if (!pretty.empty()) pretty += ' ';
        pretty += py::shell_quote(arg);
    }
    log_text(LogLevel::Info, "$ {}", pretty);

    std::string error_output;
    ProcessOptions process;
    process.cancel = cancel;
    process.on_stdout_bytes = [&](std::string_view bytes) {
        on_bytes({reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size()});
    };
    process.on_stderr_line = [&](std::string_view line) {
        error_output.append(line);
        error_output += '\n';
    };
    const auto status = run_process(argv, process);
    if (!status) {
        log_msg(Msg::ProcessStartFailed, LogLevel::Error, "[!] Failed to execute command: {}", status.error().text);
        return std::unexpected(status.error());
    }
    if (status->cancelled) return fail(Msg::ToolCancelled, std::format("{}: cancelled", py::path_name(argv[0])));
    const int exit_code = status->exited ? status->code : -status->signal;
    for (ToolLogLine &line : binary_run_log(error_output, exit_code))
        log_line({line.error ? LogLevel::Error : LogLevel::Info, Msg::None, {}, std::move(line.text), false});
    if (exit_code != 0)
        return fail(Msg::ProcessExitNonZero, std::format("{} failed: {}", py::path_name(argv[0]), status->describe()));
    return {};
}

} // namespace vsg::media
