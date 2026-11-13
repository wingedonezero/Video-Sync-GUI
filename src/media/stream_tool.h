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
#include "media/run_tool.h"

namespace vsg::media {

// argv[0] is the program to run; name is what the tool is called in the
// error ("ffmpeg").
Result<void> stream_tool(const std::vector<std::string> &argv, std::string_view name,
                         const std::function<void(std::span<const uint8_t>)> &on_bytes,
                         const std::atomic<bool> *cancel = nullptr);

// The pure part, for a tool that failed: the log lines and the error's text,
// from everything it wrote to its error output and how it ended (a negative
// number is the signal that killed it).
struct StreamFailure {
    std::vector<ToolLogLine> lines;
    std::string message;
};
StreamFailure stream_failure(std::string_view name, std::string_view error_output, int exit_code);

} // namespace vsg::media

#endif
