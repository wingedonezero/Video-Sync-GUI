// The track list a person picks from: every track of a source file with a
// one-line description ("AVC/H.264 (jpn) | 1920x1080, 23.976 fps, High@L4.1").
// Port of the Python app's get_track_info_for_dialog and
// _build_track_description (python/vsg_core/extraction/tracks.py): mkvmerge
// says which tracks there are, ffprobe adds the details, and the two are
// matched up by counting tracks of each type in order.

#ifndef VSG_MEDIA_TRACK_LIST_H
#define VSG_MEDIA_TRACK_LIST_H

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "media/mkv_info.h"
#include "media/run_tool.h"

namespace vsg::media {

// One stream as `ffprobe -show_streams -of json` prints it: the fields the
// descriptions use. A field ffprobe did not print is absent here.
struct FfprobeStream {
    int64_t index = 0;
    std::string codec_type; // "video", "audio", "subtitle", ...
    std::optional<std::string> codec_name;
    std::optional<std::string> codec_long_name;
    std::optional<std::string> profile;
    std::optional<int64_t> level;
    std::optional<int64_t> width, height;
    std::optional<std::string> r_frame_rate; // "24000/1001"
    std::optional<std::string> bit_rate;     // ffprobe prints it as text
    std::optional<std::string> color_transfer;
    std::optional<std::string> display_aspect_ratio; // "16:9"
    std::optional<std::string> sample_aspect_ratio;  // "8:9"
    std::vector<std::string> side_data_types;
};

// ffprobe's JSON as streams, in the order printed. An error when the text is
// not that JSON.
Result<std::vector<FfprobeStream>> parse_ffprobe_streams(std::string_view json_text);

// A track's description. details: the ffprobe stream matched to it, or null
// when there is none (the description then holds only what mkvmerge knows).
std::string describe_track(const MkvTrack &track, const FfprobeStream *details);

struct ListedTrack {
    std::string source;        // the role the file has ("Source 2")
    std::string original_path; // the file
    int64_t id = 0;
    std::string type;
    std::string codec_id; // "N/A" when mkvmerge gives none
    std::string lang;
    std::string name;
    std::optional<int64_t> audio_channels; // audio tracks only
    std::string description;
};

struct TrackListTools {
    std::string mkvmerge = "mkvmerge";
    std::string ffprobe = "ffprobe";
};

// The tracks of one source file. An empty list, not an error, when the file
// is not there or mkvmerge cannot read it, as in the Python app: the dialog
// then simply shows no tracks for that source. ffprobe failing only costs
// the details.
std::vector<ListedTrack> list_tracks(const std::string &source, const std::string &path, const TrackListTools &tools,
                                     const ToolLogOptions &log, const std::atomic<bool> *cancel = nullptr);

} // namespace vsg::media

#endif
