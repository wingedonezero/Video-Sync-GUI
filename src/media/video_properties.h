// What a video is, for choosing how its subtitles are synced: its frame rate,
// whether it is interlaced or soft-telecined, whether it is a DVD, how long
// it is. Two programs are asked: ffprobe for the stream's fields, and
// mediainfo (when installed) for what an MPEG-2 stream's picture headers say
// about pulldown, which ffprobe does not report.
//
// Port of python/vsg_core/subtitles/frame_utils/video_properties.py. Each
// step is in two parts: the command, and a function that turns what the
// program printed into the answer and the log lines, so that part can be
// checked without running anything.
//
// Differences from the Python app, on purpose:
//   * the programs are run through the tool runner (their command lines are
//     in the log), with no time limit of their own (the Python app gave up
//     after 10 to 30 seconds); a run can be cancelled;
//   * where the Python app gives up on a value it cannot read, its log line
//     ends in Python's own description of the fault; here the line ends in
//     ours. What is returned is the same.

#ifndef VSG_MEDIA_VIDEO_PROPERTIES_H
#define VSG_MEDIA_VIDEO_PROPERTIES_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "media/run_tool.h"

namespace vsg::media {

// What mediainfo said: only the fields it gave a value for.
struct MediaInfoProps {
    std::optional<double> fps;             // FrameRate
    std::optional<std::string> fps_mode;   // "CFR" or "VFR"
    std::optional<std::string> scan_type;  // "Progressive", "Interlaced", "MBAFF", ...
    std::optional<std::string> scan_order; // "TFF", "BFF", "2:3 Pulldown", ...
    std::optional<double> original_fps;    // FrameRate_Original (set for soft telecine)
    std::optional<std::string> codec;      // "MPEG Video", "AVC", ...
    // Whether it gave any "key=value" line with a value at all (the Python
    // app goes by that, whatever the key).
    bool any = false;

    bool empty() const { return !any; }
    bool operator==(const MediaInfoProps &) const = default;
};

struct VideoProperties {
    double fps = 23.976;
    std::pair<int64_t, int64_t> fps_fraction{24000, 1001};
    std::optional<double> original_fps; // the stream's own rate, when the container's average differs
    std::optional<std::pair<int64_t, int64_t>> original_fps_fraction;
    bool is_vfr = false;
    bool is_soft_telecine = false;
    bool interlaced = false;
    std::string field_order = "progressive";  // "progressive", "tff", "bff", "unknown"
    std::string scan_type = "progressive";    // "progressive", "interlaced"
    std::string content_type = "progressive"; // "progressive", "interlaced", "soft_telecine", "unknown"
    bool is_sd = false;
    bool is_dvd = false;
    double duration_ms = 0.0;
    int64_t frame_count = 0;
    int64_t width = 1920;
    int64_t height = 1080;
    std::string detection_source = "fallback"; // "fallback", "ffprobe", "ffprobe+mediainfo"
    // Set only once detection got that far:
    std::optional<std::string> codec_name;
    std::optional<MediaInfoProps> mediainfo;
    std::optional<std::string> detection_confidence; // "high", "medium", "low"
};

std::vector<std::string> video_properties_command(const std::string &ffprobe, const std::string &video);
std::vector<std::string> mediainfo_command(const std::string &mediainfo, const std::string &video);
std::vector<std::string> video_fps_command(const std::string &ffprobe, const std::string &video);

// mediainfo's answer to mediainfo_command, read.
MediaInfoProps parse_mediainfo(std::string_view output);

// What one of the two programs gave.
struct ToolAnswer {
    bool found = true;                 // the program is there (mediainfo may not be)
    std::optional<std::string> output; // what it printed; nothing when it failed
};

// The video's properties from what ffprobe and mediainfo printed. `name` is
// the file's name for the log; the Python app's log lines are added to `log`.
// mediainfo is asked only when ffprobe's answer could be read that far, as
// in the Python app: so it is a function.
VideoProperties video_properties(std::string_view name, const ToolAnswer &ffprobe,
                                 const std::function<ToolAnswer()> &mediainfo, std::vector<std::string> &log);

// The video's frame rate alone (ffprobe's r_frame_rate), 23.976 when it
// cannot be found: the Python app's detect_video_fps.
double video_fps(std::string_view name, const ToolAnswer &ffprobe, std::vector<std::string> &log);

// The rate of the exact constant-rate frame grid a video may be given, or
// nothing: MPEG-1/2, anything not progressive, a variable rate have none.
std::optional<std::pair<int64_t, int64_t>> frame_clock_rate(const VideoProperties &props);

// How two videos compare, for the choice of a sync strategy.
struct VideoComparison {
    std::string strategy = "frame-based"; // "frame-based", "cross-fps", "timestamp-based", "scale"
    std::string pair_type;                // "progressive+progressive", "interlaced+progressive", ...
    bool fps_match = true;
    double fps_ratio = 1.0; // source / target
    bool content_type_match = false;
    bool needs_scaling = false;
    double scale_factor = 1.0;
    std::vector<std::string> warnings;
    std::string detection_confidence; // the lower of the two
};
VideoComparison compare_video_properties(const VideoProperties &source, const VideoProperties &target,
                                         std::vector<std::string> &log);

// Runs the programs and logs the lines. mediainfo: its path, empty when it
// is not installed.
VideoProperties detect_video_properties(const std::string &video, const std::string &ffprobe,
                                        const std::string &mediainfo, const ToolLogOptions &options,
                                        const std::atomic<bool> *cancel = nullptr);
double detect_video_fps(const std::string &video, const std::string &ffprobe, const ToolLogOptions &options,
                        const std::atomic<bool> *cancel = nullptr);

} // namespace vsg::media

#endif
