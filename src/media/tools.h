// The external programs the app runs: where each one is and which version.
// mkvmerge, mkvextract and mkvpropedit are the installed MKVToolNix (the
// maintainer's mod); ffmpeg and ffprobe are ours, built from libs/ffmpeg and
// shipped next to the app.

#ifndef VSG_MEDIA_TOOLS_H
#define VSG_MEDIA_TOOLS_H

#include <string>
#include <string_view>

namespace vsg::media {

struct ToolInfo {
    std::string name;
    std::string path;    // where it was found; empty when not found
    std::string version; // the first line it prints for its version; empty when unreadable
    bool found = false;
    bool bundled = false; // ours, from next to the app
};

// One program. configured: a path from the settings, or empty to look next to
// the app (when bundled) and then on PATH. Not finding it, or not getting a
// version out of it, is reported in the result and logged; it is not an error
// here because only the caller knows whether it needs that tool.
ToolInfo find_tool(std::string_view name, const std::string &configured, bool bundled);

} // namespace vsg::media

#endif
