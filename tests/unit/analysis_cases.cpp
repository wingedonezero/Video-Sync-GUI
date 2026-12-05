// `vsg-unit analysis <cases.json>`: runs the analysis module on reference
// cases and prints what each gave, one JSON value per line.
//
// tests/data/delay_selection.json (tests/test_delay_selection.py): the delay
// chosen from a run's window results, with the raw value as the hex of its 8
// bytes, and every log line.
//
// tests/data/analysis_tracks.json (tests/test_analysis_tracks.py): the track
// chosen for correlation, container delays, the delay chain, the global
// shift; a case names one of the file's mkvmerge -J answers.
//
// tests/data/filters.json (tests/test_filters.py): the band-pass filter's
// coefficients as bits, and filtered samples as the SHA-256 of their bytes.
//
// tests/data/decode.json (tests/test_decode.py): ffmpeg's arguments for a
// decode, what its bytes become, and the log of a tool run with binary output.
//
// tests/data/dense.json (tests/test_dense.py): numpy's sums, a window's level
// and whether it is silent, and the correlation run over a file with the
// worker's values scripted (the log, the chosen method, the results).
//
// tests/data/run_analysis.json (tests/test_run_analysis.py): what is made of
// a run's results: the groups of delays, the summary of a pass, the diagnosis
// of drift and stepping, the stability check; and Python's exact statistics.
//
// tests/data/videodiff.json (tests/test_videodiff.py): frame fingerprints,
// matching, the offset from matched frames, and numpy's random whole numbers.

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <json.hpp>

#include "analysis/dbscan.h"
#include "analysis/decode.h"
#include "analysis/delay_selection.h"
#include "analysis/dense.h"
#include "analysis/diagnosis.h"
#include "analysis/filtering.h"
#include "analysis/global_shift.h"
#include "analysis/separation.h"
#include "analysis/sync_stability.h"
#include "analysis/tracks.h"
#include "analysis/videodiff.h"
#include "base/npmath.h"
#include "base/nprandom.h"
#include "base/pystats.h"
#include "base/pytext.h"
#include "media/hash.h"
#include "media/mkv_info.h"
#include "media/stream_tool.h"

namespace {

using nlohmann::json;
using namespace vsg;
using namespace vsg::analysis;

std::string to_bits(double value) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(value)));
    return text;
}

json texts(const std::vector<Note> &notes) {
    json out = json::array();
    for (const Note &note : notes) out.push_back(note.text);
    return out;
}

json levels(const std::vector<Note> &notes) {
    json out = json::array();
    for (const Note &note : notes)
        out.push_back(json::array({static_cast<int>(note.level), static_cast<int>(note.code)}));
    return out;
}

double from_bits(const std::string &hex) {
    return std::bit_cast<double>(std::stoull(hex, nullptr, 16));
}

std::string text_or_empty(const json &value) {
    return value.is_null() ? std::string() : value.get<std::string>();
}

std::optional<int64_t> whole_or_none(const json &value) {
    return value.is_null() ? std::nullopt : std::optional(value.get<int64_t>());
}

