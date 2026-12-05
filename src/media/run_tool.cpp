#include "media/run_tool.h"

#include <algorithm>
#include <deque>

#include "base/log.h"
#include "base/process.h"
#include "base/pytext.h"

namespace vsg::media {

ToolLog tool_log(std::string_view raw, int exit_code, const ToolLogOptions &options) {
    ToolLog out;
    out.output = py::universal_newlines(py::decode_utf8_replace(raw));
    const std::vector<std::string> lines = py::splitlines_keepends(out.output);

    const int tail_ok = options.tail_lines, error_tail = options.error_tail;
    const int progress_step = std::max(1, options.progress_step);
    // The last lines that were not progress lines, for the tails.
    const size_t keep = static_cast<size_t>(std::max({tail_ok, error_tail, 1}));
    std::deque<std::string> tail;

    if (options.compact) {
        int64_t last_progress = -1;
        for (const std::string &line : lines) {
            if (!line.starts_with("Progress: ")) {
                tail.push_back(line);
                if (tail.size() > keep) tail.pop_front();
                continue;
            }
            // "Progress: 42%": the last word without its percent signs. A
            // progress line that does not end in a number is dropped, as the
            // Python app drops it.
            std::string word = py::split(py::strip(line)).back();
            while (!word.empty() && word.back() == '%') word.pop_back();
            const auto percent = py::to_int(word);
            if (!percent) continue;
            if (last_progress < 0 || *percent >= last_progress + progress_step || *percent == 100) {
                out.lines.push_back({std::format("Progress: {}%", *percent), false});
                last_progress = *percent;
            }
        }
    } else {
        for (const std::string &line : lines) out.lines.push_back({py::rstrip_newlines(line), false});
    }

    auto joined_tail = [&](int count) {
        std::string text;
        const size_t from = tail.size() > static_cast<size_t>(count) ? tail.size() - static_cast<size_t>(count) : 0;
        for (size_t i = from; i < tail.size(); i++) text += tail[i];
        return py::rstrip(text);
    };

    if (exit_code != 0) {
        out.lines.push_back({std::format("[!] Command failed with exit code {}", exit_code), true});
        if (options.compact && error_tail > 0 && !tail.empty())
            out.lines.push_back({"[stderr/tail]\n" + joined_tail(error_tail), true});
        return out;
    }
    if (options.compact && tail_ok > 0 && !tail.empty())
        out.lines.push_back({"[stdout/tail]\n" + joined_tail(tail_ok), false});
    return out;
}

Result<std::string> run_tool(const std::vector<std::string> &argv, const ToolLogOptions &options,
                             const std::atomic<bool> *cancel) {
    if (argv.empty()) return fail(Msg::ProcessStartFailed, "no command given");

    std::string pretty;
    for (const std::string &arg : argv) {
        if (!pretty.empty()) pretty += ' ';
        pretty += py::shell_quote(arg);
    }
    log_text(LogLevel::Info, "$ {}", pretty);

    std::string raw;
    ProcessOptions process;
    process.merge_stderr = true;
    process.cancel = cancel;
    process.on_stdout_bytes = [&](std::string_view bytes) { raw.append(bytes); };
    auto status = run_process(argv, process);
    if (!status) {
        log_msg(Msg::ProcessStartFailed, LogLevel::Error, "[!] Failed to execute command: {}", status.error().text);
        return std::unexpected(status.error());
    }
    if (status->cancelled) return fail(Msg::ToolCancelled, std::format("{}: cancelled", py::path_name(argv[0])));

    // Python reports a process a signal killed as the negative signal number.
    const int exit_code = status->exited ? status->code : -status->signal;
    ToolLog log = tool_log(raw, exit_code, options);
    for (ToolLogLine &line : log.lines)
        log_line({line.error ? LogLevel::Error : LogLevel::Info, Msg::None, {}, std::move(line.text), false});
    if (exit_code != 0)
        return fail(Msg::ProcessExitNonZero, std::format("{} failed: {}", py::path_name(argv[0]), status->describe()));
    return std::move(log.output);
}

} // namespace vsg::media
