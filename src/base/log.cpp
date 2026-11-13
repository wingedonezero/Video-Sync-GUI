#include "base/log.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace vsg {

namespace {

constexpr off_t kAppLogLimit = 5 * 1024 * 1024;

struct State {
    std::mutex mutex;
    LogSink sink;
    bool verbose = false;
    int app_fd = -1;
    int job_fd = -1;
    int debug_fd = -1;
};

State &state() {
    static State s;
    return s;
}

void write_all(int fd, std::string_view text) {
    while (!text.empty()) {
        ssize_t n = ::write(fd, text.data(), text.size());
        if (n < 0) {
            if (errno == EINTR) continue;
            return; // a log that cannot be written must not take the program down
        }
        text.remove_prefix(static_cast<size_t>(n));
    }
}

std::string plain(const LogLine &line) {
    std::string out;
    if (line.heading) out += "\n=== ";
    if (line.level == LogLevel::Error) out += "ERROR: ";
    if (line.level == LogLevel::Warning) out += "WARNING: ";
    if (!line.source.empty()) out += "[" + line.source + "] ";
    out += line.text;
    if (line.code != Msg::None) out += std::format(" (#{})", number(line.code));
    if (line.heading) out += " ===";
    out += '\n';
    return out;
}

std::string timestamp() {
    auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
    return std::format("{:%Y-%m-%d %H:%M:%S} ", now);
}

void to_terminal(const LogLine &line, bool verbose) {
    if (line.level == LogLevel::Detail && !verbose) return;
    static const bool colour = ::isatty(STDERR_FILENO) == 1;
    std::string text = plain(line);
    if (colour) {
        const char *code = line.level == LogLevel::Error     ? "\033[31m"
                           : line.level == LogLevel::Warning ? "\033[33m"
                           : line.level == LogLevel::Ok      ? "\033[32m"
                           : line.level == LogLevel::Detail  ? "\033[2m"
                                                             : "";
        if (*code) {
            text.pop_back();
            text = std::string(code) + text + "\033[0m\n";
        }
    }
    write_all(STDERR_FILENO, text);
}

Result<int> open_append(const std::string &path) {
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return fail(Msg::None, std::format("cannot open log file {}: {}", path, std::strerror(errno)));
    return fd;
}

void close_fd(int &fd) {
    if (fd >= 0) ::close(fd);
    fd = -1;
}

} // namespace

std::string_view level_name(LogLevel level) {
    switch (level) {
    case LogLevel::Error: return "error";
    case LogLevel::Warning: return "warning";
    case LogLevel::Ok: return "ok";
    case LogLevel::Info: return "info";
    case LogLevel::Detail: return "detail";
    }
    return "info";
}

void log_set_sink(LogSink sink) {
    std::lock_guard lock(state().mutex);
    state().sink = std::move(sink);
}

void log_set_verbose(bool verbose) {
    std::lock_guard lock(state().mutex);
    state().verbose = verbose;
}

Result<void> log_open_app_file(const std::string &path) {
    struct stat st {};
    if (::stat(path.c_str(), &st) == 0 && st.st_size > kAppLogLimit) {
        std::string old = path + ".1";
        ::rename(path.c_str(), old.c_str());
    }
    auto fd = open_append(path);
    if (!fd) return std::unexpected(fd.error());
    std::lock_guard lock(state().mutex);
    close_fd(state().app_fd);
    state().app_fd = *fd;
    return {};
}

Result<void> log_open_job_files(const std::string &path, const std::string &debug_path) {
    auto job = open_append(path);
    if (!job) return std::unexpected(job.error());
    int debug = -1;
    if (!debug_path.empty()) {
        auto d = open_append(debug_path);
        if (!d) {
            ::close(*job);
            return std::unexpected(d.error());
        }
        debug = *d;
    }
    std::lock_guard lock(state().mutex);
    close_fd(state().job_fd);
    close_fd(state().debug_fd);
    state().job_fd = *job;
    state().debug_fd = debug;
    return {};
}

void log_close_job_files() {
    std::lock_guard lock(state().mutex);
    close_fd(state().job_fd);
    close_fd(state().debug_fd);
}

int log_app_fd() { return state().app_fd; }

void log_line(LogLine line) {
    LogSink sink;
    {
        std::lock_guard lock(state().mutex);
        State &s = state();
        std::string text = plain(line);
        bool detail = line.level == LogLevel::Detail;
        if (s.app_fd >= 0 && !detail) write_all(s.app_fd, timestamp() + text);
        if (s.job_fd >= 0 && !detail) write_all(s.job_fd, text);
        if (s.debug_fd >= 0) write_all(s.debug_fd, text);
        if (!s.sink) {
            to_terminal(line, s.verbose);
            return;
        }
        sink = s.sink;
    }
    // Called outside the lock: a sink may log.
    sink(line);
}

void log_error(const Error &error) { log_line({LogLevel::Error, error.code, {}, error.text, false}); }

} // namespace vsg
