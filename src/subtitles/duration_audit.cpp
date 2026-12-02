#include "subtitles/duration_audit.h"

#include <algorithm>
#include <cmath>

#include "base/pytext.h"

namespace vsg::subtitles {

namespace {

// e.text[:40] with "\n" and "\N" as spaces, "..." when there was more: by characters, as Python counts them.
std::string preview(const std::string &text) {
    const std::u32string all = py::code_points(text);
    std::u32string cut = all.substr(0, 40);
    std::u32string out;
    for (size_t i = 0; i < cut.size(); i++) {
        if (cut[i] == U'\n') {
            out += U' ';
        } else if (cut[i] == U'\\' && i + 1 < cut.size() && cut[i + 1] == U'N') {
            out += U' ';
            i++;
        } else {
            out += cut[i];
        }
    }
    return py::utf8(out) + (all.size() > 40 ? "..." : "");
}

} // namespace

ClampResult clamp_events_to_video_end(std::vector<Event> &events, double video_duration_ms) {
    ClampResult result;
    result.video_duration_ms = video_duration_ms;
    // (int(duration) // 10) * 10: cut towards zero, then down to a centisecond
    const int64_t whole = static_cast<int64_t>(video_duration_ms);
    result.clamp_target_ms = (whole >= 0 ? whole / 10 : -((-whole + 9) / 10)) * 10;
    std::vector<Event> keep;
    keep.reserve(events.size());
    for (size_t i = 0; i < events.size(); i++) {
        Event &event = events[i];
        const int64_t index = static_cast<int64_t>(i);
        if (event.is_comment) {
            keep.push_back(event);
            continue;
        }
        const bool starts_past = event.start_ms >= video_duration_ms;
        if (starts_past ||
            (event.end_ms > video_duration_ms && static_cast<double>(result.clamp_target_ms) <= event.start_ms)) {
            result.events_dropped++;
            result.actions.push_back(
                {index, "dropped", event.start_ms, event.end_ms, std::nullopt, preview(event.text)});
            continue;
        }
        if (event.end_ms > video_duration_ms) {
            result.actions.push_back({index, "clamped", event.start_ms, event.end_ms,
                                      static_cast<double>(result.clamp_target_ms), preview(event.text)});
            event.end_ms = static_cast<double>(result.clamp_target_ms);
            result.events_clamped++;
        }
        keep.push_back(event);
    }
    if (result.events_dropped) events = std::move(keep);
    return result;
}

DurationAudit audit_subtitle_duration(const std::vector<Event> &events, std::optional<double> video_duration_ms,
                                      const std::string &track_label, const ClampResult *clamp) {
    DurationAudit audit;
    audit.track_label = track_label;
    audit.video_duration_ms = video_duration_ms;
    audit.clamp_applied = clamp != nullptr;
    audit.events_clamped = clamp ? clamp->events_clamped : 0;
    audit.events_dropped = clamp ? clamp->events_dropped : 0;
    bool any = false;
    for (const Event &event : events) {
        if (event.is_comment) continue;
        audit.events_total++;
        // max() of the ends as Python takes it: a later value replaces the one held only when it is greater
        if (!any || event.end_ms > audit.max_end_ms) audit.max_end_ms = event.end_ms;
        any = true;
        if (video_duration_ms) {
            audit.events_overflow += event.end_ms - *video_duration_ms > kOverflowThresholdMs;
            audit.events_start_past_video += event.start_ms >= *video_duration_ms;
        }
    }
    if (video_duration_ms) audit.overflow_ms = audit.max_end_ms - *video_duration_ms;
    return audit;
}

} // namespace vsg::subtitles
