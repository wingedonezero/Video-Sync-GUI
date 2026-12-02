#include "subtitles/data.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "base/pytext.h"

namespace vsg::subtitles {

namespace {

std::vector<std::string> split_on(const std::string &text, char separator) {
    std::vector<std::string> parts;
    size_t from = 0;
    while (true) {
        const size_t at = text.find(separator, from);
        parts.push_back(text.substr(from, at == std::string::npos ? std::string::npos : at - from));
        if (at == std::string::npos) return parts;
        from = at + 1;
    }
}

} // namespace

Data::Data()
    : styles_format{"Name",       "Fontname", "Fontsize", "PrimaryColour", "SecondaryColour", "OutlineColour",
                    "BackColour", "Bold",     "Italic",   "Underline",     "StrikeOut",       "ScaleX",
                    "ScaleY",     "Spacing",  "Angle",    "BorderStyle",   "Outline",         "Shadow",
                    "Alignment",  "MarginL",  "MarginR",  "MarginV",       "Encoding"},
      events_format{"Layer", "Start", "End", "Style", "Name", "MarginL", "MarginR", "MarginV", "Effect", "Text"} {}

const Style *Data::style(const std::string &name) const {
    for (const Style &s : styles)
        if (s.name == name) return &s;
    return nullptr;
}

void Data::set_style(Style style) {
    for (Style &s : styles)
        if (s.name == style.name) {
            s = std::move(style);
            return;
        }
    styles.push_back(std::move(style));
}

void Data::set_info(const std::string &key, std::string value) {
    for (InfoEntry &entry : script_info)
        if (!entry.is_comments && entry.key == key) {
            entry.value = std::move(value);
            return;
        }
    InfoEntry entry;
    entry.key = key;
    entry.value = std::move(value);
    script_info.push_back(std::move(entry));
}

const std::string *Data::info(const std::string &key) const {
    for (const InfoEntry &entry : script_info)
        if (!entry.is_comments && entry.key == key) return &entry.value;
    return nullptr;
}

std::vector<std::pair<std::string, int64_t>> Data::style_counts() const {
    std::vector<std::pair<std::string, int64_t>> counts;
    for (const Event &event : events) {
        if (event.is_comment) continue;
        const auto found =
            std::find_if(counts.begin(), counts.end(), [&](const auto &c) { return c.first == event.style; });
        if (found == counts.end())
            counts.emplace_back(event.style, 1);
        else
            found->second++;
    }
    return counts;
}

std::pair<double, double> Data::timing_range() const {
    if (events.empty()) return {0.0, 0.0};
    // Python's min() and max(): the first value stays unless a later one is smaller (larger)
    double first = events[0].start_ms, last = events[0].end_ms;
    for (const Event &event : events) {
        if (event.start_ms < first) first = event.start_ms;
        if (event.end_ms > last) last = event.end_ms;
    }
    return {first, last};
}

std::vector<std::string> Data::validate() const {
    std::vector<std::string> warnings;
    for (size_t i = 0; i < events.size(); i++) {
        const Event &event = events[i];
        if (event.end_ms <= event.start_ms)
            warnings.push_back(std::format("Event {}: end ({}) <= start ({})", i, py::repr_float(event.end_ms),
                                           py::repr_float(event.start_ms)));
        if (event.start_ms < 0)
            warnings.push_back(std::format("Event {}: negative start time ({})", i, py::repr_float(event.start_ms)));
        if (!style(event.style) && event.style != "Default")
            warnings.push_back(std::format("Event {}: references unknown style '{}'", i, event.style));
    }
    return warnings;
}

void Data::sort_events_by_time() {
    std::stable_sort(events.begin(), events.end(), [](const Event &a, const Event &b) {
        if (a.start_ms != b.start_ms) return a.start_ms < b.start_ms;
        return a.layer < b.layer;
    });
}

int64_t Data::remove_events(std::vector<int64_t> indices) {
    const int64_t named = static_cast<int64_t>(indices.size());
    // from the end, so the places still to go keep their meaning
    std::sort(indices.begin(), indices.end(), std::greater<>());
    for (int64_t index : indices)
        if (index >= 0 && index < static_cast<int64_t>(events.size())) events.erase(events.begin() + index);
    return named;
}

int64_t Data::remove_events_by_style(const std::string &name) {
    const size_t before = events.size();
    std::erase_if(events, [&](const Event &event) { return event.style == name; });
    return static_cast<int64_t>(before - events.size());
}

void Data::shift_timing(double offset_ms) {
    // max(0.0, value): 0.0 unless the value is above it
    const auto moved = [&](double value) { return value + offset_ms > 0.0 ? value + offset_ms : 0.0; };
    for (Event &event : events) {
        event.start_ms = moved(event.start_ms);
        event.end_ms = moved(event.end_ms);
    }
}

int64_t Data::remove_overlapping_events() {
    std::vector<Event> kept;
    int64_t removed = 0;
    for (Event &event : events) {
        const bool seen = std::any_of(kept.begin(), kept.end(), [&](const Event &k) {
            return k.start_ms == event.start_ms && k.end_ms == event.end_ms && k.text == event.text;
        });
        if (seen)
            removed++;
        else
            kept.push_back(std::move(event));
    }
    events = std::move(kept);
    return removed;
}

double parse_ass_time(const std::string &text) {
    const std::vector<std::string> parts = split_on(py::strip(text), ':');
    if (parts.size() != 3) return 0.0;
    const std::vector<std::string> seconds_cs = split_on(parts[2], '.');
    const auto hours = py::to_int(parts[0]), minutes = py::to_int(parts[1]), seconds = py::to_int(seconds_cs[0]);
    const auto centiseconds = seconds_cs.size() > 1 ? py::to_int(seconds_cs[1]) : std::optional<int64_t>(0);
    if (!hours || !minutes || !seconds || !centiseconds) return 0.0;
    // (whole-number arithmetic, as Python's, then one rounding to a float)
    const __int128 total = static_cast<__int128>(*hours) * 3600000 + static_cast<__int128>(*minutes) * 60000 +
                           static_cast<__int128>(*seconds) * 1000 + static_cast<__int128>(*centiseconds) * 10;
    return static_cast<double>(total);
}

std::optional<std::string> format_number(double value) {
    if (!std::isfinite(value)) return std::nullopt;
    // int(value) == value: a whole number is written without a fraction, in full however large
    if (std::trunc(value) == value) return value == 0 ? std::string("0") : std::format("{:.0f}", value);
    return py::repr_float(value);
}

} // namespace vsg::subtitles
