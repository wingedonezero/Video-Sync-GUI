// What mkvmerge says is in a file (`mkvmerge -J`): its tracks and attachments
// as typed data, with each track's container delay worked out. Port of the
// Python app's get_stream_info / get_stream_info_with_delays
// (python/vsg_core/extraction/tracks.py). The JSON is read here, at the
// boundary; nothing of it travels further.

#ifndef VSG_MEDIA_MKV_INFO_H
#define VSG_MEDIA_MKV_INFO_H

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "base/types.h"
#include "media/run_tool.h"

namespace vsg::media {

struct MkvTrack {
    int64_t id = 0;
    std::string type;             // as mkvmerge names it: "video", "audio", "subtitles", ...
    std::string codec;            // mkvmerge's readable codec name ("AC-3")
    std::string codec_id;         // the Matroska codec id ("A_AC3"); empty when absent
    bool has_codec_id = false;    // mkvmerge gave one
    std::string language = "und"; // "und" when the file gives none
    std::string track_name;
    bool default_track = false;
    bool forced_track = false;
    std::optional<int64_t> audio_channels;
    std::optional<int64_t> audio_sampling_frequency;
    std::optional<int64_t> audio_bits_per_sample;
    std::optional<int64_t> bit_depth;
    std::optional<std::string> channel_layout; // only when the file names one
    // The track's first timestamp, in nanoseconds; 0 when mkvmerge gives none.
    Ns minimum_timestamp{0};
    // minimum_timestamp in whole milliseconds for audio and video (rounded as
    // Python's round() does, a half to the even number); always 0 for other
    // tracks, whose container delay means nothing in Matroska.
    Ms container_delay{0};
};

struct MkvAttachment {
    int64_t id = 0;
    std::string file_name;
    std::string content_type;
    int64_t size = 0;
};

struct MkvInfo {
    std::string file_name;
    std::string container_type; // "Matroska", ...
    std::vector<MkvTrack> tracks;
    std::vector<MkvAttachment> attachments;
    bool has_tracks = false; // mkvmerge's answer had a track list at all (it has none for a file it cannot read)
};

// mkvmerge -J's output as MkvInfo. An error when the text is not the JSON
// mkvmerge writes (not JSON at all, or a track without its id or type).
Result<MkvInfo> parse_mkv_info(std::string_view json_text);

// Runs `<mkvmerge> -J <file>` and reads the result. An error when mkvmerge
// could not be run or did not exit with 0, when it printed nothing, or when
// what it printed cannot be read. As in the Python app, exit code 1
// (mkvmerge's "finished with warnings") counts as a failure here.
Result<MkvInfo> read_mkv_info(const std::string &mkvmerge, const std::string &file, const ToolLogOptions &log,
                              const std::atomic<bool> *cancel = nullptr);

} // namespace vsg::media

#endif
