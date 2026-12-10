#include "subtitles/picture_map_move.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>

#include <json.hpp>

namespace vsg::subtitles {

namespace {

constexpr double kHalfMs = 1001.0 / 60.0;
constexpr double kClearMs = 0.5; // how far after the half before a written time has to be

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
        // Not on the half before, as a player sees it: a deinterlacing player shows a frame's second half at the
        // middle of two stored frames' times, which the file holds in whole milliseconds, so up to 0.32 ms after
        // the time here. A time that close to the half before is on screen a half early (2026-12-10: a sign of
        // Samurai Harem's episode 2, one of every fifteen times). The first step clear of it by half a millisecond.
        if (v <= before + kClearMs) v = std::floor((before + kClearMs) / unit + 1e-6) * unit + unit;
        if (v > at + 0.01) v = down(at);
        moved.to_ms = std::max(v, 0.0);
        if (seen_on(moved.to_ms) != h || (h > 0 && moved.to_ms <= before + kClearMs)) out.read_back_wrong++;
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

std::string picture_map_report_text(const PictureMapMove &moved, const Data &data, const PictureTimes &map,
                                    int64_t unit_ms, const std::string &title,
                                    const std::vector<std::pair<std::string, std::string>> &about) {
    const auto clock = [](double ms) {
        const auto whole = static_cast<int64_t>(std::llround(std::max(ms, 0.0)));
        return std::format("{}:{:02d}:{:02d}.{:03d}", whole / 3600000, whole / 60000 % 60, whole / 1000 % 60,
                           whole % 1000);
    };
    const auto one_line = [](std::string text) {
        for (char &c : text)
            if (c == '\n' || c == '\r') c = ' ';
        return text.size() > 70 ? text.substr(0, 70) + "..." : text;
    };
    // a count of every value, as "-1: 12, 0: 300, +1: 40"
    const auto counted = [](const std::map<int64_t, int64_t> &values) {
        std::string out;
        for (const auto &[value, count] : values)
            out += std::format("{}{:+d}: {}", out.empty() ? "" : ", ", value, count);
        return out.empty() ? std::string("none") : out;
    };
    std::map<int64_t, int64_t> starts, ends, lengths;
    std::array<int64_t, 3> on_half{};
    int64_t flagged = 0;
    for (const MovedLine &line : moved.lines) {
        if (line.start.placed) {
            starts[line.start.from_distance_halves]++;
            on_half[static_cast<size_t>(std::clamp<int64_t>(line.start.half_of_frame, 0, 2))]++;
        }
        if (line.end.placed) ends[line.end.from_distance_halves]++;
        if (line.start.placed && line.end.placed) lengths[line.longer_by_halves]++;
        flagged += !line.flags.empty();
    }
    std::string out = "# Picture map, the move of a track — " + title + "\n";
    for (const auto &[name, value] : about) out += std::format("# {:<22}: {}\n", name, value);
    out += std::format("# {:<22}: {} ms (a time is written as a whole number of these, inside its half)\n", "unit",
                       unit_ms);
    out +=
        std::format("# {:<22}: {:+.2f} ms (the other video's time less Source 1's)\n", "one distance", map.distance_ms);
    out += "#\n# What was done (only times change; comments are not moved):\n";
    out += std::format("#   {:<34}: {}\n", "lines moved", moved.moved);
    out += std::format("#   {:<34}: {}\n", "times the map does not cover", moved.not_placed);
    out += std::format("#   {:<34}: {}\n", "times not on the half given", moved.read_back_wrong);
    out += std::format("#   {:<34}: {}\n", "changes that are no time", moved.other_changes);
    out += std::format("#   {:<34}: {}\n", "lines to look at", flagged);
    out += "#\n# Where the starts are (the half of a stored frame of Source 1 the line's picture begins on):\n";
    out += std::format("#   {:<34}: {}\n", "a frame's first half", on_half[0]);
    out += std::format("#   {:<34}: {}\n", "a frame's second half (mixed frame)", on_half[1]);
    out += std::format("#   {:<34}: {}\n", "a repeated half", on_half[2]);
    out += "#\n# Against the one distance alone, in halves (0: where the plain shift puts it; +: later):\n";
    out += std::format("#   {:<34}: {}\n", "starts", counted(starts));
    out += std::format("#   {:<34}: {}\n", "ends", counted(ends));
    out += "#\n# A line's length on Source 1 against its own length, in halves:\n";
    out += std::format("#   {}\n", counted(lengths));

    const auto row = [&](const MovedLine &line) {
        const Event &of = data.events[static_cast<size_t>(line.line)];
        const auto place = [](const MovedTime &t) {
            return t.placed ? std::format("f{:<6} h{} {:+d}", t.frame, t.half_of_frame + 1, t.from_distance_halves)
                            : std::string("not covered  ");
        };
        return std::format("{:>5}  {} -> {}  {:<14}  {} -> {}  {:<14}  {:>+3}  {}", line.line,
                           clock(line.start.from_ms), clock(line.start.to_ms), place(line.start),
                           clock(line.end.from_ms), clock(line.end.to_ms), place(line.end), line.longer_by_halves,
                           one_line(of.text));
    };
    const std::string head = " line  start: own      -> on Source 1   frame   half  vs shift  end: own        -> on "
                             "Source 1   frame   half  vs "
                             "shift  length  text\n";
    out += std::format("\n== LINES TO LOOK AT ({}) ==\n", flagged);
    if (flagged) out += head;
    for (const MovedLine &line : moved.lines) {
        if (line.flags.empty()) continue;
        out += row(line) + "\n";
        for (const std::string &flag : line.flags) out += "         ^ " + flag + "\n";
    }
    out += std::format("\n== EVERY LINE ({}) ==\n", moved.lines.size()) + head;
    for (const MovedLine &line : moved.lines) out += row(line) + "\n";
    return out;
}

} // namespace vsg::subtitles
