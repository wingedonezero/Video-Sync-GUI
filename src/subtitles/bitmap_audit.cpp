#include "subtitles/bitmap_audit.h"

#include <cmath>
#include <format>

#include "base/pytext.h"

namespace vsg::subtitles {

namespace {

// round(Fraction(x) * num / (den * 1000)): the double taken exactly, the
// product worked out in whole numbers, a half sent to the even neighbour.
int64_t round_scaled(double x, int64_t num, int64_t den) {
    if (x == 0 || num == 0) return 0;
    const bool negative = (x < 0) != (num < 0);
    int exponent = 0;
    const double fraction = std::frexp(std::fabs(x), &exponent); // in [0.5, 1)
    unsigned __int128 n = static_cast<unsigned __int128>(static_cast<uint64_t>(std::ldexp(fraction, 53)));
    n *= static_cast<unsigned __int128>(num < 0 ? -num : num);
    unsigned __int128 d = static_cast<unsigned __int128>(den) * 1000;
    const int shift = exponent - 53;
    if (shift >= 0) {
        if (shift > 30) return 0; // no delay is that long
        n <<= shift;
    } else {
        // A delay is cut to a microsecond before it gets here, so the shift is
        // 72 at most and the denominator still fits; anything smaller rounds
        // to no frames.
        if (-shift > 80) return 0;
        d <<= -shift;
    }
    unsigned __int128 q = n / d;
    const unsigned __int128 r = n - q * d;
    if (2 * r > d || (2 * r == d && (q & 1))) q++;
    const int64_t whole = static_cast<int64_t>(q);
    return negative ? -whole : whole;
}

} // namespace

Tier1Sanity tier1_sanity(std::span<const BitmapEvent> events, std::optional<double> video_duration_ms,
                         int64_t events_dropped_pre_shift, int64_t events_clamped_start) {
    Tier1Sanity out;
    out.events_total = static_cast<int64_t>(events.size());
    out.events_dropped_pre_shift = events_dropped_pre_shift;
    out.events_clamped_start = events_clamped_start;
    out.video_duration_known = video_duration_ms.has_value();
    std::optional<double> last_start;
    for (const BitmapEvent &event : events) {
        if (last_start && event.start_ms < *last_start) out.monotonicity_violations++;
        last_start = event.start_ms;
        if (!event.end_ms) continue;
        if (video_duration_ms && *event.end_ms > *video_duration_ms) out.events_overflow_video++;
        const double duration = *event.end_ms - event.start_ms;
        if (duration == 0)
            out.events_zero_duration++;
        else if (duration < 0)
            out.events_negative_duration++;
        else if (duration > kBitmapMaxReasonableDurationMs)
            out.events_excessive_duration++;
        else if (duration < kBitmapMinReasonableDurationMs)
            out.events_below_min_duration++;
    }
    return out;
}

int64_t FrameMapping::source_frame(double source_ms) const {
    return (frame_offset ? source : target)->frame_of(source_ms);
}

int64_t FrameMapping::intended_frame(double source_ms, double delay_ms) const {
    if (frame_offset) return source->frame_of(source_ms) + *frame_offset;
    if (whole_frame_delay) return target->frame_of(source_ms) + nominal_shift(delay_ms);
    return target->frame_of(source_ms + py::round_digits(delay_ms, 6));
}

int64_t FrameMapping::nominal_shift(double delay_ms) const {
    if (frame_offset) return *frame_offset;
    const double exact = py::round_digits(delay_ms, 6);
    if (fps) return round_scaled(exact, fps->num(), fps->den());
    return py::round_half_even(exact / target->frame_duration_ms());
}

bool FrameMapping::in_target(int64_t frame) const {
    const std::optional<int64_t> frames = target->num_frames();
    return frame >= 0 && (!frames || frame < *frames);
}

UniformDelayChoice choose_uniform_delay(std::span<const double> endpoints_ms, double delay_ms,
                                        const FrameMapping &mapping) {
    // (at microsecond precision first, so that 1386.9999999 cannot move a millisecond)
    const double d = py::round_digits(delay_ms, 6);
    const int64_t lo = static_cast<int64_t>(std::floor(d));
    const int64_t hi = static_cast<int64_t>(std::ceil(d));
    const int64_t plain = py::round_half_even(delay_ms);
    // the times whose intended frame is one of the target's
    std::vector<std::pair<double, int64_t>> wanted;
    for (const double t : endpoints_ms)
        if (const int64_t frame = mapping.intended_frame(t, delay_ms); mapping.in_target(frame))
            wanted.emplace_back(t, frame);
    const auto on_target = [&](int64_t applied) {
        int64_t count = 0;
        for (const auto &[t, frame] : wanted)
            if (mapping.target->frame_of(t + static_cast<double>(applied)) == frame) count++;
        return count;
    };
    UniformDelayChoice choice;
    choice.requested_ms = d;
    choice.plain_round_ms = plain;
    choice.total = static_cast<int64_t>(wanted.size());
    if (lo == hi) {
        choice.applied_ms = lo;
        choice.method = "exact";
        choice.on_target = on_target(lo);
        choice.plain_on_target = on_target(plain);
        return choice;
    }
    const int64_t ok_lo = on_target(lo);
    const int64_t ok_hi = on_target(hi);
    const bool pick_lo = ok_lo != ok_hi ? ok_lo > ok_hi : mapping.frame_based();
    choice.applied_ms = pick_lo ? lo : hi;
    choice.method = pick_lo ? "floor" : "ceil";
    choice.on_target = pick_lo ? ok_lo : ok_hi;
    choice.plain_on_target = plain == lo ? ok_lo : ok_hi;
    return choice;
}

std::string describe_delay_choice(const std::string &tag, const UniformDelayChoice &choice) {
    std::string line =
        std::format("[{}] uniform surgical delay: requested {:+.3f} ms -> {:+d} ms ({}); {}/{} event starts/ends on "
                    "their intended frame",
                    tag, choice.requested_ms, choice.applied_ms, choice.method, choice.on_target, choice.total);
    if (choice.changed())
        line += std::format(" (plain rounding {:+d} ms would put {}/{})", choice.plain_round_ms, choice.plain_on_target,
                            choice.total);
    return line;
}

std::pair<int64_t, int64_t> integer_ms_window_for_frame(int64_t target_frame, const FrameGrid &grid) {
    // a time is on frame n when it lies in (frame_ms(n - 1), frame_ms(n)]
    const int64_t hi = static_cast<int64_t>(std::floor(grid.frame_ms(target_frame)));
    const int64_t lo = target_frame > 0 ? static_cast<int64_t>(std::floor(grid.frame_ms(target_frame - 1))) + 1 : 0;
    return {lo, hi};
}

std::optional<int64_t> pick_integer_ms_in_frame(double desired_ms, int64_t target_frame, const FrameGrid &grid) {
    const auto [lo, hi] = integer_ms_window_for_frame(target_frame, grid);
    if (lo > hi) return std::nullopt;
    if (desired_ms <= static_cast<double>(lo)) return lo;
    if (desired_ms >= static_cast<double>(hi)) return hi;
    return py::round_half_even(desired_ms);
}

EndpointAudit audit_endpoint(const std::string &role, int64_t event_index, double source_ms, double shifted_ms,
                             int64_t rounded_shift, double requested_ms, const FrameMapping &mapping) {
    EndpointAudit out;
    out.event_index = event_index;
    out.role = role;
    out.source_ms = source_ms;
    out.shifted_ms = shifted_ms;
    out.source_frame = mapping.source_frame(source_ms);
    out.target_frame = mapping.intended_frame(source_ms, requested_ms);
    out.actual_frame = mapping.target->frame_of(shifted_ms);
    out.on_target = out.actual_frame == out.target_frame;
    if (!out.on_target)
        if (const auto ms = pick_integer_ms_in_frame(shifted_ms, out.target_frame, *mapping.target))
            out.would_be_correction_ms = *ms - rounded_shift;
    return out;
}

} // namespace vsg::subtitles
