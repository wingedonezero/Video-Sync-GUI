// `vsg-unit stepping-cuts <cases.json>`: the place to cut by the audio
// (src/stepping/boundary, decode) on the cases of
// tests/data/stepping_cuts.json, which hold what the Python app gave for
// each (tests/reference/gen_stepping_cuts.py). One JSON object a case is
// printed; tests/test_stepping_cuts.py holds them against Python's.
//
// The audio is made here as the reference script makes it: a track is a
// list of pieces [kind, samples, level, number], turned into 32-bit samples
// by whole-number sums (signal() below; the script's function of that name).
// The decode of a short piece of a track is a slice of made tracks, on both
// sides.

#include <bit>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

#include <json.hpp>

#include "base/pytext.h"
#include "media/mkv_info.h"
#include "stepping/boundary.h"
#include "stepping/decode.h"
#include "stepping/scene.h"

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

// The stand-in for decoding a short piece of a track (the script's Tracks).
struct Tracks {
    std::vector<std::vector<float>> tracks;
    std::vector<int64_t> failing;

    Tracks(const json &specs, const json &fail) {
        for (const json &spec : specs) {
            std::vector<float> floats;
            for (const int32_t v : signal(spec))
                floats.push_back(static_cast<float>(static_cast<double>(v) / 2147483648.0));
            tracks.push_back(std::move(floats));
        }
        failing = fail.get<std::vector<int64_t>>();
    }

    stepping::DecodeWindow decode() const {
        return [this](int64_t stream, double start_s, double duration_s,
                      int64_t rate) -> std::optional<std::vector<float>> {
            for (const int64_t bad : failing)
                if (bad == stream) return std::nullopt;
            const std::vector<float> &track = tracks.at(static_cast<size_t>(stream));
            const int64_t size = static_cast<int64_t>(track.size());
            const double r = static_cast<double>(rate);
            const int64_t a = std::min(py::round_half_even((start_s > 0.0 ? start_s : 0.0) * r), size);
            const int64_t n = py::round_half_even((duration_s > 0.001 ? duration_s : 0.001) * r);
            const int64_t b = std::min(a + n, size);
            return std::vector<float>(track.begin() + a, track.begin() + b);
        };
    }
};

stepping::TrackStreams streams_of(const json &listed) {
    stepping::TrackStreams out;
    if (listed.is_null()) return out;
    // (a Python dict: a label named twice keeps its place and takes the later number)
    for (const json &entry : listed) {
        const std::string label = entry[0];
        bool there = false;
        for (auto &[name, index] : out)
            if (name == label) index = entry[1].get<int64_t>(), there = true;
        if (!there) out.emplace_back(label, entry[1].get<int64_t>());
    }
    return out;
}

json zone_json(const std::optional<stepping::SilenceZone> &z) {
    if (!z) return nullptr;
    return {to_bits(z->start_s), to_bits(z->end_s),       to_bits(z->center_s),
            to_bits(z->avg_db),  to_bits(z->duration_ms), z->source};
}

json levels_json(const std::vector<std::pair<std::string, double>> &levels) {
    json out = json::array();
    for (const auto &[label, db] : levels) out.push_back({label, to_bits(db)});
    return out;
}

