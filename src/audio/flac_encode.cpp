#include "audio/flac_encode.h"

#include <filesystem>
#include <format>

#include <json.hpp>

#include "base/pytext.h"

namespace vsg::audio {

namespace {

using nlohmann::json;

// FLAC's own channel orders; the first of each is the default.
constexpr std::string_view kNativeLayouts[9][2] = {
    {"", ""},    {"mono", ""}, {"stereo", ""}, {"3.0", ""}, {"quad", ""}, {"5.0", "5.0(side)"}, {"5.1", "5.1(side)"},
    {"6.1", ""}, {"7.1", ""},
};

std::unexpected<Error> failed(std::string text) {
    return fail(Msg::AudioFinishFailed, std::move(text));
}

// Python's truth of a JSON value: false for null, false, 0, "", [] and {}.
bool truthy(const json &v) {
    if (v.is_null()) return false;
    if (v.is_boolean()) return v.get<bool>();
    if (v.is_number()) return v.get<double>() != 0;
    if (v.is_string()) return !v.get_ref<const std::string &>().empty();
    return !v.empty();
}

// Python's int() of a JSON value; empty where it raises.
std::optional<int64_t> to_int(const json &v) {
    if (v.is_boolean()) return v.get<bool>() ? 1 : 0;
    if (v.is_number_integer()) return v.get<int64_t>();
    if (v.is_number_float()) return static_cast<int64_t>(v.get<double>()); // towards zero, as int() does
    if (v.is_string()) return py::to_int(v.get_ref<const std::string &>());
    return std::nullopt;
}

// Python's str() of a value that is known to be truthy.
std::string to_text(const json &v) {
    return v.is_string() ? v.get<std::string>() : v.dump();
}

} // namespace

const std::vector<std::string> &strict_decode_args() {
    static const std::vector<std::string> args = {"-err_detect", "+crccheck+explode", "-xerror"};
    return args;
}

Result<std::string> default_layout(int channels) {
    if (channels < 1 || channels > 8)
        return failed(std::format("FLAC has no default layout for {} channels", channels));
    return std::string(kNativeLayouts[channels][0]);
}

bool is_native_layout(std::string_view layout, int channels) {
    if (channels < 1 || channels > 8) return false;
    return layout == kNativeLayouts[channels][0] ||
           (!kNativeLayouts[channels][1].empty() && layout == kNativeLayouts[channels][1]);
}

Result<std::string> output_layout(const SourceFormat &format) {
    if (format.channel_layout && !format.channel_layout->empty()) return *format.channel_layout;
    return default_layout(format.channels);
}

Result<SourceFormat> parse_source_format(std::string_view ffprobe_json, const std::string &path, int stream_index) {
    // The Python app stops with an exception that is not its own error on
    // text that is not JSON, and on a stream without a usable sample rate or
    // channel count; here those are errors like the rest.
    const json parsed = json::parse(ffprobe_json, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
        return failed(std::format("ffprobe's answer for {} is not JSON", path));
    const auto streams = parsed.find("streams");
    if (streams == parsed.end() || !truthy(*streams) || !streams->is_array())
        return failed(std::format("no audio stream {} in {}", stream_index, path));
    const json &st = (*streams)[0];
    if (!st.is_object()) return failed(std::format("ffprobe's answer for {} is not a stream", path));

    SourceFormat format;
    for (const char *key : {"bits_per_raw_sample", "bits_per_sample"}) {
        const auto found = st.find(key);
        const auto value = found != st.end() && truthy(*found) ? to_int(*found) : std::optional<int64_t>(0);
        format.bits = static_cast<int>(value.value_or(0));
        if (format.bits) break;
    }
    if (const auto layout = st.find("channel_layout"); layout != st.end() && !layout->is_null()) {
        const std::string text = to_text(*layout);
        if (!text.empty() && text != "unknown") format.channel_layout = text;
    }
    if (const auto codec = st.find("codec_name"); codec != st.end() && truthy(*codec))
        format.codec_name = to_text(*codec);
    if (const auto fmt = st.find("sample_fmt"); fmt != st.end() && truthy(*fmt)) format.sample_fmt = to_text(*fmt);
    const auto rate = st.contains("sample_rate") ? to_int(st["sample_rate"]) : std::nullopt;
    const auto channels = st.contains("channels") ? to_int(st["channels"]) : std::nullopt;
    if (!rate || !channels) return failed(std::format("ffprobe gives no sample rate or channel count for {}", path));
    format.sample_rate = *rate;
    format.channels = static_cast<int>(*channels);
    return format;
}

Result<SourceFormat> probe_source_format(const std::string &path, int stream_index, const FlacTools &tools) {
    const auto out = media::run_tool({tools.ffprobe, "-v", "error", "-select_streams",
                                      std::format("a:{}", stream_index), "-show_entries",
                                      "stream=codec_name,sample_fmt,sample_rate,channels,channel_layout,"
                                      "bits_per_raw_sample,bits_per_sample",
                                      "-of", "json", path},
                                     tools.log, tools.cancel);
    if (!out) {
        if (out.error().code == Msg::ToolCancelled) return std::unexpected(out.error());
        return failed(std::format("ffprobe failed on {}", path));
    }
    return parse_source_format(*out, path, stream_index);
}

Result<std::string> build_filter_graph(int stream_index, const SourceFormat &format, const EditPlan &plan) {
    const auto layout = output_layout(format);
    if (!layout) return std::unexpected(layout.error());
    const std::string pin = std::format("aformat=sample_fmts={}:channel_layouts={}", format.flac_sample_fmt(), *layout);
    std::string graph, joined;
    size_t i = 0;
    for (const EditOp &op : plan.ops()) {
        if (const Take *take = std::get_if<Take>(&op)) {
            std::string trim = std::format("atrim=start_sample={}", take->start.value);
            if (take->end) trim += std::format(":end_sample={}", take->end->value);
            graph += std::format("[0:a:{}]{},asetpts=PTS-STARTPTS,{}[p{}];", stream_index, trim, pin, i);
        } else {
            graph += std::format("anullsrc=r={}:cl={},{},atrim=end_sample={}[p{}];", format.sample_rate, *layout, pin,
                                 std::get<Silence>(op).samples.value, i);
        }
        joined += std::format("[p{}]", i);
        i++;
    }
    graph += std::format("{}concat=n={}:v=0:a=1", joined, plan.ops().size());
    if (plan.max_output_samples()) graph += std::format(",atrim=end_sample={}", plan.max_output_samples()->value);
    return graph + "[out]";
}

Result<std::vector<std::string>> build_encode_command(const std::string &ffmpeg, const std::string &source,
                                                      int stream_index, const SourceFormat &format,
                                                      const EditPlan &plan, const Tags &tags, const std::string &out) {
    const int bits = format.out_bits();
    if (bits != 16 && bits != 20 && bits != 24) return failed(std::format("unsupported bit depth {}", bits));
    const auto graph = build_filter_graph(stream_index, format, plan);
    if (!graph) return std::unexpected(graph.error());
    std::vector<std::string> cmd = {ffmpeg, "-y", "-v", "error", "-nostdin"};
    cmd.insert(cmd.end(), strict_decode_args().begin(), strict_decode_args().end());
    cmd.insert(cmd.end(),
               {"-i", source, "-filter_complex", *graph, "-map", "[out]", "-c:a", "flac", "-compression_level", "12",
                "-max_prediction_order", "12", "-sample_fmt", format.flac_sample_fmt()});
    // For s32 input the encoder keeps the top out_bits bits (it cuts, it does
    // not round); the expected samples are cut the same way.
    if (bits != 16) cmd.insert(cmd.end(), {"-bits_per_raw_sample", std::to_string(bits)});
    // The source's tags are dropped; the file describes itself with ours only.
    cmd.insert(cmd.end(), {"-map_metadata", "-1", "-fflags", "+bitexact"});
    for (const auto &[key, value] : tags) cmd.insert(cmd.end(), {"-metadata", key + "=" + value});
    cmd.push_back(out); // a file that can be sought in, so the sample total and MD5 get written
    return cmd;
}

Result<bool> encode(const std::string &source, int stream_index, const SourceFormat &format, const EditPlan &plan,
                    const Tags &tags, const std::string &out, const FlacTools &tools) {
    const auto cmd = build_encode_command(tools.ffmpeg, source, stream_index, format, plan, tags, out);
    if (!cmd) return std::unexpected(cmd.error());
    const auto ran = media::run_tool(*cmd, tools.log, tools.cancel);
    if (!ran) {
        if (ran.error().code == Msg::ToolCancelled) return std::unexpected(ran.error());
        return false;
    }
    std::error_code ec;
    return std::filesystem::is_regular_file(out, ec) && std::filesystem::file_size(out, ec) > 0;
}

} // namespace vsg::audio
