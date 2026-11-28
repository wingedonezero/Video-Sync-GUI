// What the two image subtitle formats share when a track is moved by a
// delay: the events to audit, the sanity counts, where each event belongs on
// Source 1's frames, the choice of the one whole-millisecond delay a track is
// moved by, and the record of where each start and end then lands.
//
// An image track is moved by ONE whole number of milliseconds (every segment
// of every event together, so nothing inside an event shifts against it).
// Which whole number - the delay rounded down or up - is chosen so that the
// most starts and ends stay on their intended frame. What then lands on
// another frame is reported, never corrected.
//
// Port of python/vsg_core/subtitles/operations/bitmap_audit.py.

#ifndef VSG_SUBTITLES_BITMAP_AUDIT_H
#define VSG_SUBTITLES_BITMAP_AUDIT_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "base/types.h"
#include "subtitles/frame_grid.h"

namespace vsg::subtitles {

inline constexpr double kBitmapMaxReasonableDurationMs = 60000;
inline constexpr double kBitmapMinReasonableDurationMs = 100;

// One stretch of time a subtitle is shown, whatever the format.
struct BitmapEvent {
    double start_ms = 0;
    std::optional<double> end_ms; // nothing: the last event, never taken away
    std::string source_tag;       // a short name for logs ("pcs#42")
};

// Where one start or end landed.
struct EndpointAudit {
    int64_t event_index = 0;
    std::string role;                   // "start" or "end"
    double source_ms = 0;               // before the move
    double shifted_ms = 0;              // after it: what is written to the file
    int64_t source_frame = 0;
    int64_t target_frame = 0;           // the frame it was meant for
    int64_t actual_frame = 0;           // the frame it is on
    bool on_target = false;
    int64_t would_be_correction_ms = 0; // the smallest whole-ms nudge that would put it right
};

// Counts that apply whatever the delay came from.
struct Tier1Sanity {
    int64_t events_total = 0;
    int64_t events_dropped_pre_shift = 0;
    int64_t events_clamped_start = 0;
    int64_t events_overflow_video = 0; // end past the video's end, when that is known
    int64_t events_zero_duration = 0;
    int64_t events_negative_duration = 0;
    int64_t events_excessive_duration = 0; // over a minute
    int64_t events_below_min_duration = 0; // under a tenth of a second
    int64_t monotonicity_violations = 0;   // a start before the start before it
    bool video_duration_known = false;

    bool has_any() const {
        return events_dropped_pre_shift + events_clamped_start + events_overflow_video + events_zero_duration + events_negative_duration +
                   events_excessive_duration + monotonicity_violations >
               0;
    }
};

Tier1Sanity tier1_sanity(std::span<const BitmapEvent> events, std::optional<double> video_duration_ms = std::nullopt, int64_t events_dropped_pre_shift = 0,
                         int64_t events_clamped_start = 0);

// How many starts and ends landed on the frame they were meant for.
struct Tier2FrameAlignment {
    double target_fps = 0;
    double frame_period_ms = 0;
    int64_t frame_shift = 0; // the move in whole frames
    int64_t starts_total = 0;
    int64_t starts_on_target = 0;
    int64_t ends_total = 0; // of the events that have an end
    int64_t ends_on_target = 0;
    int64_t starts_drifted = 0;
    int64_t ends_drifted = 0;
    int64_t max_start_drift_ms = 0;
    int64_t max_end_drift_ms = 0;
    std::vector<EndpointAudit> endpoints;
    std::string grid_label;

    bool all_starts_on_target() const { return starts_total > 0 && starts_on_target == starts_total; }
    bool all_ends_on_target() const { return ends_total == 0 || ends_total == ends_on_target; }
};

// Where each event belongs on Source 1's frames. `target` is Source 1's
// frame grid; `source` the grid of the video the pictures were timed on
// (Source 1 itself for its own tracks). Both are the caller's.
//   * a verified frame match (frame_offset R): source frame k goes to k + R;
//   * a whole-frame delay that could not be verified: the time's Source 1
//     frame, moved by the delay in whole frames;
//   * a delay from the audio: the frame the exactly shifted time lands on.
struct FrameMapping {
    const FrameGrid *source = nullptr;
    const FrameGrid *target = nullptr;
    std::optional<int64_t> frame_offset;
    std::optional<Rational> fps; // the target's exact rate, when known
    bool whole_frame_delay = false;

    // The delay means "so many whole frames" (then a tie is settled by rounding down).
    bool frame_based() const { return frame_offset.has_value() || whole_frame_delay; }
    int64_t source_frame(double source_ms) const;
    int64_t intended_frame(double source_ms, double delay_ms) const;
    // The delay in whole frames (the matched offset when there is one).
    int64_t nominal_shift(double delay_ms) const;
    // A real timeline ends: a frame past either end cannot be judged.
    bool in_target(int64_t frame) const;
};

// The whole-ms delay chosen for a track.
struct UniformDelayChoice {
    double requested_ms = 0; // the delay at microsecond precision
    int64_t applied_ms = 0;
    int64_t plain_round_ms = 0; // what plain rounding (mkvmerge --sync) would write
    std::string method;         // "exact", "floor" or "ceil"
    int64_t on_target = 0;       // starts and ends on their intended frame with applied_ms
    int64_t plain_on_target = 0; // ... with plain_round_ms
    int64_t total = 0;           // those that could be judged

    bool changed() const { return applied_ms != plain_round_ms; }
};

// The delay rounded down or up, whichever keeps more of the given times on
// their intended frame; on a tie, down for a whole-frame delay and up for a
// delay from the audio.
UniformDelayChoice choose_uniform_delay(std::span<const double> endpoints_ms, double delay_ms, const FrameMapping &mapping);

// One log line: the delay asked for and applied, and how many times are on their frame.
std::string describe_delay_choice(const std::string &tag, const UniformDelayChoice &choice);

// The whole milliseconds that are on a frame, first and last (the first
// above the last when the frame holds none).
std::pair<int64_t, int64_t> integer_ms_window_for_frame(int64_t target_frame, const FrameGrid &grid);
// The whole millisecond on that frame nearest the time wanted.
std::optional<int64_t> pick_integer_ms_in_frame(double desired_ms, int64_t target_frame, const FrameGrid &grid);

// One start or end judged after the move (both formats' tier 2 use it).
// `rounded_shift` is the whole number the correction is counted from.
EndpointAudit audit_endpoint(const std::string &role, int64_t event_index, double source_ms, double shifted_ms, int64_t rounded_shift, double requested_ms,
                             const FrameMapping &mapping);

} // namespace vsg::subtitles

#endif
