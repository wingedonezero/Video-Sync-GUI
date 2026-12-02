// `vsg-unit frame-index <video> <index file> [<timecodes out>]`: a video's
// frame index read through src/media/frame_index.h. Prints one JSON object
// (the track, the counts, the time base, whether the index was built now),
// and with a third argument writes the frame times as ffms2's own
// "timecodes" file would hold them, so the file can be compared byte for
// byte with the one the Python app's VapourSynth plugin writes.

#include <bit>
#include <cstdint>
#include <cstdio>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

#include <json.hpp>

#include "base/pytext.h"
#include "media/frame_index.h"
#include "media/frames.h"
#include "media/hash.h"
#include "media/video_properties.h"

int frame_index_file(const char *video, const char *index_path, const char *timecodes_out) {
    using nlohmann::json;
    const auto index = vsg::media::read_frame_index(video, index_path);
    if (!index) {
        std::printf("%s\n",
                    json{{"fails", vsg::number(index.error().code)}, {"text", index.error().text}}.dump().c_str());
        return 0;
    }
    const std::vector<double> times = vsg::media::frame_times_ms(*index);
    if (timecodes_out) {
        std::FILE *out = std::fopen(timecodes_out, "w");
        if (!out) return 1;
        std::fputs("# timecode format v2\n", out);
        // (two decimals of a number that has at most two is the number itself)
        for (const double time : times) std::fputs(std::format("{:.2f}\n", time).c_str(), out);
        std::fclose(out);
    }
    json first = json::array();
    for (size_t i = 0; i < times.size() && i < 5; i++) first.push_back(vsg::py::repr_float(times[i]));
    const auto named = vsg::media::frame_index_path(video, ".");
    std::printf("%s\n", json{{"track", index->track},
                             {"index_name", named ? vsg::py::path_name(*named) : std::string()},
                             {"frames", index->pts.size()},
                             {"source_frames", index->source_frames},
                             {"time_base", {index->time_base_num, index->time_base_den}},
                             {"built", index->built},
                             {"rebuilt", index->rebuilt},
                             {"first_times", first}}
                            .dump()
                            .c_str());
    return 0;
}

// `vsg-unit frames <video> <index file> <frame numbers file>`: a video's
// pictures as RGB through src/media/frames.h. The first line is the clip (its
// frame count, size, rate, pixel format); then one line per frame number of
// the file: the SHA-256 of its R, G and B planes, its time, what the decoder
// said of it; or the message number when it cannot be given.
// tests/test_frames.py compares with what the Python app's open_clip gave.
int frames_file(const char *video, const char *index_path, const char *numbers_path) {
    using nlohmann::json;
    auto reader = vsg::media::FrameReader::open(video, index_path);
    if (!reader) {
        std::printf("%s\n",
                    json{{"fails", vsg::number(reader.error().code)}, {"text", reader.error().text}}.dump().c_str());
        return 0;
    }
    std::printf("%s\n", json{{"frames", reader->frames()},
                             {"width", reader->width()},
                             {"height", reader->height()},
                             {"fps", {reader->fps().num(), reader->fps().den()}},
                             {"pixel_format", reader->pixel_format()}}
                            .dump()
                            .c_str());
    std::ifstream numbers(numbers_path);
    vsg::media::RgbFrame frame;
    for (int64_t n; numbers >> n;) {
        const auto marks = reader->read_rgb(n, frame);
        if (!marks) {
            std::printf("%s\n", json{{"n", n}, {"fails", vsg::number(marks.error().code)}, {"text", marks.error().text}}
                                    .dump()
                                    .c_str());
            continue;
        }
        vsg::media::Sha256 sum;
        sum.update(frame.planes);
        std::printf("%s\n", json{{"n", n},
                                 {"sha256", sum.hex()},
                                 {"time", std::format("{:016x}", std::bit_cast<uint64_t>(reader->time_s(n)))},
                                 {"marks",
                                  {marks->matrix, marks->transfer, marks->primaries, marks->range,
                                   marks->chroma_location, marks->field_based}}}
                                .dump()
                                .c_str());
    }
    return 0;
}

// `vsg-unit frames-raw <video> <index file> <first> <last> <out>`: frames
// first to last - 1 of a video as RGB (src/media/frames.h), written to <out>
// one after the other, each its R, G and B planes. Prints the pictures' size.
// tests/test_gpu_frame_descriptors.py hands the file to `vsg-gpu describe`.
int frames_raw(const char *video, const char *index_path, const char *first, const char *last, const char *out_path) {
    using nlohmann::json;
    auto reader = vsg::media::FrameReader::open(video, index_path);
    if (!reader) {
        std::printf("%s\n",
                    json{{"fails", vsg::number(reader.error().code)}, {"text", reader.error().text}}.dump().c_str());
        return 0;
    }
    std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
    vsg::media::RgbFrame frame;
    int64_t count = 0;
    for (int64_t n = std::stoll(first); n < std::stoll(last); n++, count++) {
        const auto marks = reader->read_rgb(n, frame);
        if (!marks) {
            std::printf("%s\n", json{{"n", n}, {"fails", vsg::number(marks.error().code)}, {"text", marks.error().text}}
                                    .dump()
                                    .c_str());
            return 0;
        }
        out.write(reinterpret_cast<const char *>(frame.planes.data()),
                  static_cast<std::streamsize>(frame.planes.size()));
    }
    out.close();
    if (!out) return 1;
    std::printf("%s\n",
                json{{"count", count}, {"width", reader->width()}, {"height", reader->height()}}.dump().c_str());
    return 0;
}

