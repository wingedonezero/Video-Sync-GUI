#include "stepping/decode.h"

#include <cmath>
#include <cstring>
#include <format>
#include <span>

#include <json.hpp>

#include "base/pytext.h"
#include "media/stream_tool.h"

namespace vsg::stepping {

std::vector<std::string> audio_properties_command(const std::string &ffprobe, const std::string &file,
                                                  int64_t stream_index) {
    return {ffprobe,
            "-v",
            "error",
            "-select_streams",
            std::format("a:{}", stream_index),
            "-show_entries",
            "stream=channels,channel_layout,sample_rate",
            "-of",
            "json",
            file};
}

namespace {

// int(...) of a JSON value as Python's json gives it: a whole number, a
// fraction cut off, a text read as a whole number.
std::optional<int64_t> python_int(const nlohmann::json &value) {
    if (value.is_boolean()) return value.get<bool>() ? 1 : 0;
    if (value.is_number_integer()) return value.get<int64_t>();
    if (value.is_number()) {
        const double x = value.get<double>();
        if (!std::isfinite(x)) return std::nullopt;
        return static_cast<int64_t>(std::trunc(x));
    }
    if (value.is_string()) return py::to_int(value.get<std::string>());
    return std::nullopt;
}

} // namespace

Result<AudioProperties> audio_properties_of(std::string_view ffprobe_json) {
    using nlohmann::json;
    const auto refused = [](std::string_view why) {
        return fail(Msg::SteppingAudioUnreadable, std::format("Failed to parse ffprobe audio properties: {}", why));
    };
    if (ffprobe_json.empty()) return fail(Msg::SteppingAudioUnreadable, "Could not probe audio properties");
    const json data = json::parse(ffprobe_json, nullptr, false);
    if (data.is_discarded()) return refused("not JSON");
    if (!data.is_object() || !data.contains("streams")) return refused("'streams'");
    const json &streams = data["streams"];
    if (!streams.is_array() || streams.empty()) return refused("list index out of range");
    const json &info = streams[0];
    if (!info.is_object()) return refused("the stream is no object");

    AudioProperties out;
    if (const auto found = info.find("channels"); found != info.end()) {
        const auto value = python_int(*found);
        if (!value) return refused("channels");
        out.channels = *value;
    }
    if (const auto found = info.find("channel_layout"); found != info.end()) {
        if (!found->is_string()) return refused("channel_layout");
        out.channel_layout = found->get<std::string>();
    } else {
        out.channel_layout = out.channels == 1   ? "mono"
                             : out.channels == 6 ? "5.1(side)"
                             : out.channels == 8 ? "7.1"
                                                 : "stereo";
    }
    if (const auto found = info.find("sample_rate"); found != info.end()) {
        const auto value = python_int(*found);
        if (!value) return refused("sample_rate");
        out.sample_rate = *value;
    }
    return out;
}

std::vector<std::string> pcm_decode_command(const std::string &ffmpeg, const std::string &file, int64_t stream_index,
                                            int64_t sample_rate, int64_t channels) {
    return {ffmpeg, "-nostdin",
            "-v",   "error",
            "-i",   file,
            "-map", std::format("0:a:{}", stream_index),
            "-ac",  std::to_string(channels),
            "-ar",  std::to_string(sample_rate),
            "-f",   "s32le",
            "-"};
}

void PcmSink::feed(const uint8_t *bytes, size_t count) {
    total_ += count;
    size_t at = 0;
    // a sample begun in the piece before
    while (pending_count_ > 0 && pending_count_ < 4 && at < count) pending_[pending_count_++] = bytes[at++];
    if (pending_count_ == 4) {
        int32_t sample;
        std::memcpy(&sample, pending_, 4);
        samples_.push_back(sample);
        pending_count_ = 0;
    }
    const size_t whole = (count - at) / 4;
    const size_t before = samples_.size();
    samples_.resize(before + whole);
    if (whole > 0) std::memcpy(samples_.data() + before, bytes + at, whole * 4);
    at += whole * 4;
    while (at < count) pending_[pending_count_++] = bytes[at++];
}

Result<std::vector<int32_t>> decode_to_memory(const std::string &file, int64_t stream_index, int64_t sample_rate,
                                              int64_t channels, const std::string &ffmpeg,
                                              std::vector<std::string> &log, const std::atomic<bool> *cancel) {
    PcmSink sink;
    const auto ran = media::run_tool_bytes(
        pcm_decode_command(ffmpeg, file, stream_index, sample_rate, channels),
        [&](std::span<const uint8_t> bytes) { sink.feed(bytes.data(), bytes.size()); }, cancel);
    if (!ran && ran.error().code == Msg::ToolCancelled) return std::unexpected(ran.error());
    const std::string name = py::path_name(file);
    if (!ran || sink.bytes() == 0) {
        log.push_back(std::format("[ERROR] Failed to decode stream {} from {}", stream_index, name));
        return fail(Msg::SteppingAudioUnreadable,
                    std::format("Failed to decode stream {} from {}", stream_index, name));
    }
    if (sink.dropped_bytes() > 0)
        log.push_back(std::format("[BUFFER ALIGNMENT] Trimmed {} bytes from {}", sink.dropped_bytes(), name));
    return sink.take();
}

} // namespace vsg::stepping
