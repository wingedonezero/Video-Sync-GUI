// Running a tool whose output is too large to hold (a whole decoded audio
// track): its standard output is handed over in pieces as it arrives. Port of
// the Python app's CommandRunner.stream_binary (python/vsg_core/io/runner.py).
//
// What is logged:
//   $ <the command, each argument quoted for a shell>
//   on failure:  "[!] Command failed with exit code N" and, when the tool
//                wrote any, "[stderr/tail]" with the last 2000 characters of
//                its error output
//
// The error returned for a failed tool reads "<name> failed with exit code
// N: <the first line of its error output>", which is usually the cause.

#ifndef VSG_MEDIA_STREAM_TOOL_H
#define VSG_MEDIA_STREAM_TOOL_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "base/log.h"
#include "media/run_tool.h"

namespace vsg::media {

// argv[0] is the program to run; name is what the tool is called in the
// error ("ffmpeg").
// folder: where the tool is run (empty: where the app runs), for a tool that
// is given file names without their folder.
// said: the level the "$ command" line is logged at. One of hundreds of runs alike (a still picture fetched) is a
// detail line, so that a job's log is not filled with them; a failure is an error line whatever this is.
Result<void> stream_tool(const std::vector<std::string> &argv, std::string_view name,
                         const std::function<void(std::span<const uint8_t>)> &on_bytes,
                         const std::atomic<bool> *cancel = nullptr, const std::string &folder = {},
                         LogLevel said = LogLevel::Info);

// The pure part, for a tool that failed: the log lines and the error's text,
// from everything it wrote to its error output and how it ended (a negative
// number is the signal that killed it).
struct StreamFailure {
    std::vector<ToolLogLine> lines;
    std::string message;
};
StreamFailure stream_failure(std::string_view name, std::string_view error_output, int exit_code);

// A tool whose whole output is binary data, run as the Python app's
// CommandRunner.run does with is_binary=True. The output is handed over in
// pieces. What is logged:
//   $ <the command>
//   "[ffmpeg stderr] <text>" when the tool wrote anything to its error output
//   (whether it failed or not)
//   on failure: "[!] Command failed with exit code N"
Result<void> run_tool_bytes(const std::vector<std::string> &argv,
                            const std::function<void(std::span<const uint8_t>)> &on_bytes,
                            const std::atomic<bool> *cancel = nullptr);

// The pure part: the log lines after the "$ command" line.
std::vector<ToolLogLine> binary_run_log(std::string_view error_output, int exit_code);

} // namespace vsg::media

#endif
