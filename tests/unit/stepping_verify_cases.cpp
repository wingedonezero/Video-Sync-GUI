// `vsg-unit stepping-verify <cases.json>`: the two checks of a stepping
// correction against Source 1 (src/stepping/verify.h) on the cases of
// tests/data/stepping_verify.json, which hold what the Python app gave for
// each (tests/reference/gen_stepping_verify.py). One JSON object a case is
// printed; tests/test_stepping_verify.py holds them against Python's.
//
// The audio is made here as the reference script makes it (signal() below;
// the script's function of that name, in gen_stepping_cuts.py): whole
// numbers small enough that a window's sums of products are exact.

#include <bit>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

#include <json.hpp>

#include "base/pytext.h"
#include "media/hash.h"
#include "stepping/verify.h"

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

std::vector<int32_t> signal(const json &pieces) {
    std::vector<int32_t> out;
    for (const json &piece : pieces) {
        const std::string kind = piece[0];
        const int64_t n = piece[1], level = piece[2], number = piece[3];
        if (kind == "noise") {
            int64_t x = number;
            for (int64_t i = 0; i < n; ++i) {
                x = (x * 1103515245 + 12345) & 0x7FFFFFFF;
                out.push_back(static_cast<int32_t>(((x >> 4) % (2 * level + 1)) - level));
            }
        } else if (kind == "saw") {
            for (int64_t i = 0; i < n; ++i)
                out.push_back(static_cast<int32_t>(((i % number) * 2 * level) / number - level));
        } else if (kind == "const") {
            out.insert(out.end(), static_cast<size_t>(n), static_cast<int32_t>(level));
        } else if (kind == "zero") {
            out.insert(out.end(), static_cast<size_t>(n), 0);
        } else {
            throw std::runtime_error("a kind of piece the runner does not know: " + kind);
        }
    }
    return out;
}

std::vector<double> window_of(const json &w) {
    const std::vector<int32_t> base = signal(w["base"]);
    const size_t from = w["from"], count = w["count"];
    std::vector<double> out;
    for (size_t i = from; i < from + count && i < base.size(); ++i) out.push_back(static_cast<double>(base[i]));
    return out;
}

// The source made of Source 1's audio (the script's stepped()): from each sample on, the delay of that part.
std::vector<int32_t> stepped(const std::vector<int32_t> &base, const json &parts, int64_t sr) {
    std::vector<int32_t> out(base.size(), 0);
    const int64_t size = static_cast<int64_t>(base.size());
    for (size_t k = 0; k < parts.size(); ++k) {
        const int64_t start = parts[k][0];
        const int64_t end = k + 1 < parts.size() ? parts[k + 1][0].get<int64_t>() : size;
        const int64_t shift = py::round_half_even(from_bits(parts[k][1]) / 1000.0 * static_cast<double>(sr));
        const int64_t lo = std::max(start, -shift), hi = std::min(end, size - shift);
        for (int64_t t = lo; t < hi; ++t) out[static_cast<size_t>(t)] = base[static_cast<size_t>(t + shift)];
    }
    return out;
}

std::vector<stepping::SplicePoint> points_of(const json &listed) {
    std::vector<stepping::SplicePoint> points;
    for (const json &p : listed) {
        stepping::SplicePoint sp;
        sp.src2_time_s = from_bits(p[0]);
        sp.delay_before_ms = from_bits(p[1]);
        sp.delay_after_ms = from_bits(p[2]);
        sp.correction_ms = sp.delay_after_ms - sp.delay_before_ms;
        sp.ref_time_s = sp.src2_time_s + sp.delay_before_ms / 1000.0;
        points.push_back(std::move(sp));
    }
    return points;
}

json issues_json(const std::vector<stepping::SpliceIssue> &issues) {
    json out = json::array();
    for (const stepping::SpliceIssue &issue : issues)
        out.push_back({{"transition_index", issue.transition_index},
                       {"src2_time_s", to_bits(issue.src2_time_s)},
                       {"before_failures", issue.before_failures},
                       {"after_failures", issue.after_failures},
                       {"details", issue.details}});
    return out;
}

json notes_json(const std::vector<stepping::QualityNote> &notes) {
    json out = json::array();
    for (const stepping::QualityNote &note : notes)
        out.push_back(
            {note.issue_type, note.severity, note.message, note.segment_index, to_bits(note.expected_silence_at)});
    return out;
}

