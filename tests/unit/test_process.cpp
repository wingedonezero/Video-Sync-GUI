// The process runner (base/process.h), against real child processes.

#include <atomic>
#include <chrono>
#include <csignal>
#include <string>
#include <thread>
#include <vector>

#include "base/process.h"
#include "check.h"

namespace {

struct Captured {
    std::vector<std::string> out, err;
    vsg::ProcessOptions options;
    Captured() {
        options.on_stdout_line = [this](std::string_view line) { out.emplace_back(line); };
        options.on_stderr_line = [this](std::string_view line) { err.emplace_back(line); };
    }
};

} // namespace

TEST(process_lines_and_exit_code) {
    Captured c;
    // A last line without a newline, a CRLF line, and both streams.
    auto status = vsg::run_process(
        {"/bin/sh", "-c", "printf 'one\\ntwo\\r\\nlast'; printf 'problem\\n' >&2; exit 3"}, c.options);
    CHECK(status.has_value());
    if (!status) return;
    CHECK(status->exited);
    CHECK_EQ(status->code, 3);
    CHECK(!status->ok());
    CHECK_EQ(status->describe(), std::string("exit code 3"));
    CHECK_EQ(c.out.size(), size_t{3});
    if (c.out.size() == 3) {
        CHECK_EQ(c.out[0], std::string("one"));
        CHECK_EQ(c.out[1], std::string("two"));
        CHECK_EQ(c.out[2], std::string("last"));
    }
    CHECK_EQ(c.err.size(), size_t{1});
}

TEST(process_large_output_is_not_lost) {
    Captured c;
    auto status = vsg::run_process({"/bin/sh", "-c", "seq 1 200000"}, c.options);
    CHECK(status.has_value() && status->ok());
    CHECK_EQ(c.out.size(), size_t{200000});
    if (c.out.size() == 200000) CHECK_EQ(c.out.back(), std::string("200000"));
}

TEST(process_death_by_signal_is_reported) {
    Captured c;
    auto status = vsg::run_process({"/bin/sh", "-c", "kill -SEGV $$"}, c.options);
    CHECK(status.has_value());
    if (!status) return;
    CHECK(!status->exited);
    CHECK_EQ(status->signal, SIGSEGV);
    CHECK(!status->ok());
    CHECK(status->describe().starts_with("killed by signal 11"));
}

TEST(process_that_cannot_start_is_an_error) {
    auto status = vsg::run_process({"/nonexistent/program"}, {});
    CHECK(!status.has_value());
    if (!status) CHECK(status.error().code == vsg::Msg::ProcessStartFailed);
    CHECK(!vsg::run_process({}, {}).has_value());
}

TEST(process_environment_overrides) {
    Captured c;
    c.options.env = {{"VSG_UNIT_VALUE", "from-override"}, {"PATH", "/usr/bin:/bin"}};
    auto status = vsg::run_process({"/bin/sh", "-c", "echo $VSG_UNIT_VALUE; echo $PATH"}, c.options);
    CHECK(status.has_value() && status->ok());
    CHECK_EQ(c.out.size(), size_t{2});
    if (c.out.size() == 2) {
        CHECK_EQ(c.out[0], std::string("from-override"));
        CHECK_EQ(c.out[1], std::string("/usr/bin:/bin"));
    }
}

TEST(process_cancel_stops_the_child) {
    std::atomic<bool> cancel{false};
    Captured c;
    c.options.cancel = &cancel;
    std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        cancel.store(true);
    });
    auto begin = std::chrono::steady_clock::now();
    auto status = vsg::run_process({"/bin/sh", "-c", "exec sleep 60"}, c.options);
    auto took = std::chrono::steady_clock::now() - begin;
    canceller.join();
    CHECK(status.has_value());
    if (!status) return;
    CHECK(status->cancelled);
    CHECK_EQ(status->signal, SIGTERM);
    CHECK(took < std::chrono::seconds(5));
}

TEST(process_cancel_kills_a_child_that_ignores_the_request) {
    std::atomic<bool> cancel{false};
    Captured c;
    c.options.cancel = &cancel;
    c.options.kill_grace_ms = 300;
    std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        cancel.store(true);
    });
    // The shell ignores SIGTERM and keeps looping; only SIGKILL ends it.
    auto status = vsg::run_process({"/bin/sh", "-c", "trap '' TERM; while :; do sleep 0.05; done"}, c.options);
    canceller.join();
    CHECK(status.has_value());
    if (!status) return;
    CHECK(status->cancelled);
    CHECK_EQ(status->signal, SIGKILL);
}

TEST(find_program_looks_on_path) {
    CHECK_EQ(vsg::find_program("sh").empty(), false);
    CHECK_EQ(vsg::find_program("no-such-program-vsg"), std::string());
    CHECK_EQ(vsg::find_program("/bin/sh"), std::string("/bin/sh"));
    CHECK_EQ(vsg::find_program("/bin/no-such-program-vsg"), std::string());
    CHECK(!vsg::program_dir().empty());
}
