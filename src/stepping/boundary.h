// The place to cut inside a transition zone, found in the source's own
// audio. Port of python/vsg_core/correction/stepping/boundary_refiner.py:
// its audio half (silence by loudness, sudden loud moments, the nearest
// zero crossing, a keyframe of Source 1's video, the other audio tracks'
// loudness at the place) and the choice among what was found. The video
// half is here too: where a scene cut of the source's video (scene.h) meets
// a silence, the cut is put there; and every audio track is asked whether
// anyone is speaking at the place (speech.h).
//
// For every zone: the stretch of the source around it is looked through for
// silence (20 ms windows under the threshold; when none is found and the
// correction is under 200 ms, once more at -50 dB). Of the silences the
// longest that takes the whole correction is chosen, else the longest, and
// the cut is put at its start; without any silence, in the middle of the
// zone. The cut is then moved to the nearest zero crossing within 2 ms, so
// that no click is made.
//
// Levels are in dB below full scale of 32-bit samples; a window of nothing
// but zeros counts as -96 dB. The log lines are the Python app's.

#ifndef VSG_STEPPING_BOUNDARY_H
#define VSG_STEPPING_BOUNDARY_H

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "media/mkv_info.h"
#include "stepping/edl.h"
#include "stepping/speech.h"
#include "stepping/types.h"

namespace vsg::stepping {

// Quiet stretches of pcm (mono) between start_s and end_s: runs of 20 ms
// windows whose level is under threshold_db, at least min_duration_ms long.
// A run begins and ends on the window grid, which starts at start_s; the
// last whole window before end_s is not looked at, and a run that reaches
// it ends at end_s.
std::vector<SilenceZone> find_silence_zones_rms(std::span<const int32_t> pcm, int64_t sample_rate, double start_s,
                                                double end_s, double threshold_db, double min_duration_ms);

// Where the level jumps by threshold_db or more from one window (10 ms) to
// the next: the start of each such window, in seconds. A cut there clicks.
std::vector<double> detect_transients(std::span<const int32_t> pcm, int64_t sample_rate, double start_s, double end_s,
                                      double threshold_db = 8.0, double window_ms = 10.0);

// target_s moved to the nearest place within search_radius_ms where the
// samples change sign (or reach or leave zero); target_s itself when there
// is none.
double snap_to_zero_crossing(std::span<const int32_t> pcm, int64_t sample_rate, double target_s,
                             double search_radius_ms = 2.0);

// The keyframes' times from what `ffprobe -v error -select_streams v:0
// -show_entries packet=pts_time,flags -of json` printed. Nothing when the
// text cannot be read.
std::vector<std::string> keyframe_probe_command(const std::string &ffprobe, const std::string &video);
std::vector<double> keyframe_times_of(std::string_view ffprobe_json);
// The keyframe nearest boundary_ref_s, when it is no further than
// max_offset_s away.
std::optional<double> snap_to_video_frame(double boundary_ref_s, std::span<const double> keyframes,
                                          double max_offset_s);

// The source's audio tracks by a label for the log ("jpn_DTS-HD Master
// Audio" without its spaces and slashes; a label taken twice gets the
// track's number), each with its number among the file's audio streams.
// (run.py's _build_audio_track_map)
using TrackStreams = std::vector<std::pair<std::string, int64_t>>;
TrackStreams audio_track_map(std::span<const media::MkvTrack> tracks);

// A short piece of one audio track, mono, as 32-bit floats: ffmpeg's
// arguments (the program first), and the function that hands the samples
// over, or nothing when the track cannot be decoded.
std::vector<std::string> window_decode_command(const std::string &ffmpeg, const std::string &file, int64_t stream_index,
                                               double start_s, double duration_s, int64_t sample_rate);
using DecodeWindow = std::function<std::optional<std::vector<float>>(int64_t stream_index, double start_s,
                                                                     double duration_s, int64_t sample_rate)>;

// The level of float samples in dB below full scale (-120 for none, or for silence).
double rms_db_float(std::span<const float> pcm);
// Every track's level in the 20 ms around splice_t; a track that cannot be
// decoded is left out.
std::vector<std::pair<std::string, double>> measure_multitrack_rms_at(const TrackStreams &tracks, double splice_t,
                                                                      int64_t sample_rate, const DecodeWindow &decode,
                                                                      double window_ms = 20.0);
// The place inside a silence where the loudest of the tracks is quietest
// (20 ms windows, 10 ms apart).
struct BestPosition {
    double t_s = 0;
    double worst_db = 0;
    std::vector<std::pair<std::string, double>> per_track_db;
};
BestPosition find_best_multitrack_position(const TrackStreams &tracks, double zone_start_s, double zone_end_s,
                                           int64_t sample_rate, const DecodeWindow &decode, double step_ms = 10.0,
                                           double window_ms = 20.0);

// The settings the choice reads, under the Python app's names and defaults.
struct RefineSettings {
    bool stepping_scene_detection_enabled = true;
    double stepping_silence_search_window_s = 5.0;
    double stepping_silence_threshold_db = -70.0;
    double stepping_silence_min_duration_ms = 30.0;
    bool stepping_silero_vad_enabled = true;
    double stepping_silero_vad_threshold = 0.5;
    bool stepping_transient_detection_enabled = true;
    double stepping_transient_threshold = 8.0;
    bool stepping_snap_to_video_frames = false;
    double stepping_video_snap_max_offset_s = 2.0;
};

// What the choice is given beside the source's samples.
struct RefineInputs {
    // The source's video for scene detection (scene.h): is there a file, is
    // it of a kind the detection reads (progressive, not MPEG-2), and the
    // detection itself, asked for the stretch looked through around each
    // zone. Without all three the audio alone decides.
    bool has_video_path = false;
    bool video_usable = false;
    std::function<SceneDetectResult(double scan_start_s, double scan_end_s, std::vector<std::string> &log)>
        detect_scenes;
    // Source 1's video packets as ffprobe prints them, asked once for every
    // zone when the snap to a keyframe is on; empty function or empty text:
    // no snap.
    std::function<std::string()> ref_video_packets;
    // The source's audio tracks and the way to decode a piece of one, for
    // the look at the other tracks; without both it is not done.
    TrackStreams track_streams;
    DecodeWindow decode_window;
    // The speech detector (speech.h): two seconds of a track around a
    // place, and the model's numbers for them. With both, and tracks,
    // every track is asked whether anyone speaks where the cut falls.
    DecodeSpeechWindow speech_window;
    SpeechProbabilities speech_probabilities;
};

// The place to cut for every zone, in the zones' order. An error only when
// the speech model fails.
Result<std::vector<SplicePoint>> refine_boundaries(std::span<const TransitionZone> zones,
                                                   std::span<const int32_t> src2_pcm, int64_t src2_sr,
                                                   const RefineSettings &settings, const RefineInputs &inputs,
                                                   std::vector<std::string> &log);

// The places as cuts for the edit list (edl.h), and as the file `vsg
// stepping edits` reads: the cut's time and the delay after it, and with
// them what was found there.
std::vector<Cut> cuts_of(std::span<const SplicePoint> points);
std::string cuts_text(std::span<const SplicePoint> points);
// The places read back from such a file, with what the later parts need of
// each (its times, delays and silence): for `vsg stepping refine`. A file
// that names only a cut's time and the delay after it gives places without
// a silence and with a delay before of 0.
Result<std::vector<SplicePoint>> parse_splice_points(std::string_view text);

} // namespace vsg::stepping

#endif
