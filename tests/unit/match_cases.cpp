// `vsg-unit frame-match <cases.json>`: runs src/analysis/frame_match.h on the
// cases of tests/data/frame_match.json and prints what each gave as one JSON
// object. tests/test_frame_match.py compares that with what the Python app
// gave.
//
// A case describes two made-up videos by rule, and both sides build the same
// frame descriptors from the same formula (see tests/reference/gen_frame_match.py,
// which this file follows function for function: splitmix, unit, row,
// slot_of, time_of, content_of). Reports are written under "report" in the
// folder the program is run in.

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include <json.hpp>

#include "analysis/frame_match.h"
#include "base/pytext.h"

namespace {

using nlohmann::json;
using namespace vsg::analysis;

std::string bits(double x) {
    if (std::isnan(x)) return "nan";
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(x)));
    return text;
}

double unbits(const std::string &hex) {
    return std::bit_cast<double>(static_cast<uint64_t>(std::stoull(hex, nullptr, 16)));
}

json opt_bits(const std::optional<double> &x) {
    return x ? json(bits(*x)) : json(nullptr);
}

// ---- the made-up descriptors ----

uint64_t splitmix(uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    uint64_t z = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

// a number in [-1, 1) with 24 bits: exact as a 32-bit float
float unit_value(uint64_t seed, uint64_t a, uint64_t b) {
    const uint64_t v = splitmix(splitmix(splitmix(seed) ^ a) ^ b) >> 40;
    return static_cast<float>((static_cast<double>(v) - 8388608.0) / 8388608.0);
}

std::vector<float> row(uint64_t seed, int64_t a, int64_t dim) {
    std::vector<float> out(static_cast<size_t>(dim));
    for (int64_t b = 0; b < dim; b++)
        out[static_cast<size_t>(b)] = unit_value(seed, static_cast<uint64_t>(a), static_cast<uint64_t>(b));
    return out;
}

// ---- a made-up video ----

int64_t slot_of(const json &clip, int64_t n) {
    int64_t holes = 0;
    for (const json &h : clip.value("holes", json::array()))
        if (h.get<int64_t>() <= n) holes++;
    return n + holes * clip.value("hole_size", int64_t{1});
}

std::optional<double> time_of(const json &clip, int64_t n) {
    for (const json &range : clip.value("no_time", json::array()))
        if (range[0].get<int64_t>() <= n && n < range[1].get<int64_t>()) return std::nullopt;
    const int64_t num = clip["fps"][0];
    const int64_t den = clip["fps"][1];
    double t = clip.value("start", 0.0) + static_cast<double>(slot_of(clip, n) * den) / static_cast<double>(num);
    if (clip.value("whole_ms", false)) t = static_cast<double>(vsg::py::round_half_even(t * 1000)) / 1000.0;
    return t;
}

int64_t content_of(const json &clip, int64_t n) {
    for (const json &range : clip.value("freeze", json::array()))
        if (range[0].get<int64_t>() <= n && n < range[1].get<int64_t>()) return -1000 - range[0].get<int64_t>();
    int64_t c = slot_of(clip, n) - clip.value("shift", int64_t{0});
    for (const json &b : clip.value("breaks", json::array()))
        if (n >= b[0].get<int64_t>()) c -= b[1].get<int64_t>();
    return c;
}

MatchClip clip_of(const json &spec) {
    MatchClip clip;
    clip.frames = spec["frames"];
    clip.fps = vsg::Rational(spec["fps"][0].get<int64_t>(), spec["fps"][1].get<int64_t>());
    clip.width = spec.value("width", 1920);
    clip.height = spec.value("height", 1080);
    clip.time_s = [spec](int64_t n) { return time_of(spec, n); };
    // as open_clip: frame 0's time, 0 when it cannot be read
    clip.start_pts_s = clip.frames > 0 ? time_of(spec, 0).value_or(0.0) : 0.0;
    return clip;
}

json probe_json(const TimelineProbe &p) {
    return json::array({p.ok ? json(*p.ok) : json(nullptr), p.num_frames, p.missing_slots,
                        p.first_divergence_index ? json(*p.first_divergence_index) : json(nullptr),
                        opt_bits(p.first_divergence_time_s)});
}

// The Python app's "details" of a run.
json details_json(const FrameMatchResult &m) {
    json d = {{"reason", m.reason},
              {"backend", m.backend},
              {"audio_correlation_ms", bits(m.audio_correlation_ms)},
              {"video_offset_ms", bits(m.video_offset_ms)},
              {"final_offset_ms", bits(m.final_offset_ms)}};
    if (!m.matched()) {
        if (m.reason == "fallback-video-open-failed" || m.reason == "fallback-backend-weights-missing" ||
            m.reason == "fallback-backend-load-failed" || m.reason == "fallback-unknown-backend")
            d["error"] = m.error;
        if (m.reason == "fallback-cross-fps") {
            d["source_fps"] = bits(*m.source_fps);
            d["target_fps"] = bits(*m.target_fps);
        }
        return d;
    }
    json positions = json::array();
    for (const MatchPosition &r : m.positions)
        positions.push_back({{"position_pct", bits(r.position_pct)},
                             {"src_start", r.src_start},
                             {"offset_frames", r.offset_frames},
                             {"offset_ms", bits(r.offset_ms)},
                             {"index_offset_frames", r.index_offset_frames},
                             {"divergence_frames", r.divergence_frames},
                             {"pts_based", r.pts_based},
                             {"score", bits(r.score)},
                             {"matches", r.matches},
                             {"total", r.total},
                             {"gradient", bits(r.gradient)},
                             {"time_s", bits(r.time_s)}});
    d.update({{"backend_display_name", m.backend_display_name},
              {"frame_offset", m.frame_offset},
              {"confidence", m.confidence},
              {"consensus_count", m.consensus_count},
              {"num_positions", m.num_positions},
              {"mean_score", bits(m.mean_score)},
              {"min_score", bits(m.min_score)},
              {"mean_gradient", bits(m.mean_gradient)},
              {"source_fps", bits(*m.source_fps)},
              {"target_fps", bits(*m.target_fps)},
              {"total_time_s", bits(m.total_time_s)},
              {"per_position_results", positions},
              {"pts_correction_applied", m.pts_correction_applied},
              {"src_start_pts_s", bits(m.src_start_pts_s)},
              {"tgt_start_pts_s", bits(m.tgt_start_pts_s)},
              {"pts_delta_s", bits(m.pts_delta_s)},
              {"pts_delta_frames", m.pts_delta_frames},
              {"timeline_src_ok", m.timeline_src.ok ? json(*m.timeline_src.ok) : json(nullptr)},
              {"timeline_src_missing_slots", m.timeline_src.missing_slots},
              {"timeline_src_first_gap_s", opt_bits(m.timeline_src.first_divergence_time_s)},
              {"timeline_tgt_ok", m.timeline_tgt.ok ? json(*m.timeline_tgt.ok) : json(nullptr)},
              {"timeline_tgt_missing_slots", m.timeline_tgt.missing_slots},
              {"timeline_tgt_first_gap_s", opt_bits(m.timeline_tgt.first_divergence_time_s)},
              {"timeline_correction_applied", m.timeline_correction_applied},
              {"timeline_correction_frames", m.timeline_correction_frames},
              {"timeline_divergence_inconsistent", m.timeline_divergence_inconsistent},
              {"index_consensus_frames", m.index_consensus_frames},
              {"positions_pts_based", m.positions_pts_based}});
    return d;
}

json log_json(const std::vector<Note> &notes) {
    json lines = json::array();
    for (const Note &note : notes) lines.push_back(note.text);
    return lines;
}

json run_match(const json &c) {
    MatchInputs inputs;
    inputs.source_video = c["source_video"];
    inputs.target_video = c["target_video"];
    inputs.total_delay_ms = c.value("total_delay_ms", 0.0);
    inputs.global_shift_ms = c.value("global_shift_ms", 0.0);
    const json settings = c.value("settings", json::object());
    inputs.settings.video_verified_window_seconds = settings.value("window", int64_t{2});
    inputs.settings.video_verified_slide_range_seconds = settings.value("slide", int64_t{1});
    inputs.settings.video_verified_num_positions = settings.value("positions", int64_t{9});
    inputs.settings.video_verified_batch_size = settings.value("batch", int64_t{32});
    inputs.debug_folder = c.value("report", false) ? "report" : "";
    inputs.source_key = c.value("source_key", std::string());

    const json source = c["source"];
    const json target = c["target"];
    const int64_t dim = c["descriptors"]["dim"];
    const uint64_t seed = c["descriptors"]["seed"];
    const float noise[2] = {static_cast<float>(c["descriptors"]["noise"][0].get<double>()),
                            static_cast<float>(c["descriptors"]["noise"][1].get<double>())};

    MatchBackend backend;
    backend.name = c.value("backend", std::string("sscd_mixup"));
    backend.display_name = backend.name == "sscd_mixup" ? "SSCD disc_mixup"
                           : backend.name == "phash"    ? "pHash (GPU)"
                                                        : backend.name;
    backend.load = [&c]() -> vsg::Result<void> {
        if (!c.contains("load_error")) return {};
        const bool missing = c["load_error"]["kind"] == "missing";
        return vsg::fail(missing ? vsg::Msg::FrameMatchModelMissing : vsg::Msg::GpuWorkerFailed,
                         c["load_error"]["text"].get<std::string>());
    };
    int64_t scored = 0; // the Python backend is asked once per place: for both windows
    std::map<std::pair<int, int64_t>, std::vector<float>> cache;
    backend.describe = [&](bool is_target, std::span<const int64_t> frames) -> vsg::Result<FrameDescriptors> {
        if (!is_target) {
            const int64_t call = scored++;
            for (const json &failing : c.value("fail_scored", json::array()))
                if (failing["call"].get<int64_t>() == call)
                    return vsg::fail(vsg::Msg::GpuWorkerFailed, failing["text"].get<std::string>());
        }
        const json &spec = is_target ? target : source;
        const int which = is_target ? 1 : 0;
        FrameDescriptors out;
        out.dim = dim;
        for (const int64_t n : frames) {
            auto found = cache.find({which, n});
            if (found == cache.end()) {
                std::vector<float> values = row(seed, content_of(spec, n) + (int64_t{1} << 40), dim);
                const std::vector<float> extra = row(seed ^ static_cast<uint64_t>(0x5555 + which), n, dim);
                for (size_t i = 0; i < values.size(); i++) values[i] = values[i] + extra[i] * noise[which];
                found = cache.emplace(std::pair{which, n}, std::move(values)).first;
            }
            out.values.insert(out.values.end(), found->second.begin(), found->second.end());
        }
        return out;
    };
    const auto open = [&]() -> vsg::Result<MatchClips> {
        if (c.contains("open_error")) return vsg::fail(vsg::Msg::FrameIndexFailed, c["open_error"].get<std::string>());
        return MatchClips{clip_of(source), clip_of(target)};
    };
    int64_t readings = 0;
    const FrameMatchResult match =
        match_frames(inputs, backend, open, [&readings] { return static_cast<double>(++readings) * 0.25; });

    json reports = json::object();
    if (!match.report_path.empty()) {
        std::ifstream in(match.report_path, std::ios::binary);
        reports[vsg::py::path_name(match.report_path)] =
            std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    return {{"final_offset_ms", bits(match.final_offset_ms)},
            {"details", details_json(match)},
            {"log", log_json(match.log)},
            {"reports", reports}};
}

json run_probe(const json &c) {
    const json clip = c["clip"];
    return probe_json(probe_timeline(clip["frames"], unbits(c["fps"]), unbits(c["start"]),
                                     [&clip](int64_t n) { return time_of(clip, n); }));
}

json run_slide(const json &c) {
    const int64_t dim = c["dim"];
    const uint64_t seed = c["seed"];
    const auto make = [&](int64_t rows, int which) {
        std::vector<float> out(static_cast<size_t>(rows * dim), 0.0F);
        for (int64_t r = 0; r < rows; r++) {
            const int64_t zero_rows = c.value("zero_rows", int64_t{0});
            if (zero_rows && (r + which) % zero_rows == 0) continue;
            std::vector<float> values = row(seed, which == 0 ? r + c.value("shift", int64_t{0}) : r, dim);
            if (c.contains("noise")) {
                const std::vector<float> extra = row(seed + 1 + static_cast<uint64_t>(which), r, dim);
                const float scale = static_cast<float>(c["noise"].get<double>());
                for (size_t i = 0; i < values.size(); i++) values[i] = values[i] + extra[i] * scale;
            }
            if (c.value("scale_rows", false)) {
                const float scale = static_cast<float>(std::ldexp(1.0, static_cast<int>(r % 7) - 3));
                for (float &v : values) v = v * scale;
            }
            std::copy(values.begin(), values.end(), out.begin() + r * dim);
        }
        return out;
    };
    const auto written_out = [](const json &rows) {
        std::vector<float> out;
        for (const json &r : rows)
            for (const json &v : r) out.push_back(static_cast<float>(v.get<double>()));
        return out;
    };
    const std::vector<float> source = c.contains("source") ? written_out(c["source"]) : make(c["source_rows"], 0);
    const std::vector<float> target = c.contains("source") ? written_out(c["target"]) : make(c["target_rows"], 1);
    const SlideScores slide = cosine_slide(source, target, dim);
    json scores = json::array();
    for (const double s : slide.scores) scores.push_back(bits(s));
    return {{"scores", scores}, {"match_counts", slide.match_counts}};
}

json run_gradient(const json &c) {
    std::vector<double> scores;
    for (const json &s : c["scores"]) scores.push_back(unbits(s));
    return bits(score_gradient(scores, c["best"]));
}

json run_cross(const json &c) {
    FrameMatchResult primary;
    primary.final_offset_ms = unbits(c["primary"]["offset"]);
    primary.reason = c["primary"]["reason"];
    if (c["primary"]["source_fps"] != "absent") primary.source_fps = unbits(c["primary"]["source_fps"]);
    FrameMatchResult cross;
    cross.final_offset_ms = unbits(c["cross"]["offset"]);
    cross.reason = c["cross"]["reason"];
    std::vector<Note> log;
    json check = nullptr;
    int runs = 1;
    if (wants_cross_check(primary, c["primary_name"], c["cross_name"], log)) {
        runs = 2;
        const CrossCheck found = cross_check(primary, cross, c["primary_name"], c["cross_name"], c["tolerance"], log);
        check = {{"backend", found.backend},
                 {"offset_ms", bits(found.offset_ms)},
                 {"agreed", found.agreed},
                 {"failed", found.failed},
                 {"failed_reason", found.failed_reason},
                 {"diff_frames", bits(found.diff_frames)},
                 {"tolerance_frames", found.tolerance_frames}};
    }
    return {{"runs", runs}, {"offset", bits(primary.final_offset_ms)}, {"log", log_json(log)}, {"check", check}};
}

} // namespace

int run_match_cases(const char *path) {
    std::ifstream in(path);
    const json data = json::parse(in);
    json out = json::object();
    for (const auto &[group, run] : {std::pair<const char *, json (*)(const json &)>{"match", run_match},
                                     {"probe", run_probe},
                                     {"slide", run_slide},
                                     {"gradient", run_gradient},
                                     {"cross", run_cross}}) {
        json answers = json::array();
        for (const json &c : data[group]) answers.push_back(run(c));
        out[group] = answers;
    }
    json skips = json::array();
    for (const json &c : data["skip"]) skips.push_back(frame_match_skip(c["codec"], c["content"]));
    out["skip"] = skips;
    std::printf("%s\n", out.dump().c_str());
    return 0;
}
