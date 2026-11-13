// The engine's events: what it reports while it works, as data. The GUI and
// the command line are two front ends of the one engine and get the same
// events: the GUI the structs themselves, the command line their rendering
// (text lines, or with --json one JSON record per event). JSON is a rendering
// for tests and scripts, never the way the engine talks to a front end.

#ifndef VSG_ENGINE_EVENTS_H
#define VSG_ENGINE_EVENTS_H

#include <functional>
#include <string>
#include <variant>
#include <vector>

#include "base/log.h"
#include "media/probe.h"
#include "media/tools.h"
#include "mux/options.h"

namespace vsg {

enum class Status { Ok, Failed, Cancelled };

// One log line.                                              (JSON "log")
struct EventLog {
    LogLine line;
};

// How far the running task is, 0 to 1.                       (JSON "progress")
struct EventProgress {
    std::string task;
    double done = 0;
};

// One setting and its value in effect.                       (JSON "setting")
struct EventSetting {
    std::string name; // group.key
    std::string kind; // bool, int, choice, text
    std::string value;
    std::string default_value;
    std::vector<std::string> choices;
    std::string help;
    bool changed = false; // differs from its default
};

// One external program.                                      (JSON "tool")
struct EventTool {
    media::ToolInfo tool;
};

// A media file's container and streams.                      (JSON "file")
struct EventFile {
    media::FileInfo file;
};

// What the GPU worker found.                                 (JSON "gpu")
struct EventGpu {
    std::string torch_version;
    bool available = false;
    int device_count = 0;
    std::string visible_devices; // HIP_VISIBLE_DEVICES as the worker saw it
    double self_check_error = 0; // largest error of a transform there and back on the GPU
};

// mkvmerge's arguments for a merge plan, and why each track   (JSON "mux_options")
// got its delay.
struct EventMuxOptions {
    mux::MkvmergeOptions options;
    std::string options_file; // the tokens as mkvmerge's @options file
};

// A command ended.                                           (JSON "result")
struct EventResult {
    std::string command;
    Status status = Status::Ok;
};

using Event =
    std::variant<EventLog, EventProgress, EventSetting, EventTool, EventFile, EventGpu, EventMuxOptions, EventResult>;

// Called from the thread that runs the command.
using EventSink = std::function<void(const Event &)>;

} // namespace vsg

#endif
