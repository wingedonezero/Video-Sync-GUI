// Which way an audio track goes before the merge, and the delay it gets
// there. A port of the rules in the Python app's audio step
// (python/vsg_core/orchestrator/steps/audio_processing_step.py:
// eligibility_skip_reason, stream_bits, source1_audio_offset_ms,
// output_video_end_ms, _baked_delay_ms, _mkvmerge_delay_ms,
// _check_mkvmerge_reads, item_label).
//
// A track takes one of four ways: into FLAC with its whole delay in the
// samples (finisher.h), cut in its own codec (passthrough.h), left as it was
// taken out, or corrected (stepping; not built yet). The step that sends a
// track down one of them is the engine's; what it asks is here, each a plain
// question with a plain answer.

#ifndef VSG_AUDIO_ROUTE_H
#define VSG_AUDIO_ROUTE_H

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "audio/passthrough.h"
#include "base/error.h"
#include "base/types.h"
#include "media/mkv_info.h"

namespace vsg::audio {

// How a track is named in the log, in the lists of what was skipped or
// failed, and in the check: "Source 2 audio track 3".
std::string track_label(std::string_view source, int64_t id, bool preserved);

// What ffprobe says of an audio stream, as far as the routes ask.
struct StreamFacts {
    std::string codec_name;
    std::string profile;     // "DTS-HD MA", "Dolby TrueHD + Dolby Atmos", ...; empty when none
    int64_t channels = 0;    // 0: none given
    int64_t sample_rate = 0; // 0: none given
    std::optional<int> bits; // the raw bits per sample, else the container's; empty when neither is above 0
};

// The first stream of ffprobe's JSON for a file (-show_streams
// -select_streams a:0). Empty when the text is not that JSON or lists no
// stream.
std::optional<StreamFacts> first_stream_facts(std::string_view ffprobe_json);

// Why a track cannot be made a FLAC, or empty when it can: only a codec
// whose decode gives the samples back exactly, no object-based audio (the
// objects would be lost), at most 8 channels, whole-number samples of 16, 20
// or 24 bits. codec_id is the Matroska one ("A_TRUEHD"); stream is the
// track's file as ffprobe reads it, null when it could not.
std::optional<std::string> flac_skip_reason(std::string_view codec_id, const StreamFacts *stream);

// Where Source 1's audio track starts after its pictures, in milliseconds,
// exact to the nanosecond (mkvmerge's minimum_timestamp of both; the first
// video track). 0 when the file has no audio track of that id.
double source1_audio_offset_ms(const media::MkvInfo &info, int64_t audio_track_id);

// Where Source 1's pictures end in the output: its video is merged from a
// raw stream, so it starts at 0 (plus its own delay) whatever its first time
// was in the file. frame_times_ms: the time of every frame. Fails with
// AudioValueInvalid for fewer than two frames.
Result<double> output_video_end_ms(std::span<const double> frame_times_ms, double video_delay_ms);

// The most channels a FLAC holds.
inline constexpr int64_t kFlacMaxChannels = 8;

// A job's delays as the analysis leaves them.
struct JobDelays {
    std::map<std::string, Ms> source;         // by source, the global shift in it
    std::map<std::string, double> raw_source; // the same before rounding (with the unrounded shift in it)
    Ms global_shift{0};
    double raw_global_shift_ms = 0;
};

// A track's delay as mkvmerge would apply it, but not rounded: what is put
// into a FLAC's samples, and what a cut in the track's own codec is made at.
// source1_offset_ms: source1_audio_offset_ms of the track (read for a track
// of Source 1 only). sync_to: the source a track from outside takes its
// delay from.
double exact_delay_ms(const JobDelays &delays, std::string_view source, const std::optional<std::string> &sync_to,
                      double source1_offset_ms);

// What mkvmerge's --sync would have been for the track, in whole
// milliseconds. container_delay_ms: the track's own start in its file (read
// for a track of Source 1 only).
Ms mkvmerge_delay(const JobDelays &delays, std::string_view source, const std::optional<std::string> &sync_to,
                  double container_delay_ms);

// What became of one audio track before the merge (the Python app's
// AudioProcessingResult), for the job's result and the final audit.
//
// route: "flac" (made a FLAC with its delay in the samples; not ok: it fell
// back to its own codec), "passthrough" (kept in its codec, cut by the app;
// not ok: the cut was refused and mkvmerge cuts it), "untouched" (merged as
// it was taken out), "corrected" (stepping; not built yet).
struct TrackOutcome {
    std::string label;
    std::string route;
    std::string codec_id; // the track's own, before any change
    bool ok = true;
    std::string detail;
    std::optional<double> delay_raw_ms;
    std::optional<Ms> mkvmerge_delay; // what --sync would have used, or for a cut track what it gets
    int64_t samples_trimmed_start = 0;
    int64_t silence_samples_added = 0;
    int64_t samples_trimmed_end = 0;
    double residual_ns = 0;
    int64_t output_samples = 0;
    int64_t sample_rate = 0;
    int channels = 0;
    std::string channel_layout;
    bool native_layout = true;
    std::vector<std::string> problems;
    std::optional<PassthroughCut> cut; // of a track cut in its codec
    bool preserved_original = false;   // the original kept beside a corrected track
};

// Whether mkvmerge reads a cut file as it reads the file it was cut from:
// one audio track, of the same codec, channels and rate. A file it cannot
// read would fail the whole merge. Empty when it does; else what is wrong,
// in the Python app's words. A file mkvmerge could not list at all is given
// as null.
std::optional<std::string> cut_read_problem(const media::MkvInfo *extraction, const media::MkvInfo *cut);

} // namespace vsg::audio

#endif
