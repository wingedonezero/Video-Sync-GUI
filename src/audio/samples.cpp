#include "audio/samples.h"

#include <algorithm>
#include <format>

#include "base/pytext.h"

namespace vsg::audio {

namespace {
constexpr int64_t kNsPerSecond = 1'000'000'000;
}

Ns ms_to_ns(double ms) { return Ns(py::round_half_even(ms * 1'000'000)); }

Samples ns_to_samples(Ns ns, int64_t rate) {
    // |ns| * rate in 128 bits: hours of audio at 192 kHz pass 64 bits.
    const __int128 magnitude = ns.value < 0 ? -static_cast<__int128>(ns.value) : static_cast<__int128>(ns.value);
    const __int128 scaled = magnitude * rate;
    __int128 whole = scaled / kNsPerSecond;
    if (2 * (scaled % kNsPerSecond) >= kNsPerSecond) whole++; // a half or more: away from zero
    const int64_t samples = static_cast<int64_t>(whole);
    return Samples(ns.value >= 0 ? samples : -samples);
}

double DelayBake::residual_ns() const {
    // Python: samples * NS_PER_S / rate - delay_ns. The division is of two
    // whole numbers and is rounded once; the delay is then subtracted as a
    // double.
    return py::int_true_divide(static_cast<__int128>(samples.value) * kNsPerSecond, rate) - static_cast<double>(delay.value);
}

DelayBake bake_delay(Ns delay, int64_t rate) { return {delay, rate, ns_to_samples(delay, rate)}; }

Result<Samples> end_cap_samples(Ns video_end, int64_t rate) {
    if (video_end.value <= 0)
        return fail(Msg::AudioValueInvalid, std::format("video end must be positive, got {} ns", video_end.value));
    return ns_to_samples(video_end, rate);
}

Result<EditPlan> plan_for_delay(const DelayBake &bake, std::optional<Samples> max_output_samples) {
    std::vector<EditOp> ops;
    if (bake.samples.value > 0) {
        ops.emplace_back(Silence{bake.samples});
        ops.emplace_back(Take{Samples(0), std::nullopt});
    } else {
        ops.emplace_back(Take{bake.trimmed_start(), std::nullopt});
    }
    return EditPlan::make(std::move(ops), max_output_samples);
}

Samples expected_output_samples(const EditPlan &plan, Samples source_samples) {
    int64_t total = 0;
    for (const EditOp &op : plan.ops()) {
        if (const Silence *silence = std::get_if<Silence>(&op)) {
            total += silence->samples.value;
        } else {
            const Take &take = std::get<Take>(op);
            // A take ends at the source's end at the latest; one that starts
            // past it gives nothing.
            const int64_t end = take.end ? std::min(take.end->value, source_samples.value) : source_samples.value;
            total += std::max<int64_t>(end - take.start.value, 0);
        }
    }
    if (plan.max_output_samples()) total = std::min(total, plan.max_output_samples()->value);
    return Samples(total);
}

Samples trimmed_end_samples(const EditPlan &plan, Samples source_samples) {
    return expected_output_samples(plan.without_cap(), source_samples) - expected_output_samples(plan, source_samples);
}

std::map<std::string, std::string> edit_tags(double delay_ms, const EditPlan &plan, const std::string &source_codec,
                                             Samples source_samples) {
    const Take *first = std::get_if<Take>(&plan.ops().front());
    return {
        {"VSG_DELAY_MS", std::format("{:.6f}", delay_ms)},
        {"VSG_SILENCE_SAMPLES_ADDED", std::to_string(plan.silence_samples().value)},
        {"VSG_SAMPLES_TRIMMED_START", std::to_string(first ? first->start.value : 0)},
        {"VSG_SAMPLES_TRIMMED_END", std::to_string(trimmed_end_samples(plan, source_samples).value)},
        {"VSG_SOURCE_CODEC", source_codec},
        {"VSG_EDIT_PLAN", plan.to_string()},
    };
}

Result<std::map<std::string, std::string>> delay_tags(double delay_ms, const DelayBake &bake, const EditPlan &plan,
                                                      const std::string &source_codec, Samples source_samples) {
    if (plan.silence_samples() != bake.silence_added())
        return fail(Msg::AudioPlanInvalid, "plan does not match the delay bake");
    return edit_tags(delay_ms, plan, source_codec, source_samples);
}

} // namespace vsg::audio
