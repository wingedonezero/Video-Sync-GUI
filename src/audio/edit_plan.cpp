#include "audio/edit_plan.h"

#include <format>

namespace vsg::audio {

Result<EditPlan> EditPlan::make(std::vector<EditOp> ops, std::optional<Samples> max_output_samples) {
    // The checks and their messages are the Python app's, in its order.
    if (ops.empty()) return fail(Msg::AudioPlanInvalid, "edit plan has no operations");
    int64_t last_end = 0;
    bool open_ended = false;
    for (const EditOp &op : ops) {
        if (const Silence *silence = std::get_if<Silence>(&op)) {
            if (silence->samples.value <= 0)
                return fail(Msg::AudioPlanInvalid,
                            std::format("silence must be positive, got {}", silence->samples.value));
            continue;
        }
        const Take &take = std::get<Take>(op);
        if (open_ended) return fail(Msg::AudioPlanInvalid, "a take follows an open-ended take");
        if (take.start.value < last_end)
            return fail(Msg::AudioPlanInvalid,
                        std::format("takes must be ascending and non-overlapping (start {} < previous end {})",
                                    take.start.value, last_end));
        if (!take.end)
            open_ended = true;
        else if (take.end->value <= take.start.value)
            return fail(Msg::AudioPlanInvalid,
                        std::format("empty or inverted take {}..{}", take.start.value, take.end->value));
        else
            last_end = take.end->value;
    }
    if (max_output_samples && max_output_samples->value <= 0)
        return fail(Msg::AudioPlanInvalid, "end trim leaves no audio");

    EditPlan plan;
    plan.ops_ = std::move(ops);
    plan.max_output_samples_ = max_output_samples;
    return plan;
}

Samples EditPlan::silence_samples() const {
    Samples total{0};
    for (const EditOp &op : ops_)
        if (const Silence *silence = std::get_if<Silence>(&op)) total += silence->samples;
    return total;
}

std::string EditPlan::to_string() const {
    std::string out;
    for (const EditOp &op : ops_) {
        if (!out.empty()) out += ' ';
        if (const Silence *silence = std::get_if<Silence>(&op)) {
            out += std::format("S{}", silence->samples.value);
        } else {
            const Take &take = std::get<Take>(op);
            out += std::format("T{}-", take.start.value);
            if (take.end) out += std::to_string(take.end->value);
        }
    }
    if (max_output_samples_) out += std::format(" C{}", max_output_samples_->value);
    return out;
}

EditPlan EditPlan::without_cap() const {
    EditPlan plan = *this;
    plan.max_output_samples_.reset();
    return plan;
}

} // namespace vsg::audio
