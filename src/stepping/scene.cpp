#include "stepping/scene.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>

#include <json.hpp>

#include "media/frames.h"

namespace vsg::stepping {

std::vector<std::string> video_probe_command(const std::string &ffprobe, const std::string &video) {
    return {ffprobe, "-v",   "error", "-select_streams", "v:0", "-show_entries", "stream=codec_name,field_order",
            "-of",   "json", video};
}

bool can_detect_scenes(std::string_view ffprobe_json) {
    using nlohmann::json;
    // _probe_video_stream: anything that goes wrong is "unknown", which is not a codec the detection reads
    std::string codec = "unknown", field_order = "unknown";
    if (!ffprobe_json.empty()) {
        const json data = json::parse(ffprobe_json, nullptr, false);
        if (data.is_object() && data.contains("streams") && data["streams"].is_array() && !data["streams"].empty() &&
            data["streams"][0].is_object()) {
            const json &stream = data["streams"][0];
            // (a value that is no text is no codec the lists know, and no field order they accept)
            const auto text = [&](const char *key) -> std::string {
                const auto found = stream.find(key);
                if (found == stream.end()) return "unknown";
                return found->is_string() ? found->get<std::string>() : std::string("\x01not a text");
            };
            codec = text("codec_name");
            field_order = text("field_order");
        }
    }
    if (codec == "mpeg2video" || codec == "mpeg1video") return false;
    if (field_order != "progressive" && field_order != "unknown") return false;
    return codec == "h264" || codec == "hevc" || codec == "h265" || codec == "av1" || codec == "vp9";
}

LumaStats luma_stats(std::span<const uint8_t> plane, int bytes) {
    LumaStats out;
    int64_t sum = 0, count = 0;
    if (bytes == 1) {
        for (const uint8_t v : plane) {
            ++out.hist[v];
            sum += v;
        }
        count = static_cast<int64_t>(plane.size());
    } else {
        for (size_t at = 0; at + 2 <= plane.size(); at += 2) {
            uint16_t v;
            std::memcpy(&v, plane.data() + at, 2);
            if (v < 256)
                ++out.hist[v];
            else if (v == 256)
                ++out.hist[255];
            sum += v;
            ++count;
        }
    }
    // (whole numbers add up exactly, so the mean is one division whatever order numpy adds in)
    out.mean = count > 0 ? static_cast<double>(sum) / static_cast<double>(count) : std::nan("");
    return out;
}

namespace {

// Python's int() of a float: toward zero.
int64_t whole_part(double x) {
    if (!std::isfinite(x)) return 0;
    return static_cast<int64_t>(std::trunc(std::clamp(x, -9.0e18, 9.0e18)));
}

} // namespace

SceneDetectResult detect_scenes(double fps, int64_t num_frames, double scan_start_s, double scan_end_s,
                                const std::function<std::optional<LumaStats>(int64_t)> &frame,
                                std::vector<std::string> &log, double cut_threshold, double black_threshold) {
    SceneDetectResult out;
    if (!(fps > 0)) {
        log.push_back("[Scene Detect] Invalid FPS — skipping");
        return out;
    }
    const int64_t start_frame = std::max<int64_t>(1, whole_part(scan_start_s * fps));
    const int64_t end_frame = std::min<int64_t>(whole_part(scan_end_s * fps), num_frames - 1);

    bool in_black = false;
    int64_t black_start_frame = 0;
    std::optional<std::array<int64_t, 256>> prev_hist;
    for (int64_t fn = start_frame; fn < end_frame; ++fn) {
        const std::optional<LumaStats> stats = frame(fn);
        if (!stats) continue;

        // a scene cut: how far the counts are from the frame before, over both frames' counts
        if (prev_hist) {
            int64_t total = 0, apart = 0;
            for (size_t i = 0; i < 256; ++i) {
                total += stats->hist[i] + (*prev_hist)[i];
                apart += std::llabs(stats->hist[i] - (*prev_hist)[i]);
            }
            const double diff = total > 0 ? static_cast<double>(apart) / static_cast<double>(total) : 0.0;
            if (diff > cut_threshold)
                out.cuts.push_back({static_cast<double>(fn) / fps, fn, diff, stats->mean,
                                    stats->mean < black_threshold ? "BLACK" : "HARD_CUT"});
        }

        // black frames in a row
        if (stats->mean < black_threshold && !in_black) {
            black_start_frame = fn;
            in_black = true;
        } else if (stats->mean >= black_threshold && in_black) {
            const double dur_ms = static_cast<double>(fn - black_start_frame) / fps * 1000;
            if (dur_ms > 10)
                out.black_zones.push_back(
                    {static_cast<double>(black_start_frame) / fps, static_cast<double>(fn) / fps, dur_ms});
            in_black = false;
        }
        prev_hist = stats->hist;
    }
    // black up to the end of what was looked at
    if (in_black) {
        const double dur_ms = static_cast<double>(end_frame - black_start_frame) / fps * 1000;
        if (dur_ms > 10)
            out.black_zones.push_back(
                {static_cast<double>(black_start_frame) / fps, static_cast<double>(end_frame) / fps, dur_ms});
    }
    return out;
}

struct SceneSource::Impl {
    std::optional<media::FrameReader> reader;
    std::string error;
    media::PlaneFrame plane;
};

SceneSource::SceneSource(const std::string &video, const std::string &index_path, const std::atomic<bool> *cancel)
    : impl_(std::make_unique<Impl>()) {
    auto reader = media::FrameReader::open(video, index_path, cancel);
    if (reader)
        impl_->reader.emplace(std::move(*reader));
    else
        impl_->error = reader.error().text;
}
SceneSource::~SceneSource() = default;
SceneSource::SceneSource(SceneSource &&) noexcept = default;

SceneDetectResult SceneSource::detect(double scan_start_s, double scan_end_s, std::vector<std::string> &log) {
    if (!impl_->reader) {
        log.push_back(std::format("[Scene Detect] Failed to open video: {}", impl_->error));
        return {};
    }
    media::FrameReader &reader = *impl_->reader;
    // The Python code brings a clip that is not YUV to 8-bit YUV first; no
    // video the detection is let at is such a clip, and here it is not
    // converted: the line the Python code has for a clip it cannot convert.
    if (!reader.yuv()) {
        log.push_back("[Scene Detect] Cannot convert clip format — skipping");
        return {};
    }
    const Rational rate = reader.fps();
    const double fps = static_cast<double>(rate.num()) / static_cast<double>(rate.den());
    return detect_scenes(
        fps, reader.frames(), scan_start_s, scan_end_s,
        [&](int64_t n) -> std::optional<LumaStats> {
            if (!reader.read_first_plane(n, impl_->plane)) return std::nullopt;
            return luma_stats(impl_->plane.data, impl_->plane.bytes);
        },
        log);
}

} // namespace vsg::stepping