json refine_case(const json &c) {
    stepping::RefineSettings settings;
    for (const auto &[key, value] : c["settings"].items()) {
        if (key == "stepping_silence_threshold_db")
            settings.stepping_silence_threshold_db = value;
        else if (key == "stepping_silence_min_duration_ms")
            settings.stepping_silence_min_duration_ms = value;
        else if (key == "stepping_silence_search_window_s")
            settings.stepping_silence_search_window_s = value;
        else if (key == "stepping_transient_detection_enabled")
            settings.stepping_transient_detection_enabled = value;
        else if (key == "stepping_transient_threshold")
            settings.stepping_transient_threshold = value;
        else if (key == "stepping_snap_to_video_frames")
            settings.stepping_snap_to_video_frames = value;
        else if (key == "stepping_video_snap_max_offset_s")
            settings.stepping_video_snap_max_offset_s = value;
        else if (key == "stepping_scene_detection_enabled")
            settings.stepping_scene_detection_enabled = value;
        else if (key == "stepping_silero_vad_enabled")
            settings.stepping_silero_vad_enabled = value;
        else if (key == "stepping_silero_vad_threshold")
            settings.stepping_silero_vad_threshold = value;
        else
            throw std::runtime_error("a setting the runner does not know: " + key);
    }
    std::vector<stepping::TransitionZone> zones;
    for (const json &z : c["zones"]) {
        const double before = from_bits(z[2]), after = from_bits(z[3]);
        zones.push_back({from_bits(z[0]), from_bits(z[1]), before, after, after - before});
    }
    stepping::RefineInputs inputs;
    inputs.has_video_path = c["video"].get<bool>();
    // a case with a video the detection reads: what the detection gives is the case's own, zone after zone
    json asked = json::array();
    size_t next_scene = 0;
    if (c.contains("scenes")) {
        inputs.video_usable = c["usable"].get<bool>();
        inputs.detect_scenes = [&](double scan_start, double scan_end, std::vector<std::string> &) {
            asked.push_back({to_bits(scan_start), to_bits(scan_end)});
            const json &made = c["scenes"].at(next_scene++);
            stepping::SceneDetectResult result;
            for (const json &cut : made["cuts"]) {
                const double mean = from_bits(cut[3]);
                result.cuts.push_back({from_bits(cut[0]), cut[1].get<int64_t>(), from_bits(cut[2]), mean,
                                       mean < 20.0 ? "BLACK" : "HARD_CUT"});
            }
            for (const json &zone : made["black"]) {
                const double a = from_bits(zone[0]), b = from_bits(zone[1]);
                result.black_zones.push_back({a, b, (b - a) * 1000.0});
            }
            return result;
        };
    }
    if (c["snap_ref"].get<bool>()) {
        const std::string packets = c["packets"].is_null() ? std::string() : c["packets"].get<std::string>();
        inputs.ref_video_packets = [packets] { return packets; };
    }
    std::optional<Tracks> tracks;
    if (!c["tracks"].is_null() && !c["streams"].is_null()) {
        tracks.emplace(c["tracks"], c["failing"]);
        inputs.track_streams = streams_of(c["streams"]);
        inputs.decode_window = tracks->decode();
    }
    std::vector<std::string> log;
    const std::vector<int32_t> pcm = signal(c["pcm"]);
    const auto refined = stepping::refine_boundaries(zones, pcm, c["sr"].get<int64_t>(), settings, inputs, log);
    if (!refined) return {{"error", refined.error().text}, {"msg", number(refined.error().code)}, {"log", log}};
    const std::vector<stepping::SplicePoint> &points = *refined;
    json out = json::array();
    for (const stepping::SplicePoint &p : points) {
        json residual = nullptr;
        if (p.multitrack_residual) {
            const stepping::MultitrackResidual &r = *p.multitrack_residual;
            residual = {{"loudest", {r.loudest_track, to_bits(r.loudest_db)}},
                        {"at", levels_json(r.per_track_db_at_splice)},
                        {"best",
                         {to_bits(r.best_alternative_t_s), to_bits(r.best_alternative_worst_db),
                          levels_json(r.best_alternative_per_track_db)}},
                        {"would", {to_bits(r.shift_ms_would_be), to_bits(r.improvement_db_would_be)}}};
        }
        out.push_back({{"times", {to_bits(p.ref_time_s), to_bits(p.src2_time_s)}},
                       {"delays", {to_bits(p.delay_before_ms), to_bits(p.delay_after_ms), to_bits(p.correction_ms)}},
                       {"zone", zone_json(p.silence_zone)},
                       {"score", to_bits(p.boundary.score)},
                       {"near_transient", p.boundary.near_transient},
                       {"overflow", to_bits(p.boundary.zone_overflow_ms)},
                       {"snapped", p.video_snapped},
                       {"snap_offset", to_bits(p.video_snap_offset_s)},
                       {"residual", residual},
                       {"same_zone", p.boundary.zone.has_value() == p.silence_zone.has_value()}});
        if (c.contains("scenes")) {
            const stepping::BoundaryResult &b = p.boundary;
            out.back()["video"] =
                b.video_scene ? json{b.video_scene->cuts.size(), b.video_scene->black_zones.size()} : json(nullptr);
            out.back()["overlap"] = {b.overlap_start_s ? json(to_bits(*b.overlap_start_s)) : json(nullptr),
                                     b.overlap_end_s ? json(to_bits(*b.overlap_end_s)) : json(nullptr),
                                     to_bits(b.overlap_dur_ms)};
        }
    }
    if (c.contains("scenes")) return {{"points", out}, {"log", log}, {"asked", asked}};
    return {{"points", out}, {"log", log}};
}

