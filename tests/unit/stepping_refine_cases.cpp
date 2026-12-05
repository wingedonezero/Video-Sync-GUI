// `vsg-unit stepping-refine <cases.json>`: frame refinement of stepping
// correction (src/stepping/frame_refine.h) on the cases of
// tests/data/stepping_refine.json, which hold what the Python app gave for
// each (tests/reference/gen_stepping_refine.py). One JSON object a case is
// printed; tests/test_stepping_refine.py holds them against Python's.
//
// The videos are made here as the reference script makes them: a clip is a
// list of frames, each a picture's number and how many of its bits are
// turned over, and a picture's descriptor is made from its number by
// whole-number sums (descriptor() below; the script's function of that
// name): 1,024 values of +1/32 or -1/32, as the pHash backend's are.

#include <bit>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>

#include <json.hpp>

#include "stepping/frame_refine.h"

namespace {

using nlohmann::json;
using namespace vsg;

constexpr int64_t kDim = 1024;

std::string to_bits(double value) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(value)));
    return text;
}

double from_bits(const json &hex) {
    return std::bit_cast<double>(std::stoull(hex.get<std::string>(), nullptr, 16));
}

float from_bits32(const json &hex) {
    return std::bit_cast<float>(static_cast<uint32_t>(std::stoul(hex.get<std::string>(), nullptr, 16)));
}

struct Frame {
    int64_t content = 0;
    int64_t flips = 0;
};

// A picture's 1,024 values: bit i of picture c is a mix of c and i in 32-bit whole numbers.
void descriptor(const Frame &frame, std::vector<float> &into) {
    for (int64_t i = 0; i < kDim; ++i) {
        uint64_t h =
            ((static_cast<uint64_t>(frame.content) & 0xFFFFFFFFu) * 2654435761u + static_cast<uint64_t>(i) * 40503u) &
            0xFFFFFFFFu;
        h ^= h >> 15;
        h = (h * 2246822519u) & 0xFFFFFFFFu;
        h ^= h >> 13;
        bool on = (h & 1) != 0;
        if (i < frame.flips) on = !on;
        into.push_back(on ? 1.0f / 32.0f : -1.0f / 32.0f);
    }
}

std::vector<Frame> frames_of(const json &pieces) {
    std::vector<Frame> out;
    for (const json &piece : pieces) {
        const bool seq = piece[0] == "seq";
        const int64_t first = piece[1], count = piece[2], flips = piece[3];
        for (int64_t n = 0; n < count; ++n) out.push_back({first + (seq ? n : 0), flips});
    }
    return out;
}

analysis::FrameDescriptors described(const std::vector<Frame> &frames) {
    analysis::FrameDescriptors out;
    out.dim = kDim;
    for (const Frame &frame : frames) descriptor(frame, out.values);
    return out;
}

std::optional<stepping::VideoFacts> facts_of(const json &props) {
    if (props.is_null() || (props.is_object() && props.empty())) return std::nullopt;
    stepping::VideoFacts facts;
    const auto text = [&](const char *key) {
        return props.contains(key) && props[key].is_string() ? props[key].get<std::string>() : std::string();
    };
    facts.codec_name = text("codec_name");
    facts.content_type = text("content_type");
    facts.fps = props.contains("fps") && props["fps"].is_number() ? props["fps"].get<double>() : 0.0;
    return facts;
}

json whole_or_null(const std::optional<int64_t> &value) {
    return value ? json(*value) : json(nullptr);
}

json refinement_json(const std::optional<stepping::FrameRefinementResult> &result) {
    if (!result) return nullptr;
    const stepping::FrameRefinementResult &r = *result;
    return {{"mode", r.mode},
            {"reason", r.reason},
            {"offsets", {whole_or_null(r.before_anchor_offset_frames), whole_or_null(r.after_anchor_offset_frames)}},
            {"scores", {to_bits(r.before_anchor_score), to_bits(r.after_anchor_score)}},
            {"jumps",
             {whole_or_null(r.audio_expected_jump_frames), whole_or_null(r.measured_jump_frames), r.jump_confirmed}},
            {"frames", {whole_or_null(r.last_before_frame), whole_or_null(r.first_after_frame)}},
            {"audio_t", to_bits(r.audio_src2_time_s)},
            {"video_t", r.video_src2_time_s ? json(to_bits(*r.video_src2_time_s)) : json(nullptr)},
            {"drift", to_bits(r.frame_drift_ms)},
            {"fps", r.target_fps ? json(to_bits(*r.target_fps)) : json(nullptr)}};
}

