// Can another source than Source 1 give the output its chapters? Only when
// both videos are modern progressive video at the same frame rate: then one
// delay puts every chapter on its scene. Anything else (MPEG-2 or a DVD's
// picture, interlaced, another rate) is refused with the reason, and the
// chapters are Source 1's.
//
// Port of the Python app's vsg_core/chapters/compat.py (quick_probe,
// is_donor_compatible): the same ffprobe question, the same order of checks,
// the same reasons.

#ifndef VSG_MUX_CHAPTER_SOURCE_H
#define VSG_MUX_CHAPTER_SOURCE_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "media/run_tool.h"

namespace vsg::mux {

// What the check needs to know of a file's first video stream.
struct ChapterProbe {
    std::string codec_name;
    int64_t fps_num = 0, fps_den = 1;
    std::string field_order = "unknown"; // "progressive", "tt", "tb", "bb", "bt", "unknown"
    int64_t width = 0, height = 0;
    bool ok = false; // false: ffprobe gave nothing to go by
};

// ffprobe's answer (-show_entries stream=codec_name,r_frame_rate,field_order,width,height -of json) as a probe.
ChapterProbe parse_chapter_probe(std::string_view ffprobe_json);

// The file's probe; one with ok false when ffprobe fails or the file has no video.
ChapterProbe probe_chapter_video(const std::string &path, const std::string &ffprobe, const media::ToolLogOptions &log,
                                 const std::atomic<bool> *cancel = nullptr);

// Empty when the donor's chapters can be used; else why not.
std::optional<std::string> chapter_donor_refusal(const ChapterProbe &source1, const ChapterProbe &donor);

// Which of a job's sources can give the chapters.
struct ChapterChoice {
    std::string source;
    bool usable = true;
    std::string why_not; // the refusal; "" when the video was not looked at
    bool probed = true;  // false: there was no file to look at, or none for Source 1
};

// sources: every source in the order they are listed in, each with its file
// ("" for a source none of whose tracks could be read). probe: a file's
// probe. Source 1 can always give them; another source when its video and
// Source 1's go together.
std::vector<ChapterChoice> chapter_choices(const std::vector<std::pair<std::string, std::string>> &sources,
                                           const std::function<ChapterProbe(const std::string &)> &probe);

} // namespace vsg::mux

#endif
