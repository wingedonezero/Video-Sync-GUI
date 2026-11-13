// Running an external tool (mkvmerge, mkvextract, ffmpeg, ffprobe) the way
// the Python app's CommandRunner.run does in text mode
// (python/vsg_core/io/runner.py): the same log lines, the same text back.
//
// What is logged, in this order:
//   $ <the command, each argument quoted for a shell>
//   compact mode:  "Progress: N%" for mkvmerge's progress lines, thinned out
//                  to every <progress_step> percent; nothing else of the output
//   otherwise:     every output line
//   on failure:    "[!] Command failed with exit code N", then in compact mode
//                  "[stderr/tail]" with the last <error_tail> output lines
//   on success:    in compact mode "[stdout/tail]" with the last <tail_lines>
//                  output lines, when that setting is above 0
//
// The tool's standard output and standard error are read as one stream, in
// the order written. The output is decoded as UTF-8 (bad bytes become
// U+FFFD) and its line endings become "\n", as a Python text pipe does.
//
// Differences from the Python app, on purpose: a tool that cannot be started
// is reported with our own wording after "[!] Failed to execute command: ",
// and a run can be cancelled.

#ifndef VSG_MEDIA_RUN_TOOL_H
#define VSG_MEDIA_RUN_TOOL_H

#include <atomic>
#include <string>
#include <vector>

#include "base/error.h"

namespace vsg::media {

// The "log" settings that shape a tool run's log lines.
struct ToolLogOptions {
    bool compact = true;
    int tail_lines = 0;
    int error_tail = 20;
    int progress_step = 20;
};

// argv[0] is the program to run (a path, or a name looked up on PATH).
// Returns everything the tool printed, or an error when it could not be
// started, exited non-zero, was killed, or the run was cancelled.
Result<std::string> run_tool(const std::vector<std::string> &argv, const ToolLogOptions &options,
                             const std::atomic<bool> *cancel = nullptr);

// The pure part of run_tool, for a finished run: the log lines for a tool
// that printed `raw` and ended with `exit_code` (a negative number is the
// signal that killed it), and the decoded output. Split out so it can be
// checked without running anything.
struct ToolLogLine {
    std::string text;
    bool error = false;
};
struct ToolLog {
    std::vector<ToolLogLine> lines; // after the "$ command" line
    std::string output;
};
ToolLog tool_log(std::string_view raw, int exit_code, const ToolLogOptions &options);

} // namespace vsg::media

#endif
