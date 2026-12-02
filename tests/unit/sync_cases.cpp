// `vsg-unit subtitle-sync <cases.json>`: runs src/subtitles/sync.h,
// duration_audit.h and the writers' rounding with a frame grid on the cases
// of tests/data/subtitle_sync.json and prints what each gave, one JSON value
// per line. tests/test_subtitle_sync.py compares that with what the Python
// app gave. A float is printed as its 8 bytes in hex.

#include <bit>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#include <json.hpp>

#include "subtitles/duration_audit.h"
#include "subtitles/files.h"
#include "subtitles/sync.h"
#include "values.h"

namespace {

using nlohmann::json;
using namespace vsg::subtitles;

std::string bits(double x) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(x)));
    return text;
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

const json *g_timelines = nullptr;

FrameTable table_of(const std::string &name) {
    return *FrameTable::from_timestamps((*g_timelines)[name].get<std::vector<double>>(), "ffms2 index");
}

std::unique_ptr<FrameGrid> grid_of(const json &spec) {
    if (spec.is_null()) return nullptr;
    if (spec.contains("clock"))
        return std::make_unique<FrameClock>(spec["clock"][0].get<int64_t>(), spec["clock"][1].get<int64_t>());
    return std::make_unique<FrameTable>(table_of(spec["table"].get<std::string>()));
}

// [start, end, is a comment(, text)] lines as events
std::vector<Event> events_of(const json &lines) {
    std::vector<Event> events;
    for (size_t i = 0; i < lines.size(); i++) {
        Event e;
        e.start_ms = lines[i][0];
        e.end_ms = lines[i][1];
        e.is_comment = lines[i][2];
        e.text = lines[i].size() > 3 ? lines[i][3].get<std::string>() : "line " + std::to_string(i);
        events.push_back(std::move(e));
    }
    return events;
}

json optional_whole(const std::optional<int64_t> &x) {
    return x ? json(*x) : json(nullptr);
}

json after(const std::vector<Event> &events) {
    json out = json::array();
    for (const Event &e : events) {
        json sync = nullptr;
        if (e.sync)
            sync = {bits(e.sync->original_start_ms),
                    bits(e.sync->original_end_ms),
                    bits(e.sync->start_adjustment_ms),
                    bits(e.sync->end_adjustment_ms),
                    e.sync->snapped_to_frame,
                    optional_whole(e.sync->target_frame_start),
                    optional_whole(e.sync->target_frame_end)};
        out.push_back({bits(e.start_ms), bits(e.end_ms), sync});
    }
    return out;
}

json fields(const Fields &all) {
    return unit::fields_json(all);
}

json stats(const SurgicalStats &s) {
    return {s.total_events,           s.total_timing_points,       s.starts_adjusted,
            s.ends_adjusted,          s.ends_coordinated,          s.durations_preserved,
            s.durations_changed,      s.points_identical_to_floor, s.points_different_from_floor,
            s.events_with_adjustments};
}

json audit(const DurationAudit &a) {
    return {a.track_label,
            a.video_duration_ms ? json(bits(*a.video_duration_ms)) : json(nullptr),
            a.events_total,
            a.events_overflow,
            a.events_start_past_video,
            bits(a.max_end_ms),
            bits(a.overflow_ms),
            a.clamp_applied,
            a.events_clamped,
            a.events_dropped,
            a.has_overflow()};
}