// The cases of tests/data/analysis_tracks.json.
json tracks_case(const json &c, const json &files) {
    const std::string op = c["op"];
    if (op == "lang") {
        const auto lang = normalize_lang(text_or_empty(c["lang"]));
        return lang ? json(*lang) : json(nullptr);
    }
    if (op == "chain") {
        const DelayChain chain = calculate_delay_chain(Ms(c["rounded"].get<int64_t>()), from_bits(c["raw"]),
                                                       Ms(c["container"].get<int64_t>()), c["key"].get<std::string>());
        return json::array({chain.final_delay.value, to_bits(chain.final_raw_ms), texts(chain.log)});
    }
    media::MkvInfo info;
    const bool has_file = !c["file"].is_null();
    if (has_file) {
        auto parsed = media::parse_mkv_info(files[c["file"].get<size_t>()].get<std::string>());
        if (!parsed) return json{{"error", parsed.error().text}};
        info = std::move(*parsed);
    }
    std::vector<media::MkvTrack> audio;
    for (const media::MkvTrack &track : info.tracks)
        if (track.type == "audio") audio.push_back(track);
    if (op == "stream") {
        const auto stream = audio_stream_for(info, text_or_empty(c["lang"]));
        return stream ? json::array({stream->first, stream->second}) : json(nullptr);
    }
    if (op == "select") {
        const TrackChoice choice = select_audio_track(audio, text_or_empty(c["language"]), whole_or_none(c["index"]),
                                                      c["label"].get<std::string>());
        json track = nullptr;
        if (choice.track)
            track = json::array({choice.track->track_id, choice.track->track_index, choice.track->selected_by,
                                 choice.track->language, choice.track->codec, choice.track->channels,
                                 choice.track->formatted_name});
        json details = json::array();
        for (size_t i = 0; i < audio.size(); i++) details.push_back(format_track_details(audio[i], i));
        return json::array({std::move(track), texts(choice.log), std::move(details)});
    }
    const ContainerDelays container =
        container_delay_info(info, op == "container" ? c["label"].get<std::string>() : "Source 1");
    if (op == "container") {
        json delays = json::array();
        for (const auto &[id, delay] : container.info.audio_delays) delays.push_back(json::array({id, delay.value}));
        return json::array(
            {json::array({container.info.video_delay.value, std::move(delays), 0}), texts(container.log)});
    }
    if (op == "actual") {
        const TrackDelay found =
            find_actual_correlation_track_delay(container.info, has_file ? &info : nullptr, whole_or_none(c["track"]),
                                                text_or_empty(c["lang"]), Ms(c["default"].get<int64_t>()));
        return json::array({found.delay.value, texts(found.log)});
    }
    // "shift"
    std::map<std::string, Ms> delays;
    std::map<std::string, double> raws;
    for (const auto &[source, delay] : c["delays"].items()) delays[source] = Ms(delay.get<int64_t>());
    for (const auto &[source, raw] : c["raws"].items()) raws[source] = from_bits(raw);
    std::vector<LayoutItem> layout;
    for (const json &item : c["layout"]) layout.push_back({item["source"], item["type"]});
    const GlobalShift shift =
        calculate_global_shift(delays, raws, layout, has_file ? &container.info : nullptr, c["required"].get<bool>());
    const ShiftedDelays shifted = apply_global_shift_to_delays(delays, raws, shift);
    json new_delays = json::object(), new_raws = json::object();
    for (const auto &[source, delay] : shifted.delays) new_delays[source] = delay.value;
    for (const auto &[source, raw] : shifted.raw_delays) new_raws[source] = to_bits(raw);
    return json::array({json::array({shift.shift.value, to_bits(shift.raw_shift_ms), shift.most_negative.value,
                                     to_bits(shift.most_negative_raw_ms), shift.applied}),
                        texts(shift.log), std::move(new_delays), std::move(new_raws), texts(shifted.log)});
}

// Samples in [-1, 1) that 32-bit floats hold exactly, as samples() in tests/reference/gen_filters.py makes them.
std::vector<float> samples_of(uint32_t seed, size_t count) {
    uint32_t x = seed & 0x7FFFFFFF;
    std::vector<float> out;
    for (size_t i = 0; i < count; i++) {
        x = (x * 1103515245u + 12345u) & 0x7FFFFFFF;
        out.push_back(static_cast<float>(static_cast<int>((x >> 8) & 0xFFFF) - 32768) / 32768.0f);
    }
    return out;
}

std::string sha_of(const std::vector<float> &values) {
    media::Sha256 sum;
    sum.update({reinterpret_cast<const uint8_t *>(values.data()), values.size() * sizeof(float)});
    return sum.hex();
}

