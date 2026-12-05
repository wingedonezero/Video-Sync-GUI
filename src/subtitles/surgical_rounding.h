// Rounding a subtitle time to what the file can hold (centiseconds in ASS,
// milliseconds in SRT) without moving it onto another video frame.
//
// Port of python/vsg_core/subtitles/frame_utils/surgical_rounding.py.
//
// For one time:
//   1. rounding down is the rule (as Aegisub does);
//   2. when the time rounded down still shows from the same frame as the
//      exact time, it is kept;
//   3. else the time rounded up, when that shows from the frame;
//   4. else the time of the frame itself, rounded down.
// For a line, the end follows the start: when the start had to be rounded up,
// the end is rounded up too if it then still shows from its own frame and
// the line keeps the length it would have had with both rounded down.
//
// There is no tolerance: a time is on a frame or it is not, by the grid.

#ifndef VSG_SUBTITLES_SURGICAL_ROUNDING_H
#define VSG_SUBTITLES_SURGICAL_ROUNDING_H

#include <cstdint>
#include <map>
#include <span>
#include <string>

#include "subtitles/data.h"
#include "subtitles/frame_grid.h"

namespace vsg::subtitles {

struct SurgicalRound {
    int64_t centisecond_ms = 0; // the answer on the centisecond grid, in ms (the ASS path)
    int64_t rounded_ms = 0;     // the answer at the precision asked for
    bool was_adjusted = false;  // not simply rounded down
    int64_t target_frame = 0;   // the frame the exact time shows from
    int64_t floor_frame = 0;    // the frame it would show from rounded down
    std::string method;         // "floor", "ceil", "coordinated_ceil" or "snap"
};

struct SurgicalEvent {
    SurgicalRound start;
    SurgicalRound end;
    bool duration_preserved = false;   // the length is that of both rounded down
    bool coordination_applied = false; // the end was rounded up because the start was
};

struct SurgicalStats {
    int64_t total_events = 0;
    int64_t total_timing_points = 0;
    int64_t starts_adjusted = 0;
    int64_t ends_adjusted = 0;
    int64_t ends_coordinated = 0;
    int64_t durations_preserved = 0;
    int64_t durations_changed = 0;
    int64_t points_identical_to_floor = 0;
    int64_t points_different_from_floor = 0;
    int64_t events_with_adjustments = 0;
};

// precision_ms: 10 for ASS, 1 for SRT.
SurgicalRound surgical_round_single(double exact_ms, const FrameGrid &grid, int64_t precision_ms = 10);
SurgicalEvent surgical_round_event(double start_ms, double end_ms, const FrameGrid &grid, int64_t precision_ms = 10);

// Every line that is no comment, by its place among the events.
struct SurgicalBatch {
    std::map<int64_t, SurgicalEvent> results;
    SurgicalStats stats;
};
SurgicalBatch surgical_round_batch(std::span<const Event> events, const FrameGrid &grid, int64_t precision_ms = 10);

} // namespace vsg::subtitles

#endif