json run(const json &c) {
    const std::string op = c["op"];
    if (op == "delay") {
        Data data;
        data.events = events_of(c["lines"]);
        int64_t count = 0;
        if (c["shift"].is_null()) {
            count = apply_delay_to_events(data, c["delay"], c["snapped"]);
        } else {
            const json &s = c["shift"];
            const auto source = grid_of(s["source"]), target = grid_of(s["target"]);
            FrameShift shift{source.get(), target.get(), s["frames"].get<int64_t>(), std::nullopt,
                             s["per_frame"].get<bool>()};
            if (!s["source_end"].is_null()) shift.source_end = s["source_end"].get<int64_t>();
            count = apply_delay_to_events(data, c["delay"], c["snapped"], &shift);
        }
        return {{"count", count}, {"events", after(data.events)}};
    }
    if (op == "frame_shift") {
        const auto target = grid_of(c["target"]);
        std::optional<FrameTable> source;
        if (!c["source"].is_null()) source = table_of(c["source"]);
        std::optional<FrameClock> clock;
        if (!c["clock"].is_null()) clock.emplace(c["clock"][0].get<int64_t>(), c["clock"][1].get<int64_t>());
        const json &d = c["details"];
        MatchDetails details;
        details.reason = d.value("reason", "");
        if (d.contains("index_consensus_frames"))
            details.index_consensus_frames = d["index_consensus_frames"].get<int64_t>();
        details.pts_delta_frames = d.value("pts_delta_frames", int64_t{0});
        if (d.contains("video_offset_ms")) details.video_offset_ms = d["video_offset_ms"].get<double>();
        if (d.contains("source_fps")) details.source_fps = d["source_fps"].get<double>();
        if (d.contains("target_fps")) details.target_fps = d["target_fps"].get<double>();
        if (d.contains("compared_source_end")) details.compared_source_end = d["compared_source_end"].get<int64_t>();
        if (d.contains("frame_offset")) details.frame_offset = d["frame_offset"].get<int64_t>();
        int64_t read = 0;
        std::vector<std::string> log, warnings;
        const auto shift = build_frame_shift(
            [&]() -> const FrameTable * {
                read++;
                return source ? &*source : nullptr;
            },
            target.get(), clock ? &*clock : nullptr, details, c["global_shift"], c["fallback"], log, warnings);
        json made = nullptr;
        if (shift) {
            const auto kind = [](const FrameGrid *grid) {
                return dynamic_cast<const FrameClock *>(grid) ? "clock" : "table";
            };
            made = {kind(shift->source), kind(shift->target), shift->frames, optional_whole(shift->source_end),
                    shift->per_frame,    shift->coverage()};
        }
        return {{"shift", made}, {"log", log}, {"warnings", warnings}, {"source_read", read}};
    }
    if (op == "time_based") {
        Data data;
        data.events = events_of(c["lines"]);
        std::vector<std::string> log;
        const OperationResult result = time_based_sync(data, c["delay"], c["raw"], log);
        const OperationRecord &record = data.operations.at(0);
        return {{"result",
                 {result.success, result.operation, result.events_affected, result.styles_affected, result.summary,
                  fields(result.details), result.error ? json(*result.error) : json(nullptr)}},
                {"record",
                 {record.operation, fields(record.parameters), record.events_affected, record.styles_affected,
                  record.summary}},
                {"log", log},
                {"events", after(data.events)}};
    }
    if (op == "save") {
        const auto grid = grid_of(c["grid"]);
        json out = json::object();
        for (const char *mode : {"floor", "round", "ceil"})
            for (const char *kind : {"ass", "srt"}) {
                auto data = read_ass(unhex(c["ass"]), "in.ass");
                if (!data) return {{"fails", "read"}};
                for (size_t i = 0; i < c["times"].size(); i++) {
                    data->events[i].start_ms = c["times"][i][0];
                    data->events[i].end_ms = c["times"][i][1];
                }
                SurgicalStats done;
                const auto bytes = std::string(kind) == "ass" ? ass_bytes(*data, mode, grid.get(), &done)
                                                              : srt_bytes(*data, mode, grid.get(), &done);
                out[std::string(kind) + ":" + mode] =
                    bytes ? json{hexed(*bytes), grid ? stats(done) : json(nullptr)} : json{{"fails", true}};
            }
        return out;
    }
    if (op == "clamp") {
        const std::optional<double> duration = c["duration"].get<double>();
        const std::vector<Event> before = events_of(c["lines"]);
        std::vector<Event> events = before;
        const ClampResult result = clamp_events_to_video_end(events, *duration);
        json actions = json::array(), left = json::array();
        for (const ClampAction &a : result.actions)
            actions.push_back({a.event_index, a.action, bits(a.start_ms), bits(a.end_ms),
                               a.new_end_ms ? json(bits(*a.new_end_ms)) : json(nullptr), a.text_preview});
        for (const Event &e : events) left.push_back({bits(e.start_ms), bits(e.end_ms), e.is_comment, e.text});
        return {{"audit", audit(audit_subtitle_duration(before, duration, "Track 3"))},
                {"audit_unknown", audit(audit_subtitle_duration(before, std::nullopt, "Track 3"))},
                {"clamp",
                 {bits(result.video_duration_ms), result.clamp_target_ms, result.events_clamped, result.events_dropped,
                  result.touched(), actions}},
                {"events", left},
                {"audit_after", audit(audit_subtitle_duration(events, duration, "ASS (jpn)", &result))}};
    }
    return {{"unknown", op}};
}

} // namespace

int run_sync_cases(const char *path) {
    std::ifstream in(path);
    const json file = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    g_timelines = &file["timelines"];
    for (const json &c : file["cases"]) std::printf("%s\n", run(c).dump().c_str());
    return 0;
}
