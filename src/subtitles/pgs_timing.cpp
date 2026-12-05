#include "subtitles/pgs_timing.h"

#include <algorithm>
#include <format>

#include "base/pytext.h"

namespace vsg::subtitles {

namespace {

constexpr size_t kHeaderSize = 13;
constexpr uint8_t kPresentation = 0x16;

int64_t be32(std::span<const uint8_t> data, size_t at) {
    return static_cast<int64_t>(static_cast<uint32_t>(data[at]) << 24 | static_cast<uint32_t>(data[at + 1]) << 16 |
                                static_cast<uint32_t>(data[at + 2]) << 8 | data[at + 3]);
}

void put_be32(std::vector<uint8_t> &data, size_t at, int64_t value) {
    for (int i = 0; i < 4; i++) data[at + static_cast<size_t>(i)] = static_cast<uint8_t>(value >> (8 * (3 - i)));
}

} // namespace

PgsSegments walk_pgs_segments(std::span<const uint8_t> data) {
    PgsSegments out;
    size_t pos = 0;
    const size_t n = data.size();
    while (pos + kHeaderSize <= n) {
        if (!(data[pos] == 'P' && data[pos + 1] == 'G')) {
            // look for the next "PG" from the next byte on
            out.invalid++;
            size_t next = pos + 1;
            while (next + 1 < n && !(data[next] == 'P' && data[next + 1] == 'G')) next++;
            if (next + 1 >= n) break;
            pos = next;
            continue;
        }
        PgsSegment segment;
        segment.index = static_cast<int64_t>(out.segments.size());
        segment.header_offset = pos;
        segment.pts_ticks = be32(data, pos + 2);
        segment.dts_ticks = be32(data, pos + 6);
        segment.seg_type = data[pos + 10];
        segment.payload_length = static_cast<size_t>(data[pos + 11]) << 8 | data[pos + 12];
        segment.payload_offset = pos + kHeaderSize;
        segment.end_offset = segment.payload_offset + segment.payload_length;
        if (segment.end_offset > n) break;
        pos = segment.end_offset;
        out.segments.push_back(segment);
    }
    return out;
}

std::vector<PgsDisplayEvent> extract_pgs_events(std::span<const PgsSegment> segments, std::span<const uint8_t> data) {
    std::vector<PgsDisplayEvent> events;
    std::optional<int64_t> start_pts;
    int64_t start_index = 0;
    int64_t object_count = 0;
    std::optional<int64_t> last_in_event;
    const auto close = [&](std::optional<int64_t> end_pts) {
        events.push_back({*start_pts, end_pts, start_index, last_in_event.value_or(start_index), object_count});
        start_pts.reset();
        object_count = 0;
    };
    for (size_t i = 0; i < segments.size(); i++) {
        const PgsSegment &segment = segments[i];
        if (segment.seg_type != kPresentation) {
            last_in_event = static_cast<int64_t>(i);
            continue;
        }
        // a presentation segment too short to say is neither a palette update nor showing anything
        const bool long_enough = segment.payload_length >= 11;
        const bool palette_update = long_enough && (data[segment.payload_offset + 8] & 0x80) != 0;
        const int64_t objects = long_enough ? data[segment.payload_offset + 10] : 0;
        if (palette_update) {
            // the colours change while the subtitle stays: no boundary
            last_in_event = static_cast<int64_t>(i);
            continue;
        }
        if (start_pts) close(segment.pts_ticks);
        if (objects > 0) {
            start_pts = segment.pts_ticks;
            start_index = static_cast<int64_t>(i);
            object_count = objects;
        }
        last_in_event = static_cast<int64_t>(i);
    }
    if (start_pts) close(std::nullopt);
    return events;
}

Result<PgsShift> shift_pgs(std::span<const uint8_t> data, double delay_ms, const FrameMapping *mapping,
                           bool frame_alignment_audit, bool drop_negative, std::vector<std::string> *log) {
    const auto say = [log](std::string line) {
        if (log) log->push_back(std::move(line));
    };
    const PgsSegments walked = walk_pgs_segments(data);
    const std::vector<PgsSegment> &segments = walked.segments;
    PgsShift result;
    result.requested_delay_ms = delay_ms;
    result.invalid_segments = walked.invalid;
    if (segments.empty()) {
        result.data.assign(data.begin(), data.end());
        return result;
    }
    int64_t earliest = segments[0].pts_ticks;
    int64_t latest = segments[0].pts_ticks;
    for (const PgsSegment &s : segments) {
        earliest = std::min(earliest, s.pts_ticks);
        latest = std::max(latest, s.pts_ticks);
    }

    const bool need_events = mapping != nullptr || (drop_negative && delay_ms < 0.5);
    const std::vector<PgsDisplayEvent> events =
        need_events ? extract_pgs_events(segments, data) : std::vector<PgsDisplayEvent>();

    int64_t applied_ms = py::round_half_even(delay_ms);
    if (mapping) {
        std::vector<double> endpoints;
        for (const PgsDisplayEvent &e : events)
            endpoints.push_back(static_cast<double>(e.start_pts_ticks) / kPgsTicksPerMs);
        for (const PgsDisplayEvent &e : events)
            if (e.end_pts_ticks) endpoints.push_back(static_cast<double>(*e.end_pts_ticks) / kPgsTicksPerMs);
        result.delay_choice = choose_uniform_delay(endpoints, delay_ms, *mapping);
        applied_ms = result.delay_choice->applied_ms;
    }
    const int64_t delta_ticks = applied_ms * kPgsTicksPerMs;

    std::vector<bool> dropped(segments.size(), false);
    if (delta_ticks < 0 && drop_negative)
        for (const PgsDisplayEvent &e : events)
            if (e.start_pts_ticks + delta_ticks < 0) {
                for (int64_t i = e.start_segment_index; i <= e.end_segment_index; i++)
                    dropped[static_cast<size_t>(i)] = true;
                result.events_dropped++;
                say(std::format("[PGSTiming] dropping event @ {:.3f} ms (would shift to {:.3f} ms)",
                                static_cast<double>(e.start_pts_ticks) / kPgsTicksPerMs,
                                static_cast<double>(e.start_pts_ticks + delta_ticks) / kPgsTicksPerMs));
            }

    if (frame_alignment_audit && mapping) {
        Tier2FrameAlignment tier2;
        tier2.frame_period_ms = mapping->target->frame_duration_ms();
        tier2.target_fps = 1000.0 / tier2.frame_period_ms;
        tier2.frame_shift = mapping->nominal_shift(delay_ms);
        tier2.grid_label = mapping->target->label();
        const auto endpoint = [&](const char *role, size_t event, int64_t ticks) {
            const double source_ms = static_cast<double>(ticks) / kPgsTicksPerMs;
            const double shifted_ms = source_ms + static_cast<double>(applied_ms);
            return audit_endpoint(role, static_cast<int64_t>(event), source_ms, shifted_ms,
                                  py::round_half_even(shifted_ms), delay_ms, *mapping);
        };
        for (size_t e = 0; e < events.size(); e++) {
            if (dropped[static_cast<size_t>(events[e].start_segment_index)]) continue;
            const EndpointAudit start = endpoint("start", e, events[e].start_pts_ticks);
            tier2.starts_total++;
            if (start.on_target)
                tier2.starts_on_target++;
            else
                tier2.max_start_drift_ms = std::max(tier2.max_start_drift_ms, std::abs(start.would_be_correction_ms));
            tier2.endpoints.push_back(start);
            if (!events[e].end_pts_ticks) continue;
            const EndpointAudit end = endpoint("end", e, *events[e].end_pts_ticks);
            tier2.ends_total++;
            if (end.on_target)
                tier2.ends_on_target++;
            else
                tier2.max_end_drift_ms = std::max(tier2.max_end_drift_ms, std::abs(end.would_be_correction_ms));
            tier2.endpoints.push_back(end);
        }
        tier2.starts_drifted = tier2.starts_total - tier2.starts_on_target;
        tier2.ends_drifted = tier2.ends_total - tier2.ends_on_target;
        result.tier2 = std::move(tier2);
    }

    // every segment that stays, its times moved
    for (const PgsSegment &segment : segments) {
        if (dropped[static_cast<size_t>(segment.index)]) {
            result.segments_dropped++;
            continue;
        }
        const size_t at = result.data.size();
        result.data.insert(result.data.end(), data.begin() + static_cast<ptrdiff_t>(segment.header_offset),
                           data.begin() + static_cast<ptrdiff_t>(segment.end_offset));
        const int64_t new_pts = std::max<int64_t>(segment.pts_ticks + delta_ticks, 0);
        const int64_t new_dts = std::max<int64_t>(segment.dts_ticks + delta_ticks, 0);
        if (new_pts > UINT32_MAX || (segment.dts_ticks > 0 && new_dts > UINT32_MAX))
            return fail(Msg::BitmapShiftFailed,
                        std::format("a PGS time moved by {:+d} ms no longer fits the format's 32 bits", applied_ms));
        put_be32(result.data, at + 2, new_pts);
        if (segment.dts_ticks > 0) put_be32(result.data, at + 6, new_dts);
        result.segments_shifted++;
    }

    result.segments_scanned = static_cast<int64_t>(segments.size());
    result.applied_delay_ms = applied_ms;
    result.delta_ticks = delta_ticks;
    result.earliest_pts_ms = static_cast<double>(earliest) / kPgsTicksPerMs;
    result.latest_pts_ms = static_cast<double>(latest) / kPgsTicksPerMs;

    if (result.delay_choice) say(describe_delay_choice("PGSTiming", *result.delay_choice));
    say(std::format("[PGSTiming] shifted {}/{} segments by {:+d} ms (requested {:+.3f} ms), dropped {} event(s) / {} "
                    "segment(s), invalid {}",
                    result.segments_shifted, segments.size(), applied_ms, delay_ms, result.events_dropped,
                    result.segments_dropped, walked.invalid));
    if (result.tier2) {
        const Tier2FrameAlignment &t = *result.tier2;
        const int64_t drifted = t.starts_drifted + t.ends_drifted;
        say(std::format(
            "[PGSTiming] frame audit ({:.3f} fps, frame_shift {:+d}): {}/{} starts on target, {}/{} ends on target{}",
            t.target_fps, t.frame_shift, t.starts_on_target, t.starts_total, t.ends_on_target, t.ends_total,
            drifted > 0 ? std::format(" — {} endpoint(s) drifted (max start ±{} ms, max end ±{} ms)", drifted,
                                      t.max_start_drift_ms, t.max_end_drift_ms)
                        : std::string()));
    }
    return result;
}

} // namespace vsg::subtitles