float from_bits32(const json &hex) {
    return std::bit_cast<float>(static_cast<uint32_t>(std::stoul(hex.get<std::string>(), nullptr, 16)));
}

// The stand-ins of the speech cases (the script's Decode and Model): two seconds of a made 16 kHz track from a
// second before the place, and the case's own numbers, one list a call.
struct Speech {
    std::vector<std::vector<float>> tracks;
    std::vector<int64_t> failing, odd;
    const json *numbers = nullptr;
    size_t next = 0;
    json commands = json::array();
    std::string file;

    Speech(const json &specs, const json &c, std::string name) : file(std::move(name)) {
        for (const json &spec : specs) {
            std::vector<float> floats;
            for (const int32_t v : signal(spec))
                floats.push_back(static_cast<float>(static_cast<double>(v) / 2147483648.0));
            tracks.push_back(std::move(floats));
        }
        failing = c["failing"].get<std::vector<int64_t>>();
        if (c.contains("odd")) odd = c["odd"].get<std::vector<int64_t>>();
        numbers = &c["numbers"];
    }

    stepping::DecodeSpeechWindow decode() {
        return [this](int64_t stream, double edit_time_s) -> std::optional<std::vector<float>> {
            commands.push_back(stepping::speech_decode_command("ffmpeg", file, stream, edit_time_s));
            for (const int64_t bad : failing)
                if (bad == stream) return std::nullopt;
            for (const int64_t bad : odd)
                if (bad == stream) return std::nullopt; // (bytes that make no whole samples)
            const std::vector<float> &track = tracks.at(static_cast<size_t>(stream));
            const int64_t size = static_cast<int64_t>(track.size());
            const double from = edit_time_s - 1 > 0 ? edit_time_s - 1 : 0.0;
            const int64_t a = std::min(py::round_half_even(from * 16000.0), size);
            const int64_t b = std::min<int64_t>(a + 32000, size);
            return std::vector<float>(track.begin() + a, track.begin() + b);
        };
    }

    stepping::SpeechProbabilities probabilities() {
        return [this](std::span<const float> pcm) -> Result<std::vector<float>> {
            std::vector<float> out;
            for (const json &value : numbers->at(next++)) out.push_back(from_bits32(value));
            // (the model gives one number for every whole piece of 512 samples but the last)
            const size_t pieces = pcm.size() > 512 ? (pcm.size() - 512 + 511) / 512 : 0;
            if (out.size() != pieces) return fail(Msg::GpuWorkerFailed, "the case's numbers do not fit its audio");
            return out;
        };
    }
};

json validations_json(const std::vector<stepping::TrackValidation> &all) {
    json out = json::array();
    for (const stepping::TrackValidation &t : all) out.push_back({t.track_name, to_bits(t.db), t.is_speech, t.status});
    return out;
}

