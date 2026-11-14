// The logic around a correlation run that works on a file's track list:
// which audio track is correlated, what the container says about each
// track's delay, and how a correlation delay and a container delay add up.
// Port of the Python app's python/vsg_core/analysis/track_selection.py,
// container_delays.py and the stream choice and language codes of
// correlation/decode.py.
//
// The track list is mkvmerge's, as media/mkv_info.h reads it. Log lines come
// back with each answer.

#ifndef VSG_ANALYSIS_TRACKS_H
#define VSG_ANALYSIS_TRACKS_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "analysis/note.h"
#include "base/types.h"
#include "media/mkv_info.h"

namespace vsg::analysis {

// A language as a three-letter code ("en" becomes "eng"); empty for none,
// blank or "und". Anything that is not two letters long is kept as it is
// (trimmed, in lower case).
std::optional<std::string> normalize_lang(std::string_view lang);

// The audio stream a decode takes: the first one in that language (a code
// already normalized), else the first one. (0-based index among the audio
// tracks, mkvmerge's track id); empty when the file has no audio.
std::optional<std::pair<size_t, int64_t>> audio_stream_for(const media::MkvInfo &info, std::string_view lang);

// "Track 0: jpn, FLAC 2.0, 'Commentary'"
std::string format_track_details(const media::MkvTrack &track, size_t index);

// The audio track chosen for correlation.
struct TrackSelection {
    int64_t track_id = 0;
    size_t track_index = 0;  // among the audio tracks
    std::string selected_by; // "explicit", "language", "first"
    std::string language;
    std::string codec; // a readable name: "FLAC", "E-AC3"
    int64_t channels = 0;
    std::string formatted_name;
};

// By priority: the index asked for, the language asked for, the first track.
// audio_tracks: the file's audio tracks in order. Empty when there are none.
struct TrackChoice {
    std::optional<TrackSelection> track;
    std::vector<Note> log;
};
TrackChoice select_audio_track(const std::vector<media::MkvTrack> &audio_tracks, std::string_view language,
                               std::optional<int64_t> explicit_index, std::string_view source_label);

// What the container says about a source's delays. The video track defines
// the timeline, so the audio delays are given relative to it.
struct ContainerDelayInfo {
    Ms video_delay{0};
    bool has_video = false;
    std::vector<std::pair<int64_t, Ms>> audio_delays; // track id -> delay relative to the video, in file order
    Ms selected_audio_delay{0};                       // set by the caller once a track is chosen

    // The delay of an audio track; 0 for an id not in the list.
    Ms audio_delay(int64_t track_id) const;
};

struct ContainerDelays {
    ContainerDelayInfo info;
    std::vector<Note> log;
};
ContainerDelays container_delay_info(const media::MkvInfo &info, std::string_view source_label);

// The final delay of a source: its correlation delay plus the container
// delay of the track that was correlated.
struct DelayChain {
    Ms final_delay{0};
    double final_raw_ms = 0;
    std::vector<Note> log;
};
DelayChain calculate_delay_chain(Ms correlation_delay, double correlation_delay_raw, Ms container_delay,
                                 std::string_view source_key);

// The container delay of the Source 1 audio track that was really used for
// correlation, when it is not the default one: the track with the index
// asked for, else the first one in the language asked for.
struct TrackDelay {
    Ms delay{0};
    std::vector<Note> log;
};
TrackDelay find_actual_correlation_track_delay(const ContainerDelayInfo &container, const media::MkvInfo *info,
                                               std::optional<int64_t> correlation_ref_track, std::string_view ref_lang,
                                               Ms default_delay);

} // namespace vsg::analysis

#endif
