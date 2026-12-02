// The frame matcher of video-verified sync: how far one video's pictures are
// from another's, in whole frames, found by comparing the pictures.
//
// Port of the Python app's
//   python/vsg_core/subtitles/sync_mode_plugins/video_verified/sliding_matcher.py
//   .../sliding_core.py   (probe_timeline_integrity, cosine_slide, compute_gradient)
//   .../preprocessing.py  (the cross-check of two backends, which sources are matched)
//
// At a number of places spread over the source video, a window of its frames
// (10 s) is laid over a longer stretch of the target (the same window with
// 5 s more on each side) at every possible shift. Each frame has a
// descriptor, a list of numbers that is alike for alike pictures; a shift's
// score is the mean likeness of the paired frames. The best shift of each
// place is turned into a time difference with the two frames' real times,
// and the places vote.
//
// What this module does not do: decode a frame or make a descriptor. The
// caller hands it both videos' frame counts, rates and frame times, and a
// function that gives the descriptors of a list of frames (the GPU worker
// makes them; a test makes them up). Everything else is here, so it runs
// and is tested without a video and without a GPU.

#ifndef VSG_ANALYSIS_FRAME_MATCH_H
#define VSG_ANALYSIS_FRAME_MATCH_H

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "analysis/note.h"
#include "base/error.h"
#include "base/types.h"

namespace vsg::analysis {

// The settings the matcher reads, under the Python app's names and defaults.
struct FrameMatchSettings {
    int64_t video_verified_window_seconds = 10;
    int64_t video_verified_slide_range_seconds = 5;
    int64_t video_verified_num_positions = 9;
    int64_t video_verified_batch_size = 32; // only named in the log here: the descriptor maker batches
};

// Frame n's time in seconds, or nothing when it cannot be told.
using FrameTime = std::function<std::optional<double>(int64_t)>;

// What the matcher needs to know of one opened video.
struct MatchClip {
    int64_t frames = 0;
    Rational fps;
    int width = 0;
    int height = 0;
    double start_pts_s = 0; // frame 0's time (0 when it cannot be told)
    FrameTime time_s;
};

struct MatchClips {
    MatchClip source;
    MatchClip target;
};

// One descriptor of `dim` numbers per frame, frame after frame.
struct FrameDescriptors {
    int64_t dim = 0;
    std::vector<float> values;
};

// What makes the descriptors. `load` and `cleanup` may be empty.
struct MatchBackend {
    std::string name;         // "sscd_mixup", "phash"
    std::string display_name; // "SSCD disc_mixup", "pHash (GPU)"
    // Fails with FrameMatchModelMissing when the model's file is not there,
    // with anything else when it cannot be made ready.
    std::function<Result<void>()> load;
    // The descriptors of these frames of the source video, or of the target.
    std::function<Result<FrameDescriptors>(bool target, std::span<const int64_t> frames)> describe;
    std::function<void()> cleanup;
};

struct MatchInputs {
    std::string source_video;   // the video whose subtitles are to be moved
    std::string target_video;   // the video they are moved onto (Source 1)
    double total_delay_ms = 0;  // the audio delay, global shift included
    double global_shift_ms = 0; // the global shift that is in it
    FrameMatchSettings settings;
    std::string debug_folder; // where the report is written; empty: none
    std::string source_key;   // "Source 2": part of the report's file name
    // Called with every line of the log as it is made (a match takes a
    // minute or more); the lines are in the result as well.
    std::function<void(const Note &)> on_note;
};

// Whether frame number n sits at time slot n.
struct TimelineProbe {
    std::optional<bool> ok; // nothing: the times could not be read
    int64_t num_frames = 0;
    int64_t missing_slots = 0; // above 0: slots without a frame; below: more frames than slots
    std::optional<int64_t> first_divergence_index;
    std::optional<double> first_divergence_time_s;
};

// A file at a constant rate has round((time(n) - time(0)) * fps) == n for
// every frame. One read for the last frame; when that one is off, a search
// by halves for the first frame that is.
TimelineProbe probe_timeline(int64_t num_frames, double fps, double start_pts_s, const FrameTime &time_s);

struct SlideScores {
    std::vector<double> scores;        // one per shift: the mean likeness of the paired frames
    std::vector<int64_t> match_counts; // how many pairs are more alike than the threshold
};

// The source window's descriptors laid over the target's at every shift
// (rows of `dim` numbers; as many shifts as the target has rows more, plus
// one). Each row is first brought to length 1. Likeness is the cosine.
SlideScores cosine_slide(std::span<const float> source, std::span<const float> target, int64_t dim,
                         float match_threshold = 0.5F);

// How sharp a peak is: the mean drop of the score per frame of distance,
// over the five shifts on each side of the best one.
double score_gradient(std::span<const double> scores, int64_t best_pos);

// One place of the source video.
struct MatchPosition {
    double position_pct = 0;
    int64_t src_start = 0;
    int64_t offset_frames = 0; // by the two matched frames' real times
    double offset_ms = 0;
    int64_t index_offset_frames = 0; // by their frame numbers
    int64_t divergence_frames = 0;   // the first less the second
    bool pts_based = false;          // the real times could be read
    double score = 0;
    int64_t matches = 0;
    int64_t total = 0;
    double gradient = 0;
    double time_s = 0;
};

// One place's scores at every shift, for the log and the report.
struct MatchLandscape {
    double position_pct = 0;
    std::vector<double> scores;
    std::vector<int64_t> match_counts;
    int64_t best_pos = 0;
    int64_t tgt_window_start = 0;
    int64_t src_start = 0;
    int64_t divergence_frames = 0;
};

// What the matcher found (the Python app's "details"). `reason` is
// "sliding-matched" when frames were matched; anything else starts with
// "fallback" and the offsets are the audio delay's.
struct FrameMatchResult {
    double final_offset_ms = 0; // the delay for the subtitles, global shift included
    std::string reason;
    std::string backend;
    std::string backend_display_name;
    double audio_correlation_ms = 0;
    double video_offset_ms = 0;
    std::string error; // of a fallback, when there is a text for it
    std::optional<double> source_fps;
    std::optional<double> target_fps;