std::vector<uint8_t> bytes_of(const std::string &hex) {
    std::vector<uint8_t> data;
    for (size_t i = 0; i + 1 < hex.size(); i += 2)
        data.push_back(static_cast<uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
    return data;
}

// The first eight samples as the bytes a file holds (lowest first), in hex.
std::string first_bytes(const std::vector<float> &out) {
    std::string first;
    for (size_t i = 0; i < std::min<size_t>(out.size(), 8); i++) {
        char text[9];
        const uint32_t raw = std::bit_cast<uint32_t>(out[i]);
        std::snprintf(text, sizeof text, "%02x%02x%02x%02x", raw & 255, (raw >> 8) & 255, (raw >> 16) & 255, raw >> 24);
        first += text;
    }
    return first;
}

// The cases of tests/data/decode.json.
json decode_case(const json &c) {
    const std::string op = c["op"];
    if (op == "command")
        return decode_command("ffmpeg", c["file"].get<std::string>(), c["stream"], c["rate"], c["soxr"].get<bool>());
    if (op == "binary_log") {
        const std::vector<uint8_t> text = bytes_of(c["text"]);
        json lines = json::array();
        for (const auto &line :
             media::binary_run_log({reinterpret_cast<const char *>(text.data()), text.size()}, c["rc"]))
            lines.push_back(line.text);
        return lines;
    }
    // "sink": the bytes fed in pieces of odd sizes; no bytes at all is the decode's failure
    const std::vector<uint8_t> data = c["data"].is_null() ? std::vector<uint8_t>() : bytes_of(c["data"]);
    if (data.empty()) return json{{"error", "ffmpeg decode failed for Episode 01.mkv"}};
    DecodeSink sink;
    static const size_t sizes[] = {1, 3, 7, 2, 64, 5, 1000, 4};
    size_t at = 0;
    for (size_t i = 0; at < data.size(); i++) {
        const size_t n = std::min(sizes[i % 8], data.size() - at);
        sink.feed(std::span(data).subspan(at, n));
        at += n;
    }
    const DecodedAudio decoded = sink.finish("Episode 01.mkv");
    return json::array({decoded.samples.size(), sha_of(decoded.samples), texts(decoded.log)});
}

// The cases of tests/data/filters.json.
json filter_case(const json &c) {
    const std::string op = c["op"];
    if (op == "command" || op == "sink" || op == "binary_log") return decode_case(c);
    if (op == "fir_explicit") {
        std::vector<double> h;
        for (const json &v : c["h"]) h.push_back(from_bits(v));
        const std::vector<uint8_t> raw = bytes_of(c["x"]);
        std::vector<float> x(raw.size() / 4);
        std::memcpy(x.data(), raw.data(), x.size() * 4);
        const std::vector<float> out = fir_filter(h, x);
        return json::array({sha_of(out), first_bytes(out)});
    }
    if (op == "firwin" || op == "fir") {
        const auto taps = firwin_lowpass(c["taps"].get<int64_t>(), from_bits(c["cutoff"]));
        if (!taps) return json{{"error", taps.error().text}};
        if (op == "firwin") {
            json out = json::array();
            for (double v : *taps) out.push_back(to_bits(v));
            return out;
        }
        const std::vector<float> out = fir_filter(*taps, samples_of(c["seed"], c["count"]));
        return json::array({sha_of(out), first_bytes(out)});
    }
    if (op == "apply_filtering") {
        FilterSettings settings;
        settings.filtering_method = c["method"];
        settings.filter_bandpass_lowcut_hz = from_bits(c["lowcut"]);
        settings.filter_bandpass_highcut_hz = from_bits(c["highcut"]);
        settings.filter_bandpass_order = c["order"];
        settings.audio_bandlimit_hz = c["cutoff_hz"];
        settings.filter_lowpass_taps = c["taps"];
        const uint32_t seed = c["seed"];
        std::vector<float> ref = samples_of(seed, c["counts"][0]), tgt = samples_of(seed + 1000, c["counts"][1]);
        const std::vector<Note> log = apply_filtering(ref, tgt, 48000, settings);
        return json::array({json::array({sha_of(ref), sha_of(tgt)}), texts(log)});
    }
    if (op == "apply_lowpass") {
        std::vector<float> waveform = samples_of(c["seed"], c["count"]);
        const std::vector<Note> log =
            apply_lowpass(waveform, c["sr"], c["cutoff_hz"].get<int64_t>(), c["taps"].get<int64_t>());
        return json::array({sha_of(waveform), texts(log)});
    }
    if (op == "apply") {
        std::vector<float> waveform = samples_of(c["seed"], c["count"]);
        const std::vector<Note> log = apply_bandpass(waveform, c["sr"], from_bits(c["lowcut"]), from_bits(c["highcut"]),
                                                     c["order"].get<int64_t>());
        return json::array({sha_of(waveform), texts(log)});
    }
    const auto filter = butter_bandpass(c["order"].get<int64_t>(), from_bits(c["low"]), from_bits(c["high"]));
    if (!filter) return json{{"error", filter.error().text}};
    if (op == "butter") {
        json b = json::array(), a = json::array();
        for (double v : filter->b) b.push_back(to_bits(v));
        for (double v : filter->a) a.push_back(to_bits(v));
        return json{{"b", std::move(b)}, {"a", std::move(a)}};
    }
    const std::vector<float> out = lfilter(*filter, samples_of(c["seed"], c["count"]));
    return json::array({sha_of(out), first_bytes(out)});
}

json run(const json &c, const json &runs) {
    std::vector<WindowResult> results;
    double start = 5.0;
    for (const json &w : runs[c["run"].get<size_t>()]) {
        const bool accepted = w[2];
        results.push_back({Ms(w[0].get<int64_t>()), w[1].get<double>(), accepted ? 80.0 : 3.0, start, accepted});
        start += 1.0;
    }
    DelaySettings settings;
    settings.min_accepted_pct = c["settings"]["min_accepted_pct"];
    settings.first_stable_early_pct = c["settings"]["first_stable_early_pct"];
    settings.early_cluster_early_pct = c["settings"]["early_cluster_early_pct"];
    settings.early_cluster_min_presence_pct = c["settings"]["early_cluster_min_presence_pct"];
    if (c["op"] == "first_stable") {
        const auto found = find_first_stable_segment_delay(
            results, settings, c["override"].is_null() ? std::nullopt : std::optional(c["override"].get<double>()));
        return json::array({found.raw ? json(to_bits(*found.raw)) : json(nullptr),
                            found.rounded ? json(*found.rounded) : json(nullptr), texts(found.log)});
    }
    const Selected selected =
        calculate_delay(results, settings, c["mode"].get<std::string>(), c["role"].get<std::string>());
    json delay = nullptr;
    if (selected.delay)
        delay = json::array({selected.delay->rounded.value, to_bits(selected.delay->raw_ms),
                             selected.delay->selection_method, selected.delay->accepted_windows,
                             selected.delay->total_windows});
    return json::array({std::move(delay), texts(selected.log), levels(selected.log)});
}

std::string to_bits32(float value) {
    char text[9];
    std::snprintf(text, sizeof text, "%08x", std::bit_cast<uint32_t>(value));
    return text;
}

float from_bits32(const std::string &hex) {
    return std::bit_cast<float>(static_cast<uint32_t>(std::stoul(hex, nullptr, 16)));
}

// A signal described by the reference (gen_dense.py): sample i is
// level * (h - 512) / 512, h a hash of i, with stretches at another level.
std::vector<float> described_signal(const json &spec) {
    const size_t n = spec["n"];
    const int64_t seed = spec["seed"];
    std::vector<float> out(n);
    auto fill = [&](size_t first, size_t end, double level) {
        for (size_t i = first; i < end && i < n; i++) {
            const int64_t h = ((static_cast<int64_t>(i) * 2654435761 + seed) >> 7) % 1024 - 512;
            out[i] = static_cast<float>(level * static_cast<double>(h) / 512.0);
        }
    };
    fill(0, n, from_bits(spec["level"]));
    for (const json &range : spec["ranges"]) fill(range[0], range[1], from_bits(range[2]));
    return out;
}

std::vector<float> window_of(const json &spec) {
    if (spec.contains("const")) return std::vector<float>(spec["n"].get<size_t>(), from_bits32(spec["const"]));
    if (spec.contains("bytes")) {
        const std::vector<uint8_t> raw = bytes_of(spec["bytes"]);
        std::vector<float> out(raw.size() / 4);
        std::memcpy(out.data(), raw.data(), out.size() * 4);
        return out;
    }
    return described_signal(spec);
}

// The cases of tests/data/dense.json.
json dense_case(const json &c) {
    const std::string op = c["op"];
    if (op == "np") {
        std::vector<double> values;
        std::vector<float> narrow;
        for (const json &v : c["in"])
            values.push_back(from_bits(v)), narrow.push_back(static_cast<float>(values.back()));
        // (which of the many "not a number" values it is does not matter)
        auto number = [](double v) { return std::isnan(v) ? std::string("nan") : to_bits(v); };
        return json{{"mean", number(np::mean(values))},
                    {"median", number(np::median(values))},
                    {"std", number(np::std(values))},
                    {"sum32", to_bits32(np::sum(std::span<const float>(narrow)))}};
    }
    if (op == "level") {
        const std::vector<float> window = window_of(c["samples"]);
        return json{{"rms", to_bits32(rms(window))}, {"silent", is_silent(window, from_bits(c["threshold"]))}};
    }
    // "job": plan, the scripted values in the worker's place, finish
    CorrelationSettings settings;
    settings.dense_window_s = from_bits(c["window_s"]);
    settings.dense_hop_s = from_bits(c["hop_s"]);
    settings.dense_silence_threshold_db = from_bits(c["threshold"]);
    settings.correlation_method = c["method"];
    settings.correlation_method_source_separated = c["method_separated"];
    settings.audio_peak_fit = c["peak_fit"];
    for (int m = 0; m < kMethodCount; m++) settings.multi_corr[m] = c["multi_flags"][static_cast<size_t>(m)];
    const std::vector<float> ref = described_signal(c["ref"]), tgt = described_signal(c["tgt"]);
    const auto plan = plan_job(ref, tgt, c["rate"].get<int64_t>(), settings, c["source_separated"], c["multi"],
                               from_bits(c["start_pct"]), from_bits(c["end_pct"]));
    if (!plan) return json{{"error", true}};
    if (!c.contains("values")) return json{{"error", false}}; // the reference has no run to compare with
    std::vector<MethodValues> values;
    for (const json &given : c["values"]) {
        MethodValues v;
        for (const json &d : given[0]) v.delay_ms.push_back(from_bits(d));
        for (const json &m : given[1]) v.confidence.push_back(from_bits(m));
        values.push_back(std::move(v));
    }
    json out;
    if (values.size() != plan->methods.size()) return json{{"error", "another number of methods"}};
    for (const MethodValues &v : values)
        if (v.delay_ms.size() != plan->active.starts.size()) return json{{"error", "another number of active windows"}};
    const JobResult result = finish_job(*plan, values, from_bits(c["min_match"]), from_bits(c["elapsed"]));
    std::vector<Note> log = plan->log;
    if (!c["progress_done"].is_null())
        log.push_back(dense_progress_line(c["progress_done"].get<int64_t>(), plan->windows.total_positions,
                                          from_bits(c["elapsed"])));
    log.insert(log.end(), result.log.begin(), result.log.end());
    out["log"] = texts(log);
    out["selected"] = method_name(result.selected);
    out["methods"] = json::array();
    out["results"] = json::array();
    bool has_scc = false;
    for (size_t m = 0; m < plan->methods.size(); m++) {
        has_scc = has_scc || plan->methods[m] == Method::Scc;
        out["methods"].push_back(method_name(plan->methods[m]));
        json rows = json::array();
        for (const WindowResult &r : result.by_method[m])
            rows.push_back(json::array(
                {r.delay.value, to_bits(r.raw_delay_ms), to_bits(r.match_pct), to_bits(r.start_s), r.accepted}));
        out["results"].push_back(std::move(rows));
    }
    // (the Python side only sees the peak fit when a window reached SCC)
    if (has_scc && !plan->active.starts.empty()) out["scc_peak_fit"] = plan->scc_peak_fit;
    return out;
}

// A run's results as the reference describes them (gen_run_analysis.py).
std::vector<WindowResult> described_results(const json &run) {
    const double t0 = from_bits(run["t0"]), hop = from_bits(run["hop"]), jitter = from_bits(run["jitter"]),
                 step = from_bits(run["step"]);
    const double base = from_bits(run["match"][0]), spread = from_bits(run["match"][1]),
                 min_match = from_bits(run["min_match"]);
    const int64_t seed = run["seed"];
    std::map<int64_t, double> given;
    for (const json &o : run["outliers"]) given[o[0].get<int64_t>()] = from_bits(o[1]);
    std::vector<bool> rejected(run["n"].get<size_t>(), false);
    for (const json &r : run["rejected"]) rejected[r.get<size_t>()] = true;
    std::vector<WindowResult> out;
    size_t segment = 0;
    for (int64_t i = 0; i < run["n"].get<int64_t>(); i++) {
        while (segment + 1 < run["segments"].size() && run["segments"][segment + 1][0].get<int64_t>() <= i) segment++;
        const int64_t h = ((i * 2654435761 + seed * 40503 + 12345) >> 5) % 4096;
        const double level = from_bits(run["segments"][segment][1]);
        WindowResult r;
        r.raw_delay_ms = given.contains(i)
                             ? given[i]
                             : level + static_cast<double>(i) * step + static_cast<double>(h - 2048) / 2048.0 * jitter;
        const int64_t g = ((i * 40503 + seed * 2654435761 + 977) >> 3) % 1000;
        double own_base = base, own_spread = spread;
        for (const json &range : run["match_ranges"])
            if (range[0].get<int64_t>() <= i && i < range[1].get<int64_t>())
                own_base = from_bits(range[2]), own_spread = from_bits(range[3]);
        r.match_pct = rejected[static_cast<size_t>(i)] ? 0.0 : own_base + static_cast<double>(g) / 1000.0 * own_spread;
        r.delay = Ms{py::round_half_even(r.raw_delay_ms)};
        r.start_s = t0 + static_cast<double>(i) * hop;
        r.accepted = r.match_pct >= min_match;
        out.push_back(r);
    }
    return out;
}

// Whole numbers in rising order as "0-79,81,90-95".
std::string as_ranges(const std::vector<int64_t> &numbers) {
    std::string out;
    for (size_t i = 0; i < numbers.size();) {
        size_t j = i;
        while (j + 1 < numbers.size() && numbers[j + 1] == numbers[j] + 1) j++;
        out += (out.empty() ? "" : ",") + std::to_string(numbers[i]) + (j > i ? "-" + std::to_string(numbers[j]) : "");
        i = j + 1;
    }
    return out;
}

DiagnosisSettings diagnosis_settings(const json &changes) {
    DiagnosisSettings s;
    for (const auto &[key, value] : changes.items()) {
        if (key == "detection_dbscan_epsilon_ms")
            s.detection_dbscan_epsilon_ms = value;
        else if (key == "detection_dbscan_min_samples_pct")
            s.detection_dbscan_min_samples_pct = value;
        else if (key == "dense_window_s")
            s.dense_window_s = value;
        else if (key == "drift_detection_r2_threshold")
            s.drift_detection_r2_threshold = value;
        else if (key == "drift_detection_r2_threshold_lossless")
            s.drift_detection_r2_threshold_lossless = value;
        else if (key == "drift_detection_slope_threshold_lossy")
            s.drift_detection_slope_threshold_lossy = value;
        else if (key == "drift_detection_slope_threshold_lossless")
            s.drift_detection_slope_threshold_lossless = value;
        else if (key == "stepping_correction_mode")
            s.stepping_correction_mode = value;
        else if (key == "stepping_quality_mode")
            s.stepping_quality_mode = value;
        else if (key == "stepping_min_cluster_percentage")
            s.stepping_min_cluster_percentage = value;
        else if (key == "stepping_min_cluster_duration_s")
            s.stepping_min_cluster_duration_s = value;
        else if (key == "stepping_min_match_quality_pct")
            s.stepping_min_match_quality_pct = value;
        else if (key == "stepping_min_total_clusters")
            s.stepping_min_total_clusters = value;
        else if (key == "stepping_filtered_fallback")
            s.stepping_filtered_fallback = value;
        else if (key == "stepping_diagnostics_verbose")
            s.stepping_diagnostics_verbose = value;
        else
            throw std::runtime_error("a diagnosis setting the runner does not know: " + key);
    }
    return s;
}

json diagnosis_json(const Diagnosis &d) {
    json out{{"kind", diagnosis_name(d.kind)}, {"log", texts(d.log)}};
    if (d.kind == DiagnosisKind::PalDrift || d.kind == DiagnosisKind::LinearDrift) out["rate"] = to_bits(d.rate);
    if (d.kind != DiagnosisKind::Stepping) return out;
    out["cluster_count"] = d.cluster_count;
    out["correction_mode"] = d.correction_mode;
    out["fallback_mode"] = d.fallback_mode ? json(*d.fallback_mode) : json(nullptr);
    json details = json::array(), validation = json::array(), noise = json::array();
    for (const ClusterDiagnostic &c : d.cluster_details) {
        media::Sha256 sum;
        sum.update({reinterpret_cast<const uint8_t *>(c.raw_delays.data()), c.raw_delays.size() * sizeof(double)});
        details.push_back(json::array({c.cluster_id, to_bits(c.mean_delay_ms), to_bits(c.std_delay_ms), c.chunk_count,
                                       as_ranges(c.chunk_numbers), sum.hex(), to_bits(c.time_start),
                                       to_bits(c.time_end), to_bits(c.mean_match_pct), to_bits(c.min_match_pct)}));
    }
    auto members = [](const ClusterMembers &clusters) {
        json list = json::array();
        for (const auto &[label, indices] : clusters) list.push_back(json::array({label, as_ranges(indices)}));
        return list;
    };
    for (const auto &[label, v] : d.validation_results) {
        json checks = json::array();
        for (const ValidationCheck *check : {&v.percentage, &v.duration, &v.match_quality})
            checks.push_back(
                json::array({check->passed, to_bits(check->value), to_bits(check->threshold), check->label}));
        validation.push_back(
            json::array({label, v.valid, checks, v.passed_count, v.total_checks, v.cluster_size,
                         to_bits(v.cluster_percentage), to_bits(v.cluster_duration_s), to_bits(v.avg_match_quality),
                         to_bits(v.min_match_quality), to_bits(v.time_start), to_bits(v.time_end)}));
    }
    for (const auto &[t, delay] : d.noise_points) noise.push_back(json::array({to_bits(t), to_bits(delay)}));
    out["details"] = details;
    out["valid"] = members(d.valid_clusters);
    out["invalid"] = members(d.invalid_clusters);
    out["validation"] = validation;
    out["noise"] = noise;
    return out;
}

// The stability record as the Python app's dict, every float as "f:" and its bits.
json stability_json(const std::optional<SyncStability> &stability) {
    if (!stability) return nullptr;
    const SyncStability &s = *stability;
    auto f = [](double v) { return "f:" + to_bits(v); };
    json out{{"source", s.source}, {"variance_detected", s.variance_detected}};
    if (s.reason) {
        out["reason"] = *s.reason;
        out["chunk_count"] = s.chunk_count;
        return out;
    }
    out["max_variance_ms"] = f(s.max_variance_ms);
    if (!s.is_stepping) {
        out["std_dev_ms"] = f(*s.std_dev_ms);
        out["mean_delay_ms"] = f(*s.mean_delay_ms);
        out["min_delay_ms"] = f(*s.min_delay_ms);
        out["max_delay_ms"] = f(*s.max_delay_ms);
    }
    out["chunk_count"] = s.chunk_count;
    out["outlier_count"] = s.outlier_count;
    out["outliers"] = json::array();
    for (const StabilityOutlier &o : s.outliers) {
        json one;
        if (o.cluster_id) one["cluster_id"] = *o.cluster_id;
        one["chunk_index"] = o.chunk_index;
        if (o.time_s) one["time_s"] = f(*o.time_s);
        one["delay_ms"] = f(o.delay_ms);
        one["deviation_ms"] = f(o.deviation_ms);
        out["outliers"].push_back(one);
    }
    out["cluster_count"] = s.cluster_count;
    out["is_stepping"] = s.is_stepping;
    if (s.is_stepping) {
        out["cluster_issues"] = json::array();
        for (const ClusterIssue &issue : s.cluster_issues)
            out["cluster_issues"].push_back({{"cluster_id", issue.cluster_id},
                                             {"mean_delay", f(issue.mean_delay)},
                                             {"variance", f(issue.variance)},
                                             {"outlier_count", issue.outlier_count}});
    }
    return out;
}

// The cases of tests/data/run_analysis.json.
json run_analysis_case(const json &c, const json &runs) {
    const std::string op = c["op"];
    if (op == "dbscan") {
        std::vector<double> values;
        for (const json &v : c["values"]) values.push_back(from_bits(v));
        return dbscan(values, from_bits(c["eps"]), c["min_samples"].get<int64_t>());
    }
    if (op == "pystats") {
        std::vector<double> values;
        for (const json &v : c["in"]) values.push_back(from_bits(v));
        return json{{"mean", to_bits(pystats::mean(values))}, {"stdev", to_bits(pystats::stdev(values))}};
    }
    const std::vector<WindowResult> results = described_results(runs[c["run"].get<size_t>()]);
    if (op == "diagnose")
        return diagnosis_json(diagnose_audio_issue(results, diagnosis_settings(c["settings"]),
                                                   from_bits(c["framerate"]), c["codec"].get<std::string>()));
    if (op == "stability") {
        const Diagnosis diagnosis =
            diagnose_audio_issue(results, diagnosis_settings(c["diagnosis_settings"]), 24000.0 / 1001.0, "A_AC3");
        StabilitySettings settings;
        for (const auto &[key, value] : c["settings"].items()) {
            if (key == "sync_stability_enabled")
                settings.sync_stability_enabled = value;
            else if (key == "sync_stability_variance_threshold")
                settings.sync_stability_variance_threshold = value;
            else if (key == "sync_stability_min_windows")
                settings.sync_stability_min_windows = value;
            else if (key == "sync_stability_outlier_mode")
                settings.sync_stability_outlier_mode = value;
            else if (key == "sync_stability_outlier_threshold")
                settings.sync_stability_outlier_threshold = value;
            else
                throw std::runtime_error("a stability setting the runner does not know: " + key);
        }
        // (as the analysis step: the groups of a stepped run, when there are any)
        const bool stepped = diagnosis.kind == DiagnosisKind::Stepping && !diagnosis.cluster_details.empty();
        const StabilityResult result =
            analyze_sync_stability(results, c["source"].get<std::string>(), settings,
                                   stepped ? std::span<const ClusterDiagnostic>(diagnosis.cluster_details)
                                           : std::span<const ClusterDiagnostic>());
        return json{{"stability", stability_json(result.stability)}, {"log", texts(result.log)}, {"stepped", stepped}};
    }
    // "summary"
    const SummarySettings settings{from_bits(c["outlier_ms"]), from_bits(c["eps"]), from_bits(c["pct"])};
    return texts(dense_summary(results, c["silence"].get<int64_t>(), c["method"].get<std::string>(),
                               from_bits(c["duration"]), from_bits(c["scan_start"]), from_bits(c["scan_end"]),
                               settings));
}

// A frame and a pair of videos as tests/reference/gen_videodiff.py describes them.
std::vector<uint8_t> described_frame(const std::string &kind, int64_t seed) {
    uint32_t x = static_cast<uint32_t>((static_cast<uint64_t>(seed) * 2654435761u) & 0x7FFFFFFF);
    auto noise = [&x] {
        x = (x * 1103515245u + 12345u) & 0x7FFFFFFF;
        return static_cast<uint8_t>((x >> 16) & 0xFF);
    };
    std::vector<uint8_t> frame(1024);
    if (kind == "noise") {
        for (uint8_t &v : frame) v = noise();
    } else if (kind == "blocks") {
        uint8_t blocks[64];
        for (uint8_t &v : blocks) v = noise();
        for (size_t i = 0; i < 1024; i++) frame[i] = blocks[(i / 32 / 4) * 8 + (i % 32) / 4];
    } else if (kind == "smooth") {
        const int64_t base = seed % 200, a = (seed >> 3) % 7 - 3, b = (seed >> 6) % 7 - 3;
        for (int64_t i = 0; i < 1024; i++)
            frame[static_cast<size_t>(i)] = static_cast<uint8_t>(
                std::clamp<int64_t>(base + (a * (i % 32) + b * (i / 32) + 1000) / 2 - 500 + (noise() & 3), 0, 255));
    } else {
        std::fill(frame.begin(), frame.end(), static_cast<uint8_t>(seed % 256));
    }
    return frame;
}

uint64_t splitmix(uint64_t x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

void described_videos(const json &v, FrameHashes &ref, FrameHashes &target) {
    const int64_t n_ref = v["n_ref"], n_target = v["n_target"], seed = v["seed"];
    const double ms_ref = 1000.0 / v["fps_ref"].get<double>(), ms_target = 1000.0 / v["fps_target"].get<double>();
    for (int64_t i = 0; i < n_ref; i++) {
        int64_t scene = i;
        for (const json &still : v["static"])
            if (still[0].get<int64_t>() <= i && i < still[1].get<int64_t>()) {
                scene = still[0];
                break;
            }
        ref.hashes.push_back(splitmix(static_cast<uint64_t>(seed * 1000003 + scene)));
        ref.timestamps_ms.push_back(static_cast<double>(i) * ms_ref);
    }
    const int64_t junk_every = v["junk_every"], max_flips = v["max_flips"];
    for (int64_t j = 0; j < n_target; j++) {
        const int64_t source =
            j +
            (!v["second_at"].is_null() && j >= v["second_at"].get<int64_t>() ? v["shift2"] : v["shift"]).get<int64_t>();
        uint64_t h;
        if (source < 0 || source >= n_ref || (junk_every && j % junk_every == 1)) {
            h = splitmix(static_cast<uint64_t>(seed * 7919 + 21845 + j));
        } else {
            h = ref.hashes[static_cast<size_t>(source)];
            const int64_t flips = ((j * 2654435761) >> 11) % (max_flips + 1);
            for (int64_t k = 0; k < flips; k++) h ^= uint64_t{1} << ((j * 31 + k * 17) % 64);
        }
        target.hashes.push_back(h);
        target.timestamps_ms.push_back(static_cast<double>(j) * ms_target);
    }
}

// The cases of tests/data/videodiff.json.
json videodiff_case(const json &c) {
    const std::string op = c["op"];
    if (op == "np_integers") {
        np::Generator random(std::stoull(c["seed"].get<std::string>()));
        const int64_t n = static_cast<int64_t>(std::stoull(c["n"].get<std::string>()));
        json out = json::array();
        for (size_t i = 0; i < c["out"].size(); i++) out.push_back(std::to_string(random.integers(0, n)));
        return out;
    }
    if (op == "dhash") {
        char text[17];
        std::snprintf(
            text, sizeof text, "%016llx",
            static_cast<unsigned long long>(dhash(described_frame(c["frame"][0], c["frame"][1].get<int64_t>()))));
        return std::string(text);
    }
    if (op == "probe_fps")
        return json::array({to_bits(parse_probe_fps(c["text"].get<std::string>())),
                            probe_fps_command("ffprobe", "/a folder/video 1.mkv")});
    FrameHashes ref, target;
    described_videos(c["videos"], ref, target);
    if (op == "match") {
        json out = json::array();
        for (const FrameMatch &m : match_frames(ref.hashes, ref.timestamps_ms, target.hashes, target.timestamps_ms,
                                                c["max_hamming"].get<int64_t>()))
            out.push_back(json::array({to_bits(m.ref_ms), to_bits(m.target_ms)}));
        return out;
    }
    // "analyze"
    VideoDiffSettings settings;
    for (const auto &[key, value] : c["settings"].items()) {
        if (key == "videodiff_sample_fps")
            settings.videodiff_sample_fps = value;
        else if (key == "videodiff_match_threshold")
            settings.videodiff_match_threshold = value;
        else if (key == "videodiff_min_matches")
            settings.videodiff_min_matches = value;
        else if (key == "videodiff_inlier_threshold_ms")
            settings.videodiff_inlier_threshold_ms = value;
        else
            throw std::runtime_error("a VideoDiff setting the runner does not know: " + key);
    }
    std::vector<Note> log = videodiff_intro(settings);
    const auto analyzed = analyze_frames(ref, target, settings, "ref.mkv", "target.mkv", log);
    if (!analyzed) return json{{"error", analyzed.error().text}, {"log", texts(log)}};
    const VideoDiffResult &r = *analyzed;
    return json{{"result", json::array({r.offset.value, to_bits(r.raw_offset_ms), r.matched_frames, r.inlier_count,
                                        to_bits(r.inlier_ratio), to_bits(r.mean_residual_ms), r.confidence,
                                        r.ref_frames_extracted, r.target_frames_extracted, r.speed_drift_detected})},
                {"log", texts(log)}};
}

} // namespace

// The cases of tests/data/separation_plan.json: the windows a track is
// separated in, and the time its separation may take.
json separation_case(const json &c) {
    if (c["op"] == "timeout") {
        const SeparationTimeout limit =
            separation_timeout(c["samples"].get<int64_t>(), c["rate"].get<int64_t>(), c["timeout"].get<int64_t>());
        json log = json::array();
        for (const Note &note : limit.log) log.push_back(note.text);
        return {{"seconds", limit.seconds}, {"log", log}};
    }
    json out = json::array();
    for (const SeparationWindow &w :
         plan_separation(c["samples"].get<int64_t>(), c["window"].get<int64_t>(), c["context"].get<int64_t>()))
        out.push_back({w.start, w.end, w.from, w.to});
    return out;
}

int run_analysis_cases(const char *path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
    for (const json &c : data["cases"]) {
        // which reference file this is shows in a key only it has
        const json out = data.contains("separation")  ? separation_case(c)
                         : data.contains("videodiff") ? videodiff_case(c)
                         : data.contains("files")     ? tracks_case(c, data["files"])
                         : data.contains("sklearn")   ? run_analysis_case(c, data["runs"])
                         : data.contains("runs")      ? run(c, data["runs"])
                         : data.contains("numpy")     ? dense_case(c)
                                                      : filter_case(c);
        std::printf("%s\n", out.dump(-1, ' ', true).c_str());
    }
    return 0;
}
