#include "media/tools.h"

#include <unistd.h>

#include "base/log.h"
#include "base/process.h"

namespace vsg::media {

ToolInfo find_tool(std::string_view name, const std::string &configured, bool bundled) {
    ToolInfo info;
    info.name = std::string(name);

    if (!configured.empty()) {
        info.path = find_program(configured);
        if (info.path.empty()) {
            log_msg(Msg::ToolNotFound, LogLevel::Error, "{}: the path in the settings cannot be run: {}", name,
                    configured);
            return info;
        }
    } else {
        if (bundled) {
            std::string beside = program_dir() + "/" + std::string(name);
            if (::access(beside.c_str(), X_OK) == 0) {
                info.path = beside;
                info.bundled = true;
            }
        }
        if (info.path.empty()) info.path = find_program(name);
        if (info.path.empty()) {
            log_msg(Msg::ToolNotFound, LogLevel::Warning, "{} was not found{}", name,
                    bundled ? " next to the app or on PATH" : " on PATH");
            return info;
        }
    }
    info.found = true;

    // ffmpeg's programs take -version; MKVToolNix's take --version.
    bool is_ffmpeg = name == "ffmpeg" || name == "ffprobe";
    ProcessOptions options;
    options.on_stdout_line = [&](std::string_view line) {
        if (info.version.empty() && !line.empty()) info.version = std::string(line);
    };
    auto status = run_process({info.path, is_ffmpeg ? "-version" : "--version"}, options);
    if (!status) {
        log_error(status.error());
    } else if (!status->ok() || info.version.empty()) {
        log_msg(Msg::ToolVersionUnreadable, LogLevel::Warning, "{}: no version read from {} ({})", name, info.path,
                status->describe());
        info.version.clear();
    }
    return info;
}

} // namespace vsg::media
