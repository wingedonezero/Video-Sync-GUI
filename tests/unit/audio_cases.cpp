// `vsg-unit audio <cases.json>`: runs the audio module's sample arithmetic and
// edit plan (src/audio/samples.h, edit_plan.h) on the cases of
// tests/data/audio_samples.json and prints what each gave, one JSON value per
// line. tests/test_audio_samples.py compares that with what the Python app
// gave.
//
// A float travels as the 16 hex digits of its 8 bytes. A refusal is printed
// as {"error": text, "msg": number}.

#include <bit>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "audio/edit_plan.h"
#include "audio/samples.h"

namespace {

using nlohmann::json;
using namespace vsg;
using namespace vsg::audio;

double from_bits(const std::string &hex) { return std::bit_cast<double>(std::stoull(hex, nullptr, 16)); }

std::string to_bits(double value) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(value)));
    return text;
}

json refusal(const Error &error) { return {{"error", error.text}, {"msg", static_cast<int>(error.code)}}; }

Result<EditPlan> plan_of(const json &c) {
    std::vector<EditOp> ops;
    for (const json &op : c["ops"]) {
        if (op[0] == "S") {
            ops.emplace_back(Silence{Samples(op[1].get<int64_t>())});
        } else {
            Take take{Samples(op[1].get<int64_t>()), std::nullopt};
            if (!op[2].is_null()) take.end = Samples(op[2].get<int64_t>());
            ops.emplace_back(take);
        }
    }
    std::optional<Samples> cap;
    if (!c["cap"].is_null()) cap = Samples(c["cap"].get<int64_t>());
    return EditPlan::make(std::move(ops), cap);
}

json run(const json &c) {
    const std::string op = c["op"];
    if (op == "ms_to_ns") return ms_to_ns(from_bits(c["ms"])).value;
    if (op == "format") {
        SourceFormat fmt;
        fmt.bits = c["bits"];
        fmt.sample_fmt = c["sample_fmt"];
        return {{"is_float", fmt.is_float()},
                {"requantized", fmt.requantized()},
                {"out_bits", fmt.out_bits()},
                {"flac_sample_fmt", fmt.flac_sample_fmt()}};
    }

    if (op == "ns_to_samples" || op == "bake" || op == "end_cap" || op == "plan_for_delay") {
        const Ns ns(c["ns"].get<int64_t>());
        const int64_t rate = c["rate"];
        if (op == "ns_to_samples") return ns_to_samples(ns, rate).value;
        if (op == "end_cap") {
            const auto cap = end_cap_samples(ns, rate);
            return cap ? json(cap->value) : refusal(cap.error());
        }
        const DelayBake bake = bake_delay(ns, rate);
        if (op == "bake")
            return {{"samples", bake.samples.value},
                    {"silence_added", bake.silence_added().value},
                    {"trimmed_start", bake.trimmed_start().value},
                    {"residual_ns", to_bits(bake.residual_ns())}};
        std::optional<Samples> cap;
        if (!c["cap"].is_null()) cap = Samples(c["cap"].get<int64_t>());
        const auto plan = plan_for_delay(bake, cap);
        return plan ? json{{"text", plan->to_string()}} : refusal(plan.error());
    }

    const auto plan = plan_of(c);
    if (!plan) return refusal(plan.error());
    if (op == "plan") return {{"text", plan->to_string()}, {"silence", plan->silence_samples().value}};
    const Samples source(c["source"].get<int64_t>());
    if (op == "output")
        return {{"expected", expected_output_samples(*plan, source).value},
                {"trimmed_end", trimmed_end_samples(*plan, source).value}};
    if (op == "edit_tags") return edit_tags(from_bits(c["ms"]), *plan, c["codec"], source);
    if (op == "delay_tags") {
        const DelayBake bake = bake_delay(Ns(c["ns"].get<int64_t>()), c["rate"]);
        const auto tags = delay_tags(from_bits(c["ms"]), bake, *plan, c["codec"], source);
        return tags ? json(*tags) : refusal(tags.error());
    }
    return "unknown op " + op;
}

} // namespace

int run_audio_cases(const char *path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
    // ASCII only, so a line of output is a line whatever the text in it.
    for (const json &c : data["cases"]) std::printf("%s\n", run(c).dump(-1, ' ', true).c_str());
    return 0;
}
