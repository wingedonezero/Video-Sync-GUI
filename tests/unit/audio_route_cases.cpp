// `vsg-unit audio-route <cases.json>`: runs the rules that send an audio
// track its way before the merge (src/audio/route.h) on the cases of
// tests/data/audio_route.json and prints what each gave, one JSON value per
// line. tests/test_audio_route.py compares that with what the Python app's
// audio step gave.
//
// A float travels as the 16 hex digits of its 8 bytes.

#include <bit>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <json.hpp>

#include "audio/route.h"
#include "media/mkv_info.h"

namespace {

using nlohmann::json;
using namespace vsg;
using namespace vsg::audio;

double from_bits(const std::string &hex) {
    return std::bit_cast<double>(std::stoull(hex, nullptr, 16));
}

std::string to_bits(double value) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(value)));
    return text;
}

JobDelays delays_of(const json &job) {
    JobDelays delays;
    for (const auto &[source, ms] : job["source"].items()) delays.source[source] = Ms(ms.get<int64_t>());
    for (const auto &[source, ms] : job["raw"].items()) delays.raw_source[source] = from_bits(ms);
    delays.global_shift = Ms(job["shift"].get<int64_t>());
    delays.raw_global_shift_ms = from_bits(job["raw_shift"]);
    return delays;
}

std::optional<std::string> text_or_none(const json &value) {
    return value.is_null() ? std::nullopt : std::optional(value.get<std::string>());
}

// mkvmerge's listing of a file, or nothing where it could not list it.
std::optional<media::MkvInfo> listing(const json &value) {
    if (value.is_null()) return std::nullopt;
    auto info = media::parse_mkv_info(value.dump());
    return info ? std::optional(std::move(*info)) : std::nullopt;
}

json run(const json &c, const json &data) {
    const std::string op = c["op"];
    if (op == "flac_skip") {
        // the stream goes the way it comes in a job: as ffprobe's text
        std::optional<StreamFacts> facts;
        if (!c["stream"].is_null()) facts = first_stream_facts(json{{"streams", {c["stream"]}}}.dump());
        const auto reason = flac_skip_reason(c["codec_id"].get<std::string>(), facts ? &*facts : nullptr);
        return reason ? json(*reason) : json(nullptr);
    }
    if (op == "s1_offset") {
        const auto info = media::parse_mkv_info(c["info"].dump());
        return to_bits(source1_audio_offset_ms(info ? *info : media::MkvInfo{}, c["id"]));
    }
    if (op == "video_end") {
        std::vector<double> times;
        for (const json &t : data["grids"][c["grid"].get<size_t>()]) times.push_back(from_bits(t));
        const auto end = output_video_end_ms(times, from_bits(c["delay"]));
        return end ? json(to_bits(*end)) : json{{"error", end.error().text}};
    }
    if (op == "exact_delay")
        return to_bits(exact_delay_ms(delays_of(data["jobs"][c["job"].get<size_t>()]), c["source"].get<std::string>(),
                                      text_or_none(c["sync_to"]), from_bits(c["offset"])));
    if (op == "mkvmerge_delay")
        return mkvmerge_delay(delays_of(data["jobs"][c["job"].get<size_t>()]), c["source"].get<std::string>(),
                              text_or_none(c["sync_to"]), from_bits(c["container"]))
            .value;
    if (op == "cut_read") {
        const auto extraction = listing(c["extraction"]), cut = listing(c["cut"]);
        const auto problem = cut_read_problem(extraction ? &*extraction : nullptr, cut ? &*cut : nullptr);
        return problem ? json(*problem) : json(nullptr);
    }
    if (op == "label") return track_label(c["source"].get<std::string>(), c["id"], c["preserved"]);
    return {{"error", "no such op: " + op}};
}

} // namespace

int run_audio_route_cases(const char *path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
    // ASCII only, so a line of output is a line whatever the text in it.
    for (const json &c : data["cases"]) std::printf("%s\n", run(c, data).dump(-1, ' ', true).c_str());
    return 0;
}
