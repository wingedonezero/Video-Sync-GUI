// `vsg-unit stepping <cases.json> <work folder>`: stepping correction from
// the analysis to the edits in samples (src/stepping) on the cases of
// tests/data/stepping_plan.json, which hold what the Python app gave for
// each (tests/reference/gen_stepping_plan.py). One JSON object a case is
// printed; tests/test_stepping_plan.py holds them against Python's.
//
// A "data" case's file is written by save_stepping_data into
// <work folder>/<case number>/, as a job writes it into its work folder,
// and read back from there.

#include <bit>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

#include <json.hpp>

#include "analysis/diagnosis.h"
#include "base/pytext.h"
#include "media/hash.h"
#include "stepping/data_io.h"
#include "stepping/edits.h"
#include "stepping/edl.h"
#include "stepping/timeline.h"

namespace {

using nlohmann::json;
using namespace vsg;

std::string to_bits(double value) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(value)));
    return text;
}

double from_bits(const json &hex) {
    return std::bit_cast<double>(std::stoull(hex.get<std::string>(), nullptr, 16));
}

std::string sha_of(const std::string &text) {
    media::Sha256 sum;
    sum.update({reinterpret_cast<const uint8_t *>(text.data()), text.size()});
    return sum.hex();
}

json anchor_json(const stepping::SteppingData &data) {
    const auto anchor = stepping::anchor_of(data);
    return anchor ? json::array({anchor->delay.value, to_bits(anchor->raw)}) : json(nullptr);
}

// every question of a case's "asks" put to find_transition_zones
json asked(const stepping::SteppingData &data, const json &asks) {
    json out = json::array();
    for (const json &ask : asks) {
        std::vector<double> chapters;
        if (!ask["chapters"].is_null())
            for (const json &c : ask["chapters"]) chapters.push_back(from_bits(c));
        std::vector<std::string> log;
        const auto zones = stepping::find_transition_zones(data, ask["valid"].get<std::vector<int64_t>>(),
                                                           ask["recover"].get<bool>(), chapters, log);
        json listed = json::array();
        for (const stepping::TransitionZone &z : zones)
            listed.push_back({to_bits(z.ref_start_s), to_bits(z.ref_end_s), to_bits(z.delay_before_ms),
                              to_bits(z.delay_after_ms), to_bits(z.correction_ms)});
        out.push_back({{"zones", listed}, {"log", log}});
    }
    return out;
}

json loaded_json(const stepping::SteppingData &data) {
    json windows = json::array(), clusters = json::array(), noise = json::array();
    for (const analysis::WindowResult &w : data.windows)
        windows.push_back(
            {w.delay.value, to_bits(w.raw_delay_ms), to_bits(w.match_pct), to_bits(w.start_s), w.accepted});
    for (const analysis::ClusterDiagnostic &c : data.clusters) {
        json raw = json::array();
        for (const double d : c.raw_delays) raw.push_back(to_bits(d));
        clusters.push_back({c.cluster_id, to_bits(c.mean_delay_ms), to_bits(c.std_delay_ms), c.chunk_count,
                            c.chunk_numbers, raw, to_bits(c.time_start), to_bits(c.time_end), to_bits(c.mean_match_pct),
                            to_bits(c.min_match_pct)});
    }
    for (const auto &[t, d] : data.noise_points) noise.push_back({to_bits(t), to_bits(d)});
    return {{"source_key", data.source_key},
            {"track_id", data.track_id},
            {"windows", windows},
            {"clusters", clusters},
            {"noise", noise}};
}