json speech_refine_case(const json &c) {
    stepping::RefineSettings settings;
    for (const auto &[key, value] : c["settings"].items()) {
        if (key == "stepping_silero_vad_enabled")
            settings.stepping_silero_vad_enabled = value;
        else if (key == "stepping_silero_vad_threshold")
            settings.stepping_silero_vad_threshold = value;
        else
            throw std::runtime_error("a setting the runner does not know: " + key);
    }
    std::vector<stepping::TransitionZone> zones;
    for (const json &z : c["zones"]) {
        const double before = from_bits(z[2]), after = from_bits(z[3]);
        zones.push_back({from_bits(z[0]), from_bits(z[1]), before, after, after - before});
    }
    stepping::RefineInputs inputs;
    Speech speech(c["speech_tracks"], c, "src2.mkv");
    const Tracks levels(c["level_tracks"], json::array());
    if (!c["streams"].is_null()) {
        inputs.track_streams = streams_of(c["streams"]);
        inputs.decode_window = levels.decode();
        // (in the Python job the tracks are asked only when there is a model and a file)
        if (c["model"].get<bool>()) {
            inputs.speech_window = speech.decode();
            inputs.speech_probabilities = speech.probabilities();
        }
    }
    std::vector<std::string> log;
    const std::vector<int32_t> pcm = signal(c["pcm"]);
    const auto refined = stepping::refine_boundaries(zones, pcm, c["sr"].get<int64_t>(), settings, inputs, log);
    if (!refined) return {{"error", refined.error().text}, {"log", log}};
    json out = json::array();
    for (const stepping::SplicePoint &p : *refined)
        out.push_back({{"times", {to_bits(p.ref_time_s), to_bits(p.src2_time_s)}},
                       {"zone", zone_json(p.silence_zone)},
                       {"tracks", validations_json(p.boundary.track_validations)},
                       {"overlaps_speech", p.boundary.overlaps_speech},
                       {"residual", p.multitrack_residual.has_value()}});
    return {{"points", out}, {"log", log}, {"commands", speech.commands}};
}

json scene_json(const stepping::SceneDetectResult &result, const std::vector<std::string> &log) {
    json cuts = json::array(), black = json::array();
    for (const stepping::SceneCut &cut : result.cuts)
        cuts.push_back({to_bits(cut.time_s), cut.frame, to_bits(cut.diff), to_bits(cut.mean), cut.cut_type});
    for (const stepping::BlackZone &zone : result.black_zones)
        black.push_back({to_bits(zone.start_s), to_bits(zone.end_s), to_bits(zone.dur_ms)});
    return {{"cuts", cuts}, {"black", black}, {"log", log}};
}