json one(const json &c) {
    const std::string op = c["op"];
    if (op == "xcorr") {
        const auto found = stepping::xcorr_lag(window_of(c["w1"]), window_of(c["w2"]), c["sr"].get<int64_t>());
        return json::array({to_bits(found.lag_ms), to_bits(found.conf_pct)});
    }
    if (op == "verify" || op == "job") {
        const int64_t sr = c["sr"];
        const std::vector<int32_t> base = signal(c["base"]);
        const std::vector<int32_t> source = stepped(base, c["parts"], sr);
        const std::vector<stepping::SplicePoint> points = points_of(c["points"]);
        const std::vector<float> ref(base.begin(), base.end());
        std::vector<std::string> log;
        if (op == "job") {
            stepping::SourceOneAudio source1;
            source1.has_stream = c["has_stream"].get<bool>();
            source1.file_name = "source1.mkv";
            source1.decode = [&]() -> Result<std::vector<float>> {
                if (c["decode_fails"].get<bool>())
                    return fail(Msg::AnalysisDecodeFailed, "ffmpeg decode failed for source1.mkv");
                return ref;
            };
            const stepping::VerificationRun run =
                stepping::run_splice_verification(source1, source, c["src2_sr"].get<int64_t>(), points, log);
            return {{"log", log}, {"notes", notes_json(run.notes)}};
        }
        stepping::VerifySettings settings;
        for (const auto &[key, value] : c["more"].items()) {
            if (key == "lag_tolerance_ms")
                settings.lag_tolerance_ms = value;
            else if (key == "window_s")
                settings.window_s = value;
            else if (key == "conf_threshold")
                settings.conf_threshold = value;
            else if (key == "check_offsets_s")
                settings.check_offsets_s = value.get<std::vector<double>>();
            else
                throw std::runtime_error("a limit the runner does not know: " + key);
        }
        const auto issues = stepping::verify_splice_points(ref, source, sr, points, log, settings);
        std::vector<std::string> lines;
        const auto notes = stepping::report_splice_issues(issues, lines);
        return {{"issues", issues_json(issues)},
                {"log", log},
                {"report", {{"lines", lines}, {"notes", notes_json(notes)}}}};
    }
    if (op == "assemble") {
        std::vector<stepping::Segment> edl;
        for (const json &entry : c["edl"]) {
            const double t = from_bits(entry[0]), delay = from_bits(entry[1]);
            edl.push_back({t, t, Ms(py::round_half_even(delay)), delay});
        }
        const std::vector<int32_t> pcm = signal(c["pcm"]);
        const int64_t sr = c["sr"];
        std::vector<std::string> log;
        const std::string out_path = c["out"]["command"].is_null() ? std::string("qa_Source_2.flac")
                                                                   : c["out"]["command"].back().get<std::string>();
        const auto samples = stepping::assemble_check_samples(edl, pcm, sr, "qa_Source_2.flac", log);
        if (!samples)
            return {{"ok", false}, {"log", log}, {"command", nullptr}, {"samples", nullptr}, {"sha256", nullptr}};
        // (the encode is the engine's: its two endings, as the job writes them)
        const bool works = c["encode_works"].get<bool>();
        log.push_back(works ? "  [Assembly] ✓ qa_Source_2.flac" : "  [Assembly] ERROR: FLAC encode failed");
        media::Sha256 sum;
        sum.update({reinterpret_cast<const uint8_t *>(samples->data()), samples->size() * sizeof(int32_t)});
        return {{"ok", works},
                {"log", log},
                {"command", stepping::qa_encode_command("ffmpeg", "-", out_path, sr, 1, "mono")},
                {"samples", samples->size()},
                {"sha256", sum.hex()}};
    }
    if (op == "qa") {
        std::vector<analysis::WindowResult> results;
        for (size_t i = 0; i < c["delays"].size(); ++i) {
            const int64_t delay = c["delays"][i];
            const bool accepted = c["accepted"][i];
            results.push_back({Ms(delay), static_cast<double>(delay), accepted ? 95.0 : 3.0,
                               5.0 + 2.0 * static_cast<double>(i), accepted});
        }
        std::vector<std::string> log;
        const stepping::QaOutcome out =
            stepping::evaluate_qa(results, c["base"].get<int64_t>(), from_bits(c["need"]), c["skip"].get<bool>(), log);
        // (what the Python check hands back with each verdict)
        const bool has_median = out.passed || out.reason == "median_mismatch";
        const bool has_std = out.passed || out.reason == "unstable";
        const bool has_count = out.passed || out.reason == "insufficient_accepted";
        return {{"passed", out.passed},
                {"reason", out.reason},
                {"log", log},
                {"median", has_median ? json(to_bits(out.median_delay)) : json(nullptr)},
                {"std", has_std ? json(to_bits(out.std_dev)) : json(nullptr)},
                {"count", has_count ? json(out.accepted) : json(nullptr)}};
    }
    throw std::runtime_error("an operation the runner does not know: " + op);
}

} // namespace

int run_stepping_verify_cases(const char *path) {
    std::ifstream in(path);
    const json request = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    for (const json &c : request["cases"]) std::printf("%s\n", one(c).dump().c_str());
    return 0;
}