json refine_case(const json &c) {
    const std::vector<Frame> src1 = frames_of(c["src1"]), src2 = frames_of(c["src2"]);
    stepping::FrameRefineInputs inputs;
    inputs.enabled = c["settings"].value("stepping_frame_refinement_enabled", true);
    inputs.has_src1_video = c["paths"][0].get<bool>();
    inputs.has_src2_video = c["paths"][1].get<bool>();
    inputs.src1 = facts_of(c["props"][0]);
    inputs.src2 = facts_of(c["props"][1]);
    json asked = json::array();
    const bool fails = c.value("describe_fails", false);
    inputs.open = [&]() -> Result<stepping::RefineClips> {
        if (c.value("open_fails", false)) return fail(Msg::FrameReadFailed, "the made video does not open");
        stepping::RefineClips clips;
        clips.src1_frames = static_cast<int64_t>(src1.size());
        clips.src2_frames = static_cast<int64_t>(src2.size());
        clips.describe = [&](bool of_src2, std::span<const int64_t> frames) -> Result<analysis::FrameDescriptors> {
            if (fails) return fail(Msg::GpuWorkerFailed, "the made worker gave up");
            if (!frames.empty()) asked.push_back({of_src2 ? "src2" : "src1", frames.front(), frames.back()});
            const std::vector<Frame> &clip = of_src2 ? src2 : src1;
            std::vector<Frame> picked;
            for (const int64_t n : frames) picked.push_back(clip.at(static_cast<size_t>(n)));
            return described(picked);
        };
        return clips;
    };
    std::vector<stepping::SplicePoint> points;
    for (const json &p : c["points"]) {
        stepping::SplicePoint sp;
        const double t = from_bits(p[0]), before = from_bits(p[1]), after = from_bits(p[2]);
        sp.src2_time_s = t;
        sp.ref_time_s = t + before / 1000.0;
        sp.delay_before_ms = before;
        sp.delay_after_ms = after;
        sp.correction_ms = after - before;
        if (!p[3].is_null()) {
            const double a = from_bits(p[3][0]), b = from_bits(p[3][1]);
            sp.silence_zone = stepping::SilenceZone{a, b, (a + b) / 2, -90.0, (b - a) * 1000.0, "rms"};
        }
        points.push_back(std::move(sp));
    }
    std::vector<std::string> log;
    json out = json::array();
    for (const stepping::SplicePoint &p : stepping::refine_splice_points(std::move(points), inputs, log))
        out.push_back({{"src2_time_s", to_bits(p.src2_time_s)},
                       {"ref_time_s", to_bits(p.ref_time_s)},
                       {"refinement", refinement_json(p.frame_refinement)}});
    return {{"points", out}, {"log", log}, {"asked", asked}};
}

json one(const json &c) {
    const std::string op = c["op"];
    if (op == "pair") {
        const auto [ok, reason] = stepping::progressive_pair(facts_of(c["src1"]), facts_of(c["src2"]));
        return json::array({ok, reason});
    }
    if (op == "slide") {
        const auto [pos, score] =
            stepping::confirm_offset_via_sliding(described(frames_of(c["src2"])), described(frames_of(c["src1"])));
        return json::array({pos, to_bits(score)});
    }
    if (op == "edges") {
        std::vector<float> sim;
        for (const json &value : c["sim"]) sim.push_back(from_bits32(value));
        const auto [last_before, first_after] =
            c["match"].is_null() ? stepping::find_seam_edges(sim, c["rows"], c["cols"], c["before"], c["after"])
                                 : stepping::find_seam_edges(sim, c["rows"], c["cols"], c["before"], c["after"],
                                                             from_bits(c["match"]), from_bits(c["reject"]));
        return json::array({last_before, first_after});
    }
    if (op == "refine") return refine_case(c);
    throw std::runtime_error("an operation the runner does not know: " + op);
}

} // namespace

int run_stepping_refine_cases(const char *path) {
    std::ifstream in(path);
    const json request = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    for (const json &c : request["cases"]) std::printf("%s\n", one(c).dump().c_str());
    return 0;
}
