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

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <json.hpp>

#include "analysis/decode.h"
#include "analysis/delay_selection.h"
#include "analysis/dense.h"
#include "analysis/filtering.h"
#include "analysis/global_shift.h"
#include "analysis/tracks.h"
#include "base/npmath.h"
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
    for (const Note &note : notes) out.push_back(json::array({static_cast<int>(note.level), static_cast<int>(note.code)}));
    return out;
}

double from_bits(const std::string &hex) { return std::bit_cast<double>(std::stoull(hex, nullptr, 16)); }

std::string text_or_empty(const json &value) { return value.is_null() ? std::string() : value.get<std::string>(); }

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
    const ContainerDelays container = container_delay_info(info, op == "container" ? c["label"].get<std::string>() : "Source 1");
    if (op == "container") {
        json delays = json::array();
        for (const auto &[id, delay] : container.info.audio_delays) delays.push_back(json::array({id, delay.value}));
        return json::array({json::array({container.info.video_delay.value, std::move(delays), 0}), texts(container.log)});
    }
    if (op == "actual") {
        const TrackDelay found = find_actual_correlation_track_delay(container.info, has_file ? &info : nullptr,
                                                                    whole_or_none(c["track"]), text_or_empty(c["lang"]),
                                                                    Ms(c["default"].get<int64_t>()));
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
    for (size_t i = 0; i + 1 < hex.size(); i += 2) data.push_back(static_cast<uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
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
        for (const auto &line : media::binary_run_log({reinterpret_cast<const char *>(text.data()), text.size()}, c["rc"]))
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
        const std::vector<Note> log = apply_lowpass(waveform, c["sr"], c["cutoff_hz"].get<int64_t>(), c["taps"].get<int64_t>());
        return json::array({sha_of(waveform), texts(log)});
    }
    if (op == "apply") {
        std::vector<float> waveform = samples_of(c["seed"], c["count"]);
        const std::vector<Note> log =
            apply_bandpass(waveform, c["sr"], from_bits(c["lowcut"]), from_bits(c["highcut"]), c["order"].get<int64_t>());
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
        return json::array({found.raw ? json(to_bits(*found.raw)) : json(nullptr), found.rounded ? json(*found.rounded) : json(nullptr),
                            texts(found.log)});
    }
    const Selected selected = calculate_delay(results, settings, c["mode"].get<std::string>(), c["role"].get<std::string>());
    json delay = nullptr;
    if (selected.delay)
        delay = json::array({selected.delay->rounded.value, to_bits(selected.delay->raw_ms), selected.delay->selection_method,
                             selected.delay->accepted_windows, selected.delay->total_windows});
    return json::array({std::move(delay), texts(selected.log), levels(selected.log)});
}

std::string to_bits32(float value) {
    char text[9];
    std::snprintf(text, sizeof text, "%08x", std::bit_cast<uint32_t>(value));
    return text;
}

float from_bits32(const std::string &hex) { return std::bit_cast<float>(static_cast<uint32_t>(std::stoul(hex, nullptr, 16))); }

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
        for (const json &v : c["in"]) values.push_back(from_bits(v)), narrow.push_back(static_cast<float>(values.back()));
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
        log.push_back(dense_progress_line(c["progress_done"].get<int64_t>(), plan->windows.total_positions, from_bits(c["elapsed"])));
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
            rows.push_back(json::array({r.delay.value, to_bits(r.raw_delay_ms), to_bits(r.match_pct), to_bits(r.start_s), r.accepted}));
        out["results"].push_back(std::move(rows));
    }
    // (the Python side only sees the peak fit when a window reached SCC)
    if (has_scc && !plan->active.starts.empty()) out["scc_peak_fit"] = plan->scc_peak_fit;
    return out;
}

} // namespace

int run_analysis_cases(const char *path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
    for (const json &c : data["cases"]) {
        const json out = data.contains("files")   ? tracks_case(c, data["files"])
                         : data.contains("runs")  ? run(c, data["runs"])
                         : data.contains("numpy") ? dense_case(c)
                                                  : filter_case(c);
        std::printf("%s\n", out.dump(-1, ' ', true).c_str());
    }
    return 0;
}
