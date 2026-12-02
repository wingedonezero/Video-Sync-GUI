#include "subtitles/surgical_rounding.h"

#include <cmath>

namespace vsg::subtitles {

namespace {

// Python's math.floor(x / p) * p and math.ceil(x / p) * p: the division in
// floating point, the rest in whole numbers.
int64_t floor_to(double ms, int64_t p) {
    return static_cast<int64_t>(std::floor(ms / static_cast<double>(p))) * p;
}
int64_t ceil_to(double ms, int64_t p) {
    return static_cast<int64_t>(std::ceil(ms / static_cast<double>(p))) * p;
}

} // namespace

SurgicalRound surgical_round_single(double exact_ms, const FrameGrid &grid, int64_t precision_ms) {
    const int64_t p = precision_ms;
    const int64_t target_frame = grid.frame_of(exact_ms);

    const int64_t floor_val = floor_to(exact_ms, p);
    const int64_t floor_frame = grid.frame_of(static_cast<double>(floor_val));
    if (floor_frame == target_frame)
        return {floor_to(exact_ms, 10), floor_val, false, target_frame, floor_frame, "floor"};

    const int64_t ceil_val = ceil_to(exact_ms, p);
    if (grid.frame_of(static_cast<double>(ceil_val)) == target_frame)
        return {ceil_to(exact_ms, 10), ceil_val, true, target_frame, floor_frame, "ceil"};

    // Neither lands on the frame: the time of the frame itself, rounded down.
    const double real_target = grid.frame_ms(target_frame);
    return {floor_to(real_target, 10), floor_to(real_target, p), true, target_frame, floor_frame, "snap"};
}

SurgicalEvent surgical_round_event(double start_ms, double end_ms, const FrameGrid &grid, int64_t precision_ms) {
    const int64_t p = precision_ms;
    SurgicalEvent out;
    out.start = surgical_round_single(start_ms, grid, p);
    out.end = surgical_round_single(end_ms, grid, p);

    const int64_t floor_duration = floor_to(end_ms, p) - floor_to(start_ms, p);
    if (out.start.was_adjusted && !out.end.was_adjusted) {
        const int64_t ceil_end = ceil_to(end_ms, p);
        const int64_t end_target_frame = grid.frame_of(end_ms);
        if (grid.frame_of(static_cast<double>(ceil_end)) == end_target_frame &&
            ceil_end - out.start.rounded_ms == floor_duration) {
            out.end = {ceil_to(end_ms, 10), ceil_end, true, end_target_frame, out.end.floor_frame, "coordinated_ceil"};
            out.coordination_applied = true;
        }
    }
    out.duration_preserved = out.end.rounded_ms - out.start.rounded_ms == floor_duration;
    return out;
}

SurgicalBatch surgical_round_batch(std::span<const Event> events, const FrameGrid &grid, int64_t precision_ms) {
    SurgicalBatch batch;
    SurgicalStats &stats = batch.stats;
    for (size_t i = 0; i < events.size(); i++) {
        const Event &event = events[i];
        if (event.is_comment) continue;
        stats.total_events++;
        stats.total_timing_points += 2;
        const SurgicalEvent result = surgical_round_event(event.start_ms, event.end_ms, grid, precision_ms);
        stats.starts_adjusted += result.start.was_adjusted;
        stats.ends_adjusted += result.end.was_adjusted;
        stats.ends_coordinated += result.coordination_applied;
        (result.duration_preserved ? stats.durations_preserved : stats.durations_changed)++;
        for (const bool adjusted : {result.start.was_adjusted, result.end.was_adjusted})
            (adjusted ? stats.points_different_from_floor : stats.points_identical_to_floor)++;
        stats.events_with_adjustments += result.start.was_adjusted || result.end.was_adjusted;
        batch.results.emplace(static_cast<int64_t>(i), result);
    }
    return batch;
}

} // namespace vsg::subtitles