json one(const json &c, const std::string &videos) {
    const std::string kind = c["op"];
    if (kind == "regions") {
        std::vector<float> numbers;
        for (const json &value : c["numbers"]) numbers.push_back(from_bits32(value));
        json out = json::array();
        for (const auto &[start, end] :
             stepping::speech_regions(numbers, c["samples"].get<int64_t>(), from_bits(c["threshold"]),
                                      from_bits(c["min_speech"]), from_bits(c["min_silence"])))
            out.push_back({to_bits(start), to_bits(end)});
        return out;
    }
    if (kind == "validate") {
        Speech speech(c["tracks"], c, "the file.mkv");
        std::vector<std::string> log;
        const auto found =
            stepping::validate_tracks(streams_of(c["streams"]), from_bits(c["edit"]), from_bits(c["threshold"]),
                                      speech.decode(), speech.probabilities(), log);
        if (!found) return {{"error", found.error().text}};
        return {{"tracks", validations_json(*found)}, {"log", log}, {"commands", speech.commands}};
    }
    if (kind == "speech_refine") return speech_refine_case(c);
    if (kind == "model") return nullptr; // (the real model: run by the test through the worker)
    if (kind == "probe")
        return {{"out", stepping::can_detect_scenes(c["text"].get<std::string>())},
                {"command", stepping::video_probe_command("ffprobe", "the video.mkv")}};
    if (kind == "scenes" || kind == "no_video") {
        // the video the test made from the case's recipe; its index beside it
        const std::string video =
            videos + "/" + (kind == "scenes" ? c["recipe"]["name"].get<std::string>() : "not there.mkv");
        stepping::SceneSource source(video, video + ".ffindex");
        json asks = json::array();
        if (kind == "no_video") {
            std::vector<std::string> log;
            return scene_json(source.detect(0.0, 5.0, log), log);
        }
        for (const json &ask : c["asks"]) {
            std::vector<std::string> log;
            asks.push_back(scene_json(source.detect(from_bits(ask["start"]), from_bits(ask["end"]), log), log));
        }
        return {{"asks", asks}};
    }
    const std::string op = c["op"];
    if (op == "silence") {
        json out = json::array();
        for (const stepping::SilenceZone &z :
             stepping::find_silence_zones_rms(signal(c["pcm"]), c["sr"].get<int64_t>(), from_bits(c["start"]),
                                              from_bits(c["end"]), from_bits(c["threshold"]), from_bits(c["min_ms"])))
            out.push_back(zone_json(z));
        return out;
    }
    if (op == "transients") {
        json out = json::array();
        for (const double t :
             stepping::detect_transients(signal(c["pcm"]), c["sr"].get<int64_t>(), from_bits(c["start"]),
                                         from_bits(c["end"]), from_bits(c["threshold"]), from_bits(c["window"])))
            out.push_back(to_bits(t));
        return out;
    }
    if (op == "crossing")
        return to_bits(stepping::snap_to_zero_crossing(signal(c["pcm"]), c["sr"].get<int64_t>(), from_bits(c["target"]),
                                                       from_bits(c["radius"])));
    if (op == "keyframes") {
        const std::vector<double> keyframes = stepping::keyframe_times_of(c["text"].get<std::string>());
        json asks = json::array();
        for (const json &ask : c["asks"]) {
            const auto snapped =
                stepping::snap_to_video_frame(from_bits(ask["boundary"]), keyframes, from_bits(ask["limit"]));
            asks.push_back(snapped ? json(to_bits(*snapped)) : json(nullptr));
        }
        return {{"asks", asks}, {"command", stepping::keyframe_probe_command("ffprobe", "ref.mkv")}};
    }
    if (op == "tracks") {
        const auto info = media::parse_mkv_info(c["text"].get<std::string>());
        if (!info) return {{"error", info.error().text}};
        json out = json::array();
        for (const auto &[label, index] : stepping::audio_track_map(info->tracks)) out.push_back({label, index});
        return out;
    }
    if (op == "window")
        return stepping::window_decode_command("ffmpeg", "the file.mkv", c["stream"].get<int64_t>(),
                                               from_bits(c["start"]), from_bits(c["duration"]),
                                               c["rate"].get<int64_t>());
    if (op == "levels") {
        const Tracks tracks(c["tracks"], c["failing"]);
        const stepping::TrackStreams streams = streams_of(c["streams"]);
        const int64_t sr = c["sr"];
        const auto at = stepping::measure_multitrack_rms_at(streams, from_bits(c["splice"]), sr, tracks.decode());
        const auto best = stepping::find_best_multitrack_position(streams, from_bits(c["zone"][0]),
                                                                  from_bits(c["zone"][1]), sr, tracks.decode());
        return {{"at", levels_json(at)},
                {"best", {to_bits(best.t_s), to_bits(best.worst_db), levels_json(best.per_track_db)}}};
    }
    if (op == "properties") {
        const auto found = stepping::audio_properties_of(c["text"].get<std::string>());
        json out = nullptr;
        if (found) out = {found->channels, found->channel_layout, found->sample_rate};
        return {{"out", out},
                {"msg", found ? json(nullptr) : json(number(found.error().code))},
                {"command", stepping::audio_properties_command("ffprobe", "the file.mkv", 2)}};
    }
    if (op == "pcm") {
        // the bytes fed in the pieces the case names
        const std::string hex = c["bytes"];
        std::vector<uint8_t> bytes;
        for (size_t i = 0; i + 1 < hex.size(); i += 2)
            bytes.push_back(static_cast<uint8_t>(std::stoul(hex.substr(i, 2), nullptr, 16)));
        stepping::PcmSink sink;
        size_t at = 0;
        for (const json &cut : c["pieces"]) {
            const size_t to = cut.get<size_t>();
            sink.feed(bytes.data() + at, to - at);
            at = to;
        }
        sink.feed(bytes.data() + at, bytes.size() - at);
        const size_t dropped = sink.dropped_bytes(), total = sink.bytes();
        return {{"samples", sink.take()},
                {"dropped", dropped},
                {"bytes", total},
                {"command", stepping::pcm_decode_command("ffmpeg", "folder/the file.mkv", 3, 44100, 1)}};
    }
    if (op == "refine") return refine_case(c);
    throw std::runtime_error("an operation the runner does not know: " + op);
}

} // namespace

int run_stepping_cuts_cases(const char *path, const char *videos) {
    std::ifstream in(path);
    const json request = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    for (const json &c : request["cases"]) std::printf("%s\n", one(c, videos ? videos : "").dump().c_str());
    return 0;
}