// `vsg-unit video-props <cases.json>`: src/media/video_properties.h on the
// cases of tests/data/video_properties.json (what ffprobe and mediainfo
// printed, as text), one JSON value per line; the first line is the three
// command lines. tests/test_video_properties.py compares with the Python app.

namespace {

using nlohmann::json;
using vsg::media::MediaInfoProps;
using vsg::media::ToolAnswer;
using vsg::media::VideoProperties;

std::string bits(double x) {
    if (x != x) return "nan";
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(x)));
    return text;
}

ToolAnswer answer_of(const json &said) {
    if (said.is_null()) return {false, std::nullopt};
    const bool found = said.value("found", true);
    if (!found || said["code"].get<int>() != 0) return {found, std::nullopt};
    return {true, said["stdout"].get<std::string>()};
}

json optional_bits(const std::optional<double> &x) {
    return x ? json(bits(*x)) : json(nullptr);
}
json optional_text(const std::optional<std::string> &x) {
    return x ? json(*x) : json(nullptr);
}
json fraction(const std::pair<int64_t, int64_t> &f) {
    return {f.first, f.second};
}

json dump(const VideoProperties &p) {
    json mediainfo = nullptr;
    if (p.mediainfo) {
        const MediaInfoProps &m = *p.mediainfo;
        mediainfo = {{"mi_fps", optional_bits(m.fps)},
                     {"mi_fps_mode", optional_text(m.fps_mode)},
                     {"mi_scan_type", optional_text(m.scan_type)},
                     {"mi_scan_order", optional_text(m.scan_order)},
                     {"mi_original_fps", optional_bits(m.original_fps)},
                     {"mi_codec", optional_text(m.codec)}};
    }
    return {{"fps", bits(p.fps)},
            {"fps_fraction", fraction(p.fps_fraction)},
            {"original_fps", optional_bits(p.original_fps)},
            {"original_fps_fraction", p.original_fps_fraction ? fraction(*p.original_fps_fraction) : json(nullptr)},
            {"is_vfr", p.is_vfr},
            {"is_soft_telecine", p.is_soft_telecine},
            {"interlaced", p.interlaced},
            {"field_order", p.field_order},
            {"scan_type", p.scan_type},
            {"content_type", p.content_type},
            {"is_sd", p.is_sd},
            {"is_dvd", p.is_dvd},
            {"duration_ms", bits(p.duration_ms)},
            {"frame_count", p.frame_count},
            {"width", p.width},
            {"height", p.height},
            {"detection_source", p.detection_source},
            {"codec_name", optional_text(p.codec_name)},
            {"detection_confidence", optional_text(p.detection_confidence)},
            {"mediainfo", mediainfo}};
}

// A line that says the app gave up on a value: kept up to where the reason
// starts (the reason's wording is Python's own there, and ours here).
std::vector<std::string> comparable(std::vector<std::string> lines) {
    for (std::string &line : lines)
        for (const char *prefix :
             {"[VideoProps] WARNING: Detection failed: ", "[FPS Detection] WARNING: FPS detection failed: "})
            if (line.starts_with(prefix)) line = prefix;
    return lines;
}

} // namespace

int run_video_props_cases(const char *path) {
    std::ifstream in(path);
    const json file = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    const json &commands = file["commands"];
    const auto video = [&](const char *which) { return commands[which].back().get<std::string>(); };
    std::printf("%s\n", json{{"ffprobe", vsg::media::video_properties_command("ffprobe", video("ffprobe"))},
                             {"mediainfo", vsg::media::mediainfo_command("mediainfo", video("mediainfo"))},
                             {"ffprobe fps", vsg::media::video_fps_command("ffprobe", video("ffprobe fps"))}}
                            .dump()
                            .c_str());
    std::map<std::string, VideoProperties> kept;
    for (const json &c : file["cases"]) {
        const std::string op = c["op"];
        json out;
        std::vector<std::string> log;
        if (op == "props") {
            const VideoProperties props = vsg::media::video_properties(
                c["name"].get<std::string>(), answer_of(c["ffprobe"]), [&] { return answer_of(c["mediainfo"]); }, log);
            const auto clock = vsg::media::frame_clock_rate(props);
            kept[c["label"].get<std::string>()] = props;
            out = {
                {"props", dump(props)}, {"log", comparable(log)}, {"clock", clock ? fraction(*clock) : json(nullptr)}};
        } else if (op == "fps") {
            const double fps = vsg::media::video_fps(c["name"].get<std::string>(), answer_of(c["ffprobe"]), log);
            out = {{"fps", bits(fps)}, {"log", comparable(log)}};
        } else if (op == "compare") {
            const vsg::media::VideoComparison r = vsg::media::compare_video_properties(
                kept.at(c["source"].get<std::string>()), kept.at(c["target"].get<std::string>()), log);
            out = {{"result",
                    {r.strategy, r.pair_type, r.fps_match, bits(r.fps_ratio), r.content_type_match, r.needs_scaling,
                     bits(r.scale_factor), r.warnings, r.detection_confidence}},
                   {"log", log}};
        }
        std::printf("%s\n", out.dump().c_str());
    }
    return 0;
}
