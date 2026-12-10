#include "subtitles/picture_map_move.h"

#include <algorithm>
#include <cmath>
#include <format>

#include <json.hpp>

namespace vsg::subtitles {

namespace {

constexpr double kHalfMs = 1001.0 / 60.0;

// The first place in a rising row whose value is at least `value`.
int64_t first_at_least(const std::vector<double> &row, double value) {
    return std::lower_bound(row.begin(), row.end(), value) - row.begin();
}

} // namespace

PictureMapMove move_by_picture_map(Data &data, const PictureTimes &map, int64_t unit_ms) {
    PictureMapMove out;
    const auto frames = static_cast<int64_t>(map.other_time_s.size());
    const auto halves = static_cast<int64_t>(map.half_time_s.size());
    const auto unit = static_cast<double>(unit_ms);
    std::vector<double> theirs(map.other_time_s.size()), ours(map.half_time_s.size());
    for (size_t i = 0; i < theirs.size(); i++) theirs[i] = map.other_time_s[i] * 1000.0;
    for (size_t i = 0; i < ours.size(); i++) ours[i] = map.half_time_s[i] * 1000.0;
    const auto down = [&](double ms) { return std::floor(ms / unit + 1e-6) * unit; };
    // the half a written time is first seen on
    const auto seen_on = [&](double ms) { return first_at_least(ours, ms - 0.01); };

    const auto move = [&](double t) {
        MovedTime moved;
        moved.from_ms = t;
        // the frame of the other video on screen from this time (a time up to 1 ms after a frame's own still
        // means that frame: times are written rounded)
        const int64_t c = first_at_least(theirs, t - 1.0);
        const int64_t h = c < frames ? map.first_half[static_cast<size_t>(c)] : halves;
        if (c >= frames || h < 0 || h >= halves) {
            moved.to_ms = std::max(down(t - map.distance_ms), 0.0);
            out.not_placed++;
            return moved;
        }
        moved.placed = true;
        moved.other_frame = c;
        moved.half = h;
        moved.frame = map.half_frame[static_cast<size_t>(h)];
        for (int64_t g = h; g > 0 && map.half_frame[static_cast<size_t>(g - 1)] == moved.frame; g--)
            moved.half_of_frame++;
        const double at = ours[static_cast<size_t>(h)];
        const double before = h > 0 ? ours[static_cast<size_t>(h - 1)] : at - kHalfMs;
        const double early = std::clamp(theirs[static_cast<size_t>(c)] - t, 0.0, 40.0);
        double v = down(at - early);
        if (v <= before + 0.5) v = down(before) + unit; // not out of the half: the first step after the half before
        if (v > at + 0.01) v = down(at);
        moved.to_ms = std::max(v, 0.0);
        if (seen_on(moved.to_ms) != h) out.read_back_wrong++;
        // where the one distance alone puts that frame: the first half at or after its time less the distance
        const int64_t alone = first_at_least(ours, theirs[static_cast<size_t>(c)] - map.distance_ms - 1e-3);
        moved.from_distance_halves = h - std::min(alone, halves - 1);
        return moved;
    };

    const std::vector<Event> before = data.events;
    for (size_t i = 0; i < data.events.size(); i++) {
        Event &event = data.events[i];
        if (event.is_comment) continue;
        MovedLine line;
        line.line = static_cast<int64_t>(i);
        line.start = move(event.start_ms);
        line.end = move(event.end_ms);
        if (!line.start.placed) line.flags.emplace_back("start not covered by the map: moved by the one distance");
        if (!line.end.placed) line.flags.emplace_back("end not covered by the map: moved by the one distance");
        if (line.end.to_ms <= line.start.to_ms && event.end_ms > event.start_ms) {
            // its frames all lie on one half of Source 1: it is shown for one stored frame
            line.end.to_ms = line.start.to_ms + std::max(down(2 * kHalfMs), unit);
            line.flags.emplace_back("shorter than a half on Source 1: shown for one stored frame");
        }
        if (line.start.placed && line.end.placed) {
            // its length as it is shown in its own file (from the frame it comes on with to the frame it is gone
            // on), against its length on Source 1
            const double own = (theirs[static_cast<size_t>(line.end.other_frame)] -
                                theirs[static_cast<size_t>(line.start.other_frame)]) /
                               kHalfMs;
            line.longer_by_halves =
                static_cast<int64_t>(std::llround(static_cast<double>(line.end.half - line.start.half) - own));
            if (std::abs(line.longer_by_halves) >= 2)
                line.flags.push_back(std::format("its length changes by {:+d} halves", line.longer_by_halves));
        }
        event.sync = SyncRecord{event.start_ms,
                                event.end_ms,
                                line.start.to_ms - event.start_ms,
                                line.end.to_ms - event.end_ms,
                                true,
                                line.start.placed ? std::optional(line.start.frame) : std::nullopt,
                                line.end.placed ? std::optional(line.end.frame) : std::nullopt};
        event.start_ms = line.start.to_ms;
        event.end_ms = line.end.to_ms;
        out.moved++;
        out.lines.push_back(std::move(line));
    }
    // nothing but times may differ
    if (before.size() != data.events.size()) out.other_changes++;
    for (size_t i = 0; i < before.size() && i < data.events.size(); i++) {
        const Event &a = before[i], &b = data.events[i];
        if (a.text != b.text || a.style != b.style || a.layer != b.layer || a.name != b.name ||
            a.margin_l != b.margin_l || a.margin_r != b.margin_r || a.margin_v != b.margin_v || a.effect != b.effect ||
            a.is_comment != b.is_comment)
            out.other_changes++;
        if (a.is_comment && (a.start_ms != b.start_ms || a.end_ms != b.end_ms)) out.other_changes++;
    }
    return out;
}

std::string picture_map_report(const PictureMapMove &moved, const Data &data, const PictureTimes &map, int64_t unit_ms,
                               const std::vector<std::pair<std::string, std::string>> &about) {
    const auto time = [](const MovedTime &t) {
        return nlohmann::json{{"from_ms", t.from_ms},
                              {"to_ms", t.to_ms},
                              {"placed", t.placed},
                              {"other_frame", t.other_frame},
                              {"half", t.half},
                              {"frame", t.frame},
                              {"half_of_frame", t.half_of_frame},
                              {"from_distance_halves", t.from_distance_halves}};
    };
    nlohmann::json rows = nlohmann::json::array();
    for (const MovedLine &line : moved.lines) {
        const Event &of = data.events[static_cast<size_t>(line.line)];
        rows.push_back({{"line", line.line},
                        {"style", of.style},
                        {"text", of.text},
                        {"start", time(line.start)},
                        {"end", time(line.end)},
                        {"longer_by_halves", line.longer_by_halves},
                        {"flags", line.flags}});
    }
    nlohmann::json out;
    for (const auto &[name, value] : about) out[name] = value;
    out["unit_ms"] = unit_ms;
    out["distance_ms"] = map.distance_ms;
    out["moved"] = moved.moved;
    out["not_placed"] = moved.not_placed;
    out["lines"] = rows;
    return out.dump(1);
}

} // namespace vsg::subtitles
