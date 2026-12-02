// `vsg-unit frame-timing <cases.json>`: runs src/subtitles/frame_grid.h and
// surgical_rounding.h (and the index file's name, src/media/frame_index.h)
// on the cases of tests/data/frame_timing.json and prints what each gave,
// one JSON value per line. tests/test_frame_timing.py compares that with
// what the Python app gave. A float is printed as its 8 bytes in hex.

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#include <json.hpp>

#include "base/pystats.h"
#include "media/frame_index.h"
#include "subtitles/frame_grid.h"
#include "subtitles/surgical_rounding.h"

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

const json *g_timelines = nullptr;
const json *g_queries = nullptr;

std::vector<double> timeline(const std::string &name) {
    return (*g_timelines)[name].get<std::vector<double>>();
}
std::vector<double> queries(const std::string &name) {
    return (*g_queries)[name].get<std::vector<double>>();
}

FrameTable table_of(const std::string &name) {
    return *FrameTable::from_timestamps(timeline(name), "ffms2 index");
}

// {"clock": [num, den]} or {"table": name}
std::unique_ptr<FrameGrid> grid_of(const json &spec) {
    if (spec.contains("clock"))
        return std::make_unique<FrameClock>(spec["clock"][0].get<int64_t>(), spec["clock"][1].get<int64_t>());
    return std::make_unique<FrameTable>(table_of(spec["table"].get<std::string>()));
}

json optional_frame(const std::optional<int64_t> &frame) {
    return frame ? json(*frame) : json(nullptr);
}

json notes(const FrameTable &table, const FrameClock *clock) {
    json out = json::array();
    for (const FrameGridNote &note : timeline_notes(table, clock))
        out.push_back({note.warning ? "warning" : "info", note.message, note.label});
    return out;
}

json single(const SurgicalRound &r) {
    return {r.centisecond_ms, r.rounded_ms, r.was_adjusted, r.target_frame, r.floor_frame, r.method};
}
json event(const SurgicalEvent &e) {
    return {single(e.start), single(e.end), e.duration_preserved, e.coordination_applied};
}

