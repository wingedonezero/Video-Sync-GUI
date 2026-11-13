// The log: the one funnel for the program and every library under it. A line
// goes to the sink (the engine installs one and turns lines into events for
// the front ends; with no sink, to the terminal), to the app log file (kept
// between runs) and, while a job is open, to the job's log files.
//
// Levels: error, warning, ok (a step that went fine), info, detail (only in
// the debug log, and on the terminal with -v). Library lines come in through
// log_line() with the library named as source.

#ifndef VSG_BASE_LOG_H
#define VSG_BASE_LOG_H

#include <format>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

#include "base/error.h"
#include "base/msg.h"

namespace vsg {

enum class LogLevel { Error, Warning, Ok, Info, Detail };

std::string_view level_name(LogLevel level);

struct LogLine {
    LogLevel level = LogLevel::Info;
    Msg code = Msg::None;
    std::string source; // the library a line comes from; empty = ours
    std::string text;
    bool heading = false; // a step heading
};

using LogSink = std::function<void(const LogLine &)>;

// Lines to sink instead of the terminal (an empty function: the terminal again).
void log_set_sink(LogSink sink);
// Detail lines on the terminal too (only matters without a sink).
void log_set_verbose(bool verbose);

// The app-wide log: appended to on every run, each line with a timestamp.
// When the file passes 5 MB it is moved to <path>.1 first.
Result<void> log_open_app_file(const std::string &path);

// A job's log (plain text, written as it goes) and, with a non-empty
// debug_path, a second file that also holds every detail line.
Result<void> log_open_job_files(const std::string &path, const std::string &debug_path);
void log_close_job_files();

// One finished line as it is.
void log_line(LogLine line);

// The file descriptor of the app log, or -1: for the crash handler, which
// may only use calls that are safe inside a signal handler.
int log_app_fd();

template <class... Args> void log_msg(Msg code, LogLevel level, std::format_string<Args...> fmt, Args &&...args) {
    log_line({level, code, {}, std::format(fmt, std::forward<Args>(args)...), false});
}
template <class... Args> void log_text(LogLevel level, std::format_string<Args...> fmt, Args &&...args) {
    log_line({level, Msg::None, {}, std::format(fmt, std::forward<Args>(args)...), false});
}
template <class... Args> void log_step(std::format_string<Args...> fmt, Args &&...args) {
    log_line({LogLevel::Info, Msg::None, {}, std::format(fmt, std::forward<Args>(args)...), true});
}
// An Error, as an error line with its number.
void log_error(const Error &error);

} // namespace vsg

#endif