json data_case(const json &c, const std::string &folder) {
    std::vector<analysis::WindowResult> windows;
    for (const json &w : c["windows"])
        windows.push_back(
            {Ms(w[0].get<int64_t>()), from_bits(w[1]), from_bits(w[2]), from_bits(w[3]), w[4].get<bool>()});
    analysis::DiagnosisSettings settings;
    for (const auto &[key, value] : c["settings"].items()) {
        if (key == "stepping_correction_mode")
            settings.stepping_correction_mode = value;
        else if (key == "stepping_quality_mode")
            settings.stepping_quality_mode = value;
        else if (key == "detection_dbscan_epsilon_ms")
            settings.detection_dbscan_epsilon_ms = value;
        else
            throw std::runtime_error("a diagnosis setting the runner does not know: " + key);
    }
    const analysis::Diagnosis diagnosis =
        analysis::diagnose_audio_issue(windows, settings, from_bits(c["framerate"]), c["codec"].get<std::string>());
    if (diagnosis.kind != analysis::DiagnosisKind::Stepping)
        return {{"kind", analysis::diagnosis_name(diagnosis.kind)}};

    const std::string source_key = c["source_key"];
    const int64_t track_id = c["track_id"];
    const auto path = stepping::save_stepping_data(folder, source_key, track_id, windows, diagnosis);
    if (!path) return {{"error", path.error().text}};
    std::ifstream in(*path, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    const auto data = stepping::load_stepping_data(*path);
    if (!data) return {{"error", data.error().text}};

    // read back and written again, the file is the same file: nothing it holds is lost on the way
    analysis::Diagnosis again;
    again.cluster_details = data->clusters;
    again.noise_points = data->noise_points;
    const std::string rewritten = stepping::stepping_data_text(data->source_key, data->track_id, data->windows, again);

    json valid = json::array();
    for (const auto &[label, members] : diagnosis.valid_clusters) valid.push_back(label);
    const std::string name = path->substr(path->find_last_of('/') + 1);
    const std::string parent = path->substr(0, path->find_last_of('/'));
    json out{{"name", name},
             {"folder", parent.substr(parent.find_last_of('/') + 1)},
             {"bytes", text.size()},
             {"sha256", sha_of(text)},
             {"valid", valid},
             {"noise", data->noise_points.size()},
             {"anchor", anchor_json(*data)},
             {"same_again", rewritten == text},
             {"asks", asked(*data, c["asks"])}};
    if (windows.size() <= 40) out["text"] = text;
    return out;
}

json edits_case(const json &c) {
    std::vector<stepping::Segment> edl;
    for (const json &entry : c["edl"]) {
        const double t = from_bits(entry[0]), delay = from_bits(entry[1]);
        edl.push_back({t, t, Ms(py::round_half_even(delay)), delay});
    }
    std::vector<std::string> log;
    const auto edits = stepping::edl_to_edits(edl, c["rate"].get<int64_t>(), from_bits(c["offset"]), log);
    if (!edits) return {{"error", edits.error().text}, {"msg", number(edits.error().code)}, {"log", log}};
    json ops = json::array(), ignored = json::array();
    for (const audio::EditOp &op : edits->ops) {
        if (const auto *silence = std::get_if<audio::Silence>(&op))
            ops.push_back(json::array({"S", silence->samples.value}));
        else if (const auto &take = std::get<audio::Take>(op); take.end)
            ops.push_back(json::array({"T", take.start.value, take.end->value}));
        else
            ops.push_back(json::array({"T", take.start.value, nullptr}));
    }
    for (const stepping::IgnoredStep &s : edits->ignored_steps)
        ignored.push_back({to_bits(s.at_s), to_bits(s.step_ms)});
    return {{"ops", ops},
            {"start_delay_ms", to_bits(edits->start_delay_ms)},
            {"start_samples", edits->start_samples.value},
            {"ignored", ignored},
            {"log", log}};
}

json one(const json &c, const std::string &folder) {
    const std::string op = c["op"];
    if (op == "data") return data_case(c, folder);
    if (op == "load" || op == "zones" || op == "segments") {
        const auto data = stepping::parse_stepping_data(c["text"].get<std::string>());
        if (!data) return {{"error", number(data.error().code)}};
        if (op == "load") return loaded_json(*data);
        if (op == "zones") return {{"asks", asked(*data, c["asks"])}};
        const auto anchor = stepping::anchor_of(*data);
        std::vector<stepping::Cut> cuts;
        for (const json &cut : c["cuts"]) cuts.push_back({from_bits(cut[0]), from_bits(cut[1]), from_bits(cut[1])});
        std::vector<std::string> log;
        json edl = json::array();
        for (const stepping::Segment &s : stepping::build_segments(*anchor, cuts, log))
            edl.push_back({to_bits(s.start_s), to_bits(s.end_s), s.delay.value, to_bits(s.delay_raw)});
        return {{"anchor", anchor_json(*data)}, {"edl", edl}, {"log", log}};
    }
    if (op == "chapters") {
        std::vector<std::string> log;
        json times = json::array();
        for (const double t : stepping::chapter_times_of(c["text"].get<std::string>(), log))
            times.push_back(to_bits(t));
        return {{"times", times}, {"log", log}};
    }
    if (op == "edits") return edits_case(c);
    if (op == "render") {
        std::vector<audio::EditOp> ops;
        for (const json &given : c["ops"]) {
            if (given[0] == "S")
                ops.push_back(audio::Silence{Samples(given[1].get<int64_t>())});
            else
                ops.push_back(
                    audio::Take{Samples(given[1].get<int64_t>()),
                                given[2].is_null() ? std::nullopt : std::optional(Samples(given[2].get<int64_t>()))});
        }
        return stepping::render_edits(c["pcm"].get<std::vector<int32_t>>(), c["channels"].get<int64_t>(), ops);
    }
    if (op == "timeline") {
        const double t = from_bits(c["t"]), delay = from_bits(c["delay"]);
        return json::array({to_bits(stepping::ref_to_src2(t, delay)), to_bits(stepping::src2_to_ref(t, delay))});
    }
    throw std::runtime_error("an operation the runner does not know: " + op);
}

} // namespace

int run_stepping_cases(const char *path, const char *work) {
    std::ifstream in(path);
    const json request = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    size_t n = 0;
    for (const json &c : request["cases"])
        std::printf("%s\n", one(c, std::string(work) + "/" + std::to_string(n++)).dump().c_str());
    return 0;
}
