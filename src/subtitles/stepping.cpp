#include "subtitles/stepping.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>

namespace vsg::subtitles {

namespace {

std::string now_text() {
    const auto local = std::chrono::current_zone()->to_local(
        std::chrono::floor<std::chrono::microseconds>(std::chrono::system_clock::now()));
    return std::format("{:%Y-%m-%dT%H:%M:%S}", local);
}

// How far the delay has moved from the first entry's by this time.
double offset_at(double time_s, const std::vector<StepSegment> &edl) {
    if (time_s < edl[0].start_s) return 0.0;
    double offset = 0.0, base = edl[0].delay_raw;
    for (size_t i = 1; i < edl.size(); i++) {
        if (!(edl[i].start_s <= time_s)) break;
        offset += edl[i].delay_raw - base;
        base = edl[i].delay_raw;
    }
    return offset;
}

double offset_for(double start_s, double end_s, const std::vector<StepSegment> &edl, const std::string &mode) {
    if (mode == "midpoint") return offset_at((start_s + end_s) / 2.0, edl);
    if (mode != "majority") return offset_at(start_s, edl);
    if (end_s - start_s <= 0) return offset_at(start_s, edl);
    // the entries' starts inside the line, and the line's end, in order, each once
    std::vector<double> boundaries;
    for (const StepSegment &segment : edl)
        if (start_s <= segment.start_s && segment.start_s <= end_s) boundaries.push_back(segment.start_s);
    boundaries.push_back(end_s);
    std::sort(boundaries.begin(), boundaries.end());
    boundaries.erase(std::unique(boundaries.begin(), boundaries.end()), boundaries.end());
    if (boundaries.size() == 1 && boundaries[0] == end_s) return offset_at(start_s, edl);
    // how long the line lasts under each shift: the first shift met with the longest stretch wins
    std::vector<std::pair<double, double>> regions;
    double current = start_s;
    for (const double boundary : boundaries) {
        if (boundary <= start_s) continue;
        const double shift = offset_at(current, edl);
        const double length = std::min(boundary, end_s) - current;
        const auto found =
            std::find_if(regions.begin(), regions.end(), [&](const auto &r) { return r.first == shift; });
        if (found == regions.end())
            regions.emplace_back(shift, 0 + length);
        else
            found->second += length;
        current = boundary;
        if (current >= end_s) break;
    }
    if (regions.empty()) return offset_at(start_s, edl);
    auto best = regions.begin();
    for (auto it = regions.begin(); it != regions.end(); ++it)
        if (it->second > best->second) best = it;
    return best->first;
}

} // namespace

OperationResult apply_stepping(Data &data, std::vector<StepSegment> segments, const std::string &boundary_mode,
                               std::vector<std::string> &log) {
    OperationResult result;
    result.success = true;
    result.operation = "stepping";
    if (segments.empty()) {
        log.push_back("[Stepping] No EDL provided, skipping");
        result.summary = "No EDL provided";
        return result;
    }
    std::stable_sort(segments.begin(), segments.end(),
                     [](const StepSegment &a, const StepSegment &b) { return a.start_s < b.start_s; });
    int64_t adjusted = 0, spanning = 0;
    double largest = 0.0;
    for (Event &event : data.events) {
        const double start_s = event.start_ms / 1000.0, end_s = event.end_ms / 1000.0;
        const double offset = offset_for(start_s, end_s, segments, boundary_mode);
        // a line that an entry (after the first) starts inside of
        for (size_t i = 1; i < segments.size(); i++)
            if (start_s < segments[i].start_s && segments[i].start_s < end_s) {
                spanning++;
                break;
            }
        if (offset != 0.0) {
            event.start_ms += offset;
            event.end_ms += offset;
            adjusted++;
            // max(largest, abs(offset)): the one held stays unless the new one is greater
            if (std::fabs(offset) > largest) largest = std::fabs(offset);
        }
    }
    const int64_t entries = static_cast<int64_t>(segments.size());
    result.events_affected = adjusted;
    result.summary = std::format("Adjusted {}/{} events, max {:+.1f}ms", adjusted, data.events.size(), largest);
    data.operations.push_back({"stepping",
                               now_text(),
                               {{"edl_segments", entries}, {"boundary_mode", boundary_mode}},
                               adjusted,
                               0,
                               result.summary});
    log.push_back(
        std::format("[Stepping] Adjusted {}/{} events using '{}' mode", adjusted, data.events.size(), boundary_mode));
    log.push_back(std::format("[Stepping] Max adjustment: {:+.1f}ms", largest));
    if (spanning > 0) log.push_back(std::format("[Stepping] {} event(s) span stepping boundaries", spanning));
    result.details = {{"max_adjustment_ms", largest}, {"spanning_boundaries", spanning}, {"edl_segments", entries}};
    return result;
}

} // namespace vsg::subtitles
