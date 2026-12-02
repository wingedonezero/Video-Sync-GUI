// `vsg-unit app-log <folder>`: writes lines of every kind through
// src/base/log.h, before and after the app log is open, outside and inside
// a command, with and without a job's files, and opens a window's log five
// times. tests/test_folders_and_logs.py reads what ended up in which file.

#include <cstdio>
#include <string>

#include "base/log.h"

int run_log_cases(const char *folder_text) {
    using namespace vsg;
    const std::string folder = folder_text;
    log_set_sink([](const LogLine &) {}); // the front end's side is not what is looked at here

    // before the file is open
    log_text(LogLevel::Warning, "a warning before the file is open");
    log_text(LogLevel::Info, "an info line before the file is open");
    log_text(LogLevel::Detail, "a detail line before the file is open");
    if (!log_open_app_file(folder + "/app.log")) return 1;
    log_app("the first line");
    log_app_ready();

    log_text(LogLevel::Info, "an info line outside a command");
    log_in_command(true);
    log_text(LogLevel::Info, "a command's info line");
    log_text(LogLevel::Ok, "a command's ok line");
    log_text(LogLevel::Detail, "a command's detail line");
    log_step("a command's heading");
    log_msg(Msg::FileUnreadable, LogLevel::Warning, "a command's warning");
    log_error({Msg::FileWriteFailed, "a command's error"});
    log_line({LogLevel::Info, Msg::None, "Lib", "a library's info line", false});
    log_line({LogLevel::Detail, Msg::None, "Lib", "a library's detail line", false});
    log_app("an app line inside a command");
    if (!log_open_job_files(folder + "/job.log", folder + "/debug.log")) return 1;
    log_text(LogLevel::Info, "an info line while a job is open");
    log_text(LogLevel::Detail, "a detail line while a job is open");
    log_text(LogLevel::Warning, "a warning while a job is open");
    log_job_line("a result");
    log_app("an app line while a job is open");
    log_close_job_files();
    log_text(LogLevel::Info, "an info line after the job");
    log_in_command(false);
    log_text(LogLevel::Info, "an info line after the command");

    // a window's log: a file for every start, the newest three kept
    for (int start = 1; start <= 5; ++start) {
        const Result<std::string> path = log_open_session_file(folder + "/starts", "window", 3);
        if (!path) return 1;
        log_app("start {}", start);
        std::printf("%s\n", path->c_str());
    }
    return 0;
}