json run(const json &c) {
    const std::string op = c["op"];
    if (op == "clock") {
        const FrameClock clock(c["clock"][0].get<int64_t>(), c["clock"][1].get<int64_t>());
        json frame_ms = json::array(), frame_of = json::array(), on_frame = json::array();
        for (const int64_t n : c["ns"].get<std::vector<int64_t>>()) frame_ms.push_back(clock.frame_ms_whole(n));
        for (const double t : c["times"].get<std::vector<double>>()) {
            frame_of.push_back(clock.frame_of(t));
            on_frame.push_back(clock.is_on_frame(t));
        }
        return {{"frame_ms", frame_ms},
                {"frame_of", frame_of},
                {"on_frame", on_frame},
                {"duration", bits(clock.frame_duration_ms())},
                {"label", clock.label()}};
    }
    if (op == "table") {
        const std::string name = c["name"];
        const auto made = FrameTable::from_timestamps(timeline(name), "ffms2 index");
        if (!made) return {{"fails", made.error().text}};
        const FrameTable &table = *made;
        json times = json::array(), frame_of = json::array(), frame_ms = json::array(), at = json::array(),
             gaps = json::array();
        for (const double t : table.times_ms()) times.push_back(bits(t));
        for (const double t : queries(name)) {
            frame_of.push_back(table.frame_of(t));
            at.push_back(optional_frame(frame_at(table, t)));
        }
        for (const int64_t n : c["ns"].get<std::vector<int64_t>>()) frame_ms.push_back(bits(table.frame_ms(n)));
        const TimelineCheck check = check_timeline(table);
        for (const TimelineGap &gap : check.gaps)
            gaps.push_back({gap.frame, bits(gap.before_ms), bits(gap.after_ms), bits(gap.jump_ms())});
        const FrameClock film(24000, 1001), ntsc(30000, 1001), odd(2997, 100);
        return {{"times", times},
                {"nominal", bits(table.nominal_frame_ms())},
                {"label", table.label()},
                {"frame_of", frame_of},
                {"frame_ms", frame_ms},
                {"frame_at", at},
                {"timeline", {bits(check.first_frame_ms), bits(check.regular_max_ms), gaps}},
                {"notes",
                 {{"none", notes(table, nullptr)},
                  {"24000/1001", notes(table, &film)},
                  {"30000/1001", notes(table, &ntsc)},
                  {"2997/100", notes(table, &odd)}}}};
    }
    if (op == "frame_at") {
        const auto grid = grid_of(c["grid"]);
        json out = json::array();
        for (const double t : queries(c["ask"])) out.push_back(optional_frame(frame_at(*grid, t)));
        return out;
    }
    if (op == "shift") {
        const auto source = grid_of(c["source"]), target = grid_of(c["target"]);
        FrameShift shift{source.get(), target.get(), c["frames"].get<int64_t>(), std::nullopt,
                         c["per_frame"].get<bool>()};
        if (!c["source_end"].is_null()) shift.source_end = c["source_end"].get<int64_t>();
        const std::vector<double> delays = c["delays"];
        const std::vector<double> asked = queries(c["ask"]);
        json shifted = json::array();
        for (size_t i = 0; i < asked.size(); i++) shifted.push_back(bits(shift.shifted_ms(asked[i], delays[i % 4])));
        return {{"shifted", shifted}, {"coverage", shift.coverage()}};
    }
    if (op == "surgical") {
        const auto grid = grid_of(c["grid"]);
        const int64_t precision = c["precision"];
        json singles = json::array(), events = json::array(), batch = json::array();
        for (const double t : c["times"].get<std::vector<double>>())
            singles.push_back(single(surgical_round_single(t, *grid, precision)));
        std::vector<Event> lines;
        for (const json &e : c["events"]) {
            events.push_back(event(surgical_round_event(e[0].get<double>(), e[1].get<double>(), *grid, precision)));
            Event line;
            line.start_ms = e[0];
            line.end_ms = e[1];
            line.is_comment = e[2];
            lines.push_back(line);
        }
        const SurgicalBatch done = surgical_round_batch(lines, *grid, precision);
        for (const auto &[index, result] : done.results) batch.push_back({index, event(result)});
        const SurgicalStats &s = done.stats;
        return {{"single", singles},
                {"event", events},
                {"batch", batch},
                {"stats",
                 {s.total_events, s.total_timing_points, s.starts_adjusted, s.ends_adjusted, s.ends_coordinated,
                  s.durations_preserved, s.durations_changed, s.points_identical_to_floor,
                  s.points_different_from_floor, s.events_with_adjustments}}};
    }
    if (op == "match") {
        const FrameTable source = table_of(c["source"]), target = table_of(c["target"]);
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
        std::vector<std::string> log;
        const auto match = matched_frame_range(source, target, details, c["allow_tail"], c["allow_creep"], log);
        return {{"match", match ? json{match->frames, match->source_end, bits(match->creep_ms)} : json(nullptr)},
                {"log", log}};
    }
    if (op == "timecodes") {
        const auto times = parse_timecodes_v2(unhex(c["text"]));
        if (!times) return {{"fails", true}};
        json out = json::array();
        for (const double t : *times)
            out.push_back(std::isfinite(t) ? bits(t) : std::isnan(t) ? "nan" : t > 0 ? "inf" : "-inf");
        return out;
    }
    if (op == "format_clock") {
        json out = json::array();
        for (const double v : c["values"].get<std::vector<double>>()) out.push_back(format_clock(v));
        return out;
    }
    if (op == "index_name")
        return vsg::media::frame_index_name(c["path"].get<std::string>(), c["full"].get<std::string>(),
                                            c["size"].get<int64_t>(), c["mtime"].get<int64_t>());
    if (op == "stats") {
        const std::vector<double> values = c["values"];
        return {bits(vsg::pystats::fsum(values)), bits(vsg::pystats::fmean(values)),
                bits(vsg::pystats::median(values))};
    }
    return {{"unknown", op}};
}

} // namespace

int run_frame_cases(const char *path) {
    std::ifstream in(path);
    const json file = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    g_timelines = &file["timelines"];
    g_queries = &file["queries"];
    for (const json &c : file["cases"]) std::printf("%s\n", run(c).dump().c_str());
    return 0;
}
