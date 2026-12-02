// `vsg-unit bitmap-timing <cases.json>`: runs src/subtitles/bitmap_audit.h,
// vobsub_timing.h and pgs_timing.h on the cases of
// tests/data/bitmap_timing.json and prints what each gave, one JSON value per
// line. tests/test_bitmap_timing.py compares that with what the Python app
// gave. A float is printed as its 8 bytes in hex. The tracks a case names are
// read from the folder image_subs beside the cases' file.

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include <json.hpp>

#include "media/hash.h"
#include "subtitles/bitmap_audit.h"
#include "subtitles/pgs_timing.h"
#include "subtitles/vobsub_timing.h"
#include "values.h"

namespace {

using nlohmann::json;
using namespace vsg::subtitles;
using unit::float_bits;

const json *g_timelines = nullptr;
std::string g_folder;

std::string read_file(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string unhex(const std::string &hex) {
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    return out;
}

std::string hexed(const std::string &text) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (unsigned char c : text) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

std::span<const uint8_t> bytes_of(const std::string &text) {
    return {reinterpret_cast<const uint8_t *>(text.data()), text.size()};
}

std::unique_ptr<FrameGrid> grid_of(const json &spec) {
    if (spec.contains("clock"))
        return std::make_unique<FrameClock>(spec["clock"][0].get<int64_t>(), spec["clock"][1].get<int64_t>());
    return std::make_unique<FrameTable>(*FrameTable::from_timestamps(
        (*g_timelines)[spec["table"].get<std::string>()].get<std::vector<double>>(), "ffms2 index"));
}

// A case's frame mapping with the two grids it points at.
struct Mapping {
    std::unique_ptr<FrameGrid> source, target;
    FrameMapping mapping;
    bool given = false;

    explicit Mapping(const json &spec) {
        if (spec.is_null()) return;
        given = true;
        source = grid_of(spec["source"]);
        target = grid_of(spec["target"]);
        mapping.source = source.get();
        mapping.target = target.get();
        if (spec.contains("frame_offset")) mapping.frame_offset = spec["frame_offset"].get<int64_t>();
        if (spec.contains("fps"))
            mapping.fps = vsg::Rational(spec["fps"][0].get<int64_t>(), spec["fps"][1].get<int64_t>());
        mapping.whole_frame_delay = spec.value("whole_frame_delay", false);
    }
    const FrameMapping *get() const { return given ? &mapping : nullptr; }
};

json choice_json(const UniformDelayChoice &c) {
    return {float_bits(c.requested_ms), c.applied_ms, c.plain_round_ms, c.method, c.on_target,
            c.plain_on_target,          c.total,      c.changed()};
}

json choice_json(const std::optional<UniformDelayChoice> &c) {
    return c ? choice_json(*c) : json(nullptr);
}

json tier2_json(const std::optional<Tier2FrameAlignment> &tier2) {
    if (!tier2) return nullptr;
    const Tier2FrameAlignment &t = *tier2;
    json endpoints = json::array();
    for (const EndpointAudit &e : t.endpoints)
        endpoints.push_back({e.event_index, e.role, float_bits(e.source_ms), float_bits(e.shifted_ms), e.source_frame,
                             e.target_frame, e.actual_frame, e.on_target, e.would_be_correction_ms});
    return {{"numbers",
             {float_bits(t.target_fps), float_bits(t.frame_period_ms), t.frame_shift, t.starts_total,
              t.starts_on_target, t.ends_total, t.ends_on_target, t.starts_drifted, t.ends_drifted,
              t.max_start_drift_ms, t.max_end_drift_ms, t.all_starts_on_target(), t.all_ends_on_target()}},
            {"grid_label", t.grid_label},
            {"endpoints", endpoints}};
}

json optional_whole(const std::optional<int64_t> &x) {
    return x ? json(*x) : json(nullptr);
}

json run(const json &c) {
    const std::string op = c["op"];
    if (op == "tier1") {
        std::vector<BitmapEvent> events;
        for (const json &e : c["events"]) {
            BitmapEvent event;
            event.start_ms = e[0];
            if (!e[1].is_null()) event.end_ms = e[1].get<double>();
            events.push_back(std::move(event));
        }
        const std::optional<double> video =
            c["video"].is_null() ? std::nullopt : std::optional<double>(c["video"].get<double>());
        const Tier1Sanity r = tier1_sanity(events, video, c["dropped"], c["clamped"]);
        return {r.events_total,
                r.events_dropped_pre_shift,
                r.events_clamped_start,
                r.events_overflow_video,
                r.events_zero_duration,
                r.events_negative_duration,
                r.events_excessive_duration,
                r.events_below_min_duration,
                r.monotonicity_violations,
                r.video_duration_known,
                r.has_any()};
    }
    if (op == "choose") {
        const Mapping m(c["mapping"]);
        const std::vector<double> times = c["endpoints"];
        const double delay = c["delay"];
        const UniformDelayChoice choice = choose_uniform_delay(times, delay, m.mapping);
        json intended = json::array(), source = json::array(), in_target = json::array();
        for (size_t i = 0; i < 12 && i < times.size(); i++) {
            intended.push_back(m.mapping.intended_frame(times[i], delay));
            source.push_back(m.mapping.source_frame(times[i]));
        }
        for (int64_t frame :
             {int64_t{-1}, int64_t{0}, int64_t{199}, int64_t{200}, int64_t{2999}, int64_t{3000}, int64_t{1000000000}})
            in_target.push_back(m.mapping.in_target(frame));
        return {{"choice", choice_json(choice)},
                {"line", describe_delay_choice("PGSTiming", choice)},
                {"nominal", m.mapping.nominal_shift(delay)},
                {"frame_based", m.mapping.frame_based()},
                {"intended", intended},
                {"source", source},
                {"in_target", in_target}};
    }
    if (op == "window") {
        const auto grid = grid_of(c["grid"]);
        json rows = json::array();
        for (const json &f : c["frames"]) {
            const int64_t frame = f;
            const auto [lo, hi] = integer_ms_window_for_frame(frame, *grid);
            const double low = static_cast<double>(lo), high = static_cast<double>(hi);
            json picks = json::array();
            for (double wanted : {low - 3.2, low + 0.0, (low + high) / 2, low + 0.5, low + 1.5, high + 0.0, high + 7.7})
                picks.push_back(optional_whole(pick_integer_ms_in_frame(wanted, frame, *grid)));
            rows.push_back({lo, hi, picks});
        }
        return rows;
    }
    if (op == "vobsub") {
        const std::string idx =
            c.contains("idx_hex") ? unhex(c["idx_hex"]) : read_file(g_folder + c["idx"].get<std::string>());
        const bool has_sub = !c["sub"].is_null();
        const std::string sub = has_sub ? read_file(g_folder + c["sub"].get<std::string>()) : std::string();
        const std::optional<std::span<const uint8_t>> sub_data = has_sub ? std::optional(bytes_of(sub)) : std::nullopt;
        const Mapping m(c["mapping"]);
        std::vector<std::string> log;
        const VobSubShift r = shift_vobsub(idx, sub_data, c["delay"], m.get(), c["audit"], c["drop_negative"], &log);
        const std::vector<IdxTimestamp> found = parse_idx_timestamps(idx);
        const IdxEndTimes ends_found = infer_idx_end_times(found, sub_data);
        json entries = json::array(), ends = json::array();
        for (size_t i = 0; i < found.size(); i++) {
            entries.push_back(
                {found[i].index, found[i].timestamp_ms, found[i].filepos, found[i].line_start, found[i].line_end});
            ends.push_back({ends_found.end_ms[i], ends_found.source[i]});
        }
        return {
            {"idx_hex", hexed(r.idx_text)},
            {"result",
             {r.entries_total, r.entries_shifted, r.entries_dropped, r.delay_lines_stripped,
              float_bits(r.requested_delay_ms), r.applied_delay_ms, r.earliest_timestamp_ms, r.latest_timestamp_ms}},
            {"choice", choice_json(r.delay_choice)},
            {"tier2", tier2_json(r.tier2)},
            {"sources", r.end_time_sources},
            {"log", log},
            {"entries", entries},
            {"ends", ends}};
    }
    if (op == "pgs") {
        const std::string data =
            c.contains("hex") ? unhex(c["hex"]) : read_file(g_folder + c["sup"].get<std::string>());
        const PgsSegments walked = walk_pgs_segments(bytes_of(data));
        const std::vector<PgsDisplayEvent> shown = extract_pgs_events(walked.segments, bytes_of(data));
        const Mapping m(c["mapping"]);
        std::vector<std::string> log;
        const auto shifted = shift_pgs(bytes_of(data), c["delay"], m.get(), c["audit"], c["drop_negative"], &log);
        if (!shifted) return {{"raises", true}};
        const PgsShift &r = *shifted;
        vsg::media::Sha256 sum;
        sum.update(r.data);
        json first = json::array(), events = json::array();
        for (size_t i = 0; i < 6 && i < walked.segments.size(); i++) {
            const PgsSegment &s = walked.segments[i];
            first.push_back({s.header_offset, s.end_offset, s.pts_ticks, s.dts_ticks, s.seg_type});
        }
        for (const PgsDisplayEvent &e : shown)
            events.push_back({e.start_pts_ticks, optional_whole(e.end_pts_ticks), e.start_segment_index,
                              e.end_segment_index, e.composition_object_count});
        return {{"sha256", sum.hex()},
                {"size", r.data.size()},
                {"result",
                 {r.segments_scanned, r.segments_shifted, r.segments_dropped, r.events_dropped,
                  float_bits(r.requested_delay_ms), r.applied_delay_ms, r.delta_ticks, r.invalid_segments,
                  float_bits(r.earliest_pts_ms), float_bits(r.latest_pts_ms)}},
                {"choice", choice_json(r.delay_choice)},
                {"tier2", tier2_json(r.tier2)},
                {"log", log},
                {"segments", {walked.segments.size(), walked.invalid, first}},
                {"events", events}};
    }
    return {{"unknown", op}};
}

} // namespace

int run_bitmap_cases(const char *path) {
    std::ifstream in(path);
    const json file = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    g_timelines = &file["timelines"];
    const std::string where = path;
    const size_t slash = where.rfind('/');
    g_folder = (slash == std::string::npos ? std::string() : where.substr(0, slash + 1)) + "image_subs/";
    for (const json &c : file["cases"]) std::printf("%s\n", run(c).dump().c_str());
    return 0;
}
