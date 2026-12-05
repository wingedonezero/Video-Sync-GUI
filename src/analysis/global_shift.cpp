#include "analysis/global_shift.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace vsg::analysis {

namespace {

Note info(std::string text) {
    return {LogLevel::Info, Msg::None, std::move(text)};
}

// A delay as the Python app would print it: a whole number, except Source 1's
// container delays when the file has no video track, which are floats there
// ("-20.0").
struct Considered {
    int64_t value;
    bool as_float;
    std::string text() const { return as_float ? std::format("{}.0", value) : std::to_string(value); }
};

} // namespace

GlobalShift calculate_global_shift(const std::map<std::string, Ms> &source_delays,
                                   const std::map<std::string, double> &raw_source_delays,
                                   const std::vector<LayoutItem> &layout, const ContainerDelayInfo *container,
                                   bool global_shift_required) {
    GlobalShift out;
    std::vector<Considered> delays;
    std::vector<double> raw_delays;
    if (global_shift_required) {
        out.log.push_back(info("[Global Shift] Identifying delays from sources contributing audio tracks..."));
        for (const LayoutItem &item : layout) {
            if (item.type != "audio") continue;
            const auto found = source_delays.find(item.source);
            if (found == source_delays.end()) continue;
            const int64_t delay = found->second.value;
            // a delay already in the list is not taken again, whichever source it is from
            if (std::any_of(delays.begin(), delays.end(), [&](const Considered &c) { return c.value == delay; }))
                continue;
            delays.push_back({delay, false});
            if (const auto raw = raw_source_delays.find(item.source); raw != raw_source_delays.end())
                raw_delays.push_back(raw->second);
            out.log.push_back(info(std::format("  - Considering delay from {}: {}ms", item.source, delay)));
        }
        if (container && std::any_of(container->audio_delays.begin(), container->audio_delays.end(),
                                     [](const auto &d) { return d.second.value != 0; })) {
            // Only the rounded list gets these (the Python app adds them to no raw list).
            for (const auto &[id, delay] : container->audio_delays)
                delays.push_back({delay.value, !container->has_video});
            out.log.push_back(info("  - Considering Source 1 audio container delays (video delays ignored)."));
        }
    }
    // The most negative; the first one wins among equals, as Python's min() gives it.
    Considered most_negative{0, false};
    if (!delays.empty())
        most_negative = *std::min_element(delays.begin(), delays.end(),
                                          [](const Considered &a, const Considered &b) { return a.value < b.value; });
    const double most_negative_raw = raw_delays.empty() ? 0.0 : *std::min_element(raw_delays.begin(), raw_delays.end());
    out.most_negative = Ms(most_negative.value);
    out.most_negative_raw_ms = most_negative_raw;
    if (most_negative.value < 0) {
        const Considered shift{-most_negative.value, most_negative.as_float};
        out.shift = Ms(shift.value);
        out.raw_shift_ms = std::fabs(most_negative_raw);
        out.applied = true;
        out.log.push_back(info(std::format("[Delay] Most negative relevant delay: {}ms (rounded), {:.3f}ms (raw)",
                                           most_negative.text(), most_negative_raw)));
        out.log.push_back(info(std::format("[Delay] Applying lossless global shift: +{}ms (rounded), +{:.3f}ms (raw)",
                                           shift.text(), out.raw_shift_ms)));
    } else {
        out.log.push_back(info("[Delay] All relevant delays are non-negative. No global shift needed."));
    }
    return out;
}

ShiftedDelays apply_global_shift_to_delays(const std::map<std::string, Ms> &source_delays,
                                           const std::map<std::string, double> &raw_source_delays,
                                           const GlobalShift &shift) {
    ShiftedDelays out;
    if (!shift.applied) {
        out.delays = source_delays;
        out.raw_delays = raw_source_delays;
        return out;
    }
    out.log.push_back(info("[Delay] Adjusted delays after global shift:"));
    for (const auto &[source, delay] : source_delays) { // a map: in the order of the names
        const double raw = raw_source_delays.at(source);
        out.delays[source] = delay + shift.shift;
        out.raw_delays[source] = raw + shift.raw_shift_ms;
        out.log.push_back(info(std::format(
            "  - {}: {:+.1f}ms → {:+.1f}ms (raw: {:+.3f}ms → {:+.3f}ms)", source, static_cast<double>(delay.value),
            static_cast<double>(out.delays[source].value), raw, out.raw_delays[source])));
    }
    return out;
}

} // namespace vsg::analysis