    // The rest only of a match.
    int64_t frame_offset = 0;
    std::string confidence; // "HIGH", "MEDIUM", "LOW"
    int64_t consensus_count = 0;
    int64_t num_positions = 0;
    double mean_score = 0;
    double min_score = 0;
    double mean_gradient = 0;
    double total_time_s = 0;
    std::vector<MatchPosition> positions;
    bool pts_correction_applied = false;
    double src_start_pts_s = 0;
    double tgt_start_pts_s = 0;
    double pts_delta_s = 0;
    int64_t pts_delta_frames = 0;
    TimelineProbe timeline_src;
    TimelineProbe timeline_tgt;
    bool timeline_correction_applied = false;
    int64_t timeline_correction_frames = 0;
    bool timeline_divergence_inconsistent = false;
    int64_t index_consensus_frames = 0;
    int64_t positions_pts_based = 0;

    std::vector<MatchLandscape> landscapes;
    std::string report_path; // the report's file, when one was written
    std::vector<Note> log;

    bool matched() const { return reason == "sliding-matched"; }
};

// Seconds on a clock that only goes forward (for the times in the log).
using Clock = std::function<double()>;

// Matches the two videos. `open` is called once, after the opening lines of
// the log, and gives both clips or the reason they cannot be opened. With no
// clock the machine's own is used.
FrameMatchResult match_frames(const MatchInputs &inputs, const MatchBackend &backend,
                              const std::function<Result<MatchClips>()> &open, const Clock &clock = {});

// The report of a match (every place's result and its scores around the
// peak), as the lines of a text file.
std::string frame_match_report(const MatchInputs &inputs, const FrameMatchResult &match, double src_frame_dur_ms);

// The result when the backend asked for is none the app has.
FrameMatchResult unknown_backend(const MatchInputs &inputs, const std::string &backend_name, const std::string &error);

// ---- a second backend as a check on the first (preprocessing.py) ----

// Whether the second pass is run: not after a failed first pass, not when
// no second backend is named or it is the first one again. Logs why not, or
// that it runs.
bool wants_cross_check(const FrameMatchResult &primary, const std::string &primary_backend,
                       const std::string &cross_backend, std::vector<Note> &log);

struct CrossCheck {
    std::string backend;
    double offset_ms = 0;
    bool agreed = false;
    bool failed = false;
    std::string failed_reason;
    double diff_frames = 0; // not a number when the second pass failed
    int64_t tolerance_frames = 0;
};

// Compares the two passes: they agree when their delays are no further apart
// than `tolerance_frames` frames of the source video. The first pass's
// result stands either way.
CrossCheck cross_check(const FrameMatchResult &primary, const FrameMatchResult &cross,
                       const std::string &primary_backend, const std::string &cross_backend, int64_t tolerance_frames,
                       std::vector<Note> &log);

// ---- which sources are matched at all ----

// "MPEG-2" for MPEG-2 or MPEG-1 video, "interlaced" for content of that
// type, nothing for a source the matcher is run on. The Python app uses the
// audio delay for the first two (reason "skipped-<this>-content").
std::string frame_match_skip(const std::string &codec_name, const std::string &content_type);

} // namespace vsg::analysis

#endif
