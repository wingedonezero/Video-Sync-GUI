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

#include <bit>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <json.hpp>

#include "analysis/delay_selection.h"
#include "analysis/filtering.h"
#include "analysis/global_shift.h"
#include "analysis/tracks.h"
#include "media/hash.h"
#include "media/mkv_info.h"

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

// The cases of tests/data/filters.json.
json filter_case(const json &c) {
    const std::string op = c["op"];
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
    std::string first;
    for (size_t i = 0; i < std::min<size_t>(out.size(), 8); i++) {
        char text[9];
        uint32_t raw = std::bit_cast<uint32_t>(out[i]);
        // the bytes as the file holds them (lowest first)
        std::snprintf(text, sizeof text, "%02x%02x%02x%02x", raw & 255, (raw >> 8) & 255, (raw >> 16) & 255, raw >> 24);
        first += text;
    }
    return json::array({sha_of(out), first});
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

} // namespace

int run_analysis_cases(const char *path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
    for (const json &c : data["cases"]) {
        const json out = data.contains("files") ? tracks_case(c, data["files"])
                         : data.contains("runs") ? run(c, data["runs"])
                                                 : filter_case(c);
        std::printf("%s\n", out.dump(-1, ' ', true).c_str());
    }
    return 0;
}
