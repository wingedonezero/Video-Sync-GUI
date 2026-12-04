#include "audio/route.h"

#include <format>

#include <json.hpp>

#include "base/pytext.h"

namespace vsg::audio {

namespace {

using nlohmann::json;

constexpr int64_t kFlacMaxChannels = 8;

// mkvmerge codec ids whose decode gives the samples back exactly. An
// A_MS/ACM track is taken out as WAV, so it is plain PCM by the time it is
// looked at.
constexpr std::string_view kLossless[] = {"A_PCM", "A_MS/ACM", "A_TRUEHD", "A_MLP", "A_DTS", "A_FLAC"};

// Python's truth of a JSON value: false for null, false, 0, "", [] and {}.
bool truthy(const json &v) {
    if (v.is_null()) return false;
    if (v.is_boolean()) return v.get<bool>();
    if (v.is_number()) return v.get<double>() != 0;
    if (v.is_string()) return !v.get_ref<const std::string &>().empty();
    return !v.empty();
}

// int(value or 0), and 0 where Python's int() raises (ffprobe writes "N/A"
// for a value it has not).
int64_t int_or_zero(const json &stream, const char *key) {
    const auto found = stream.find(key);
    if (found == stream.end() || !truthy(*found)) return 0;
    if (found->is_boolean()) return 1;
    if (found->is_number_integer()) return found->get<int64_t>();
    if (found->is_number_float()) return static_cast<int64_t>(found->get<double>()); // towards zero, as int() does
    if (found->is_string()) return py::to_int(found->get_ref<const std::string &>()).value_or(0);
    return 0;
}

// str(value or "").
std::string text_or_empty(const json &stream, const char *key) {
    const auto found = stream.find(key);
    if (found == stream.end() || !truthy(*found)) return {};
    return found->is_string() ? found->get<std::string>() : found->dump();
}

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

// One track as the Python check holds it: ('audio', 'AC-3', 2, 48000).
std::string track_repr(const media::MkvTrack &track) {
    const auto number = [](const std::optional<int64_t> &value) {
        return value ? std::to_string(*value) : std::string("None");
    };
    return std::format("({}, {}, {}, {})", py::repr_str(track.type), py::repr_str(track.codec),
                       number(track.audio_channels), number(track.audio_sampling_frequency));
}

std::string tracks_repr(const media::MkvInfo *info) {
    std::string out = "[";
    if (info)
        for (size_t i = 0; i < info->tracks.size(); ++i) out += (i ? ", " : "") + track_repr(info->tracks[i]);
    return out + "]";
}

} // namespace

std::string track_label(std::string_view source, int64_t id, bool preserved) {
    std::string label = std::format("{} audio track {}", source, id);
    return preserved ? label + " (preserved original)" : label;
}

std::optional<StreamFacts> first_stream_facts(std::string_view ffprobe_json) {
    const json parsed = json::parse(ffprobe_json, nullptr, false);
    if (!parsed.is_object()) return std::nullopt;
    const auto streams = parsed.find("streams");
    if (streams == parsed.end() || !streams->is_array() || streams->empty() || !(*streams)[0].is_object())
        return std::nullopt;
    const json &stream = (*streams)[0];
    StreamFacts facts;
    facts.codec_name = text_or_empty(stream, "codec_name");
    facts.profile = text_or_empty(stream, "profile");
    facts.channels = int_or_zero(stream, "channels");
    facts.sample_rate = int_or_zero(stream, "sample_rate");
    // the raw bits win over the container's
    for (const char *key : {"bits_per_raw_sample", "bits_per_sample"})
        if (const int64_t bits = int_or_zero(stream, key); bits > 0) {
            facts.bits = static_cast<int>(bits);
            break;
        }
    return facts;
}

std::optional<std::string> flac_skip_reason(std::string_view codec_id, const StreamFacts *stream) {
    const std::string cid = py::upper_ascii(codec_id);
    bool lossless = false;
    for (std::string_view prefix : kLossless) lossless = lossless || contains(cid, prefix);
    if (!lossless) return std::format("codec {} is not lossless", codec_id.empty() ? "unknown" : codec_id);
    if (!stream) return "ffprobe could not read the extracted track";

    const std::string &profile = stream->profile;
    if (contains(py::lower_ascii(profile), "atmos")) return std::format("object-based audio ({})", profile);
    if (stream->channels > kFlacMaxChannels)
        return std::format("{} channels exceed FLAC's limit of {}", stream->channels, kFlacMaxChannels);

    if (contains(cid, "A_DTS")) {
        const std::string upper = py::upper_ascii(profile);
        if (contains(upper, "DTS:X")) return std::format("object-based audio ({})", profile);
        if (!upper.starts_with("DTS-HD MA"))
            return std::format("DTS profile '{}' is not lossless (DTS-HD MA required)",
                               profile.empty() ? "unknown" : profile);
    }

    const std::string &codec_name = stream->codec_name;
    if (contains(cid, "A_PCM") || contains(cid, "A_MS/ACM")) {
        if (!codec_name.starts_with("pcm_"))
            return std::format("expected PCM data, found '{}'", codec_name.empty() ? "unknown" : codec_name);
        if (codec_name.starts_with("pcm_f") || codec_name.starts_with("pcm_lxf"))
            return std::format("floating-point PCM ({}) cannot be stored in FLAC", codec_name);
    }

    if (!stream->bits || (*stream->bits != 16 && *stream->bits != 20 && *stream->bits != 24))
        return std::format("{}-bit audio is not supported (16/20/24-bit only)",
                           stream->bits ? std::to_string(*stream->bits) : "unknown");
    return std::nullopt;
}

double source1_audio_offset_ms(const media::MkvInfo &info, int64_t audio_track_id) {
    const media::MkvTrack *video = nullptr, *audio = nullptr;
    for (const media::MkvTrack &track : info.tracks) {
        if (!video && track.type == "video") video = &track;
        if (!audio && track.type == "audio" && track.id == audio_track_id) audio = &track;
    }
    if (!audio) return 0.0;
    const int64_t apart = audio->minimum_timestamp.value - (video ? video->minimum_timestamp.value : 0);
    return static_cast<double>(apart) / 1'000'000;
}

Result<double> output_video_end_ms(std::span<const double> times, double video_delay_ms) {
    if (times.size() < 2) return fail(Msg::AudioValueInvalid, "need at least two video frames");
    const double last = times[times.size() - 1];
    const double last_interval = last - times[times.size() - 2];
    return last - times[0] + last_interval + video_delay_ms;
}

namespace {

// The source whose delay a track takes: its own, or for a track from outside
// the one it is synced to (none: no delay).
std::optional<std::string> delay_source(std::string_view source, const std::optional<std::string> &sync_to) {
    if (source == "External") return sync_to;
    return std::string(source);
}

} // namespace

double exact_delay_ms(const JobDelays &delays, std::string_view source, const std::optional<std::string> &sync_to,
                      double source1_offset_ms) {
    const double shift = static_cast<double>(delays.global_shift.value);
    // Source 1's pictures only get the whole-millisecond global shift, so its
    // audio follows where the pictures really are: its exact offset, and that
    // shift.
    if (source == "Source 1") return source1_offset_ms + shift;
    const auto key = delay_source(source, sync_to);
    if (!key) return 0.0;
    // The unrounded delay carries the unrounded global shift, but the
    // pictures are moved by the whole-millisecond one: one for the other.
    if (const auto raw = delays.raw_source.find(*key); raw != delays.raw_source.end())
        return raw->second - delays.raw_global_shift_ms + shift;
    const auto whole = delays.source.find(*key);
    return whole == delays.source.end() ? 0.0 : static_cast<double>(whole->second.value);
}

Ms mkvmerge_delay(const JobDelays &delays, std::string_view source, const std::optional<std::string> &sync_to,
                  double container_delay_ms) {
    if (source == "Source 1") return Ms(py::round_half_even(container_delay_ms) + delays.global_shift.value);
    const auto key = delay_source(source, sync_to);
    const auto whole = delays.source.find(key.value_or(""));
    return whole == delays.source.end() ? Ms(0) : whole->second;
}

std::optional<std::string> cut_read_problem(const media::MkvInfo *extraction, const media::MkvInfo *cut) {
    const std::string before = tracks_repr(extraction), after = tracks_repr(cut);
    if (cut && cut->tracks.size() == 1 && after == before) return std::nullopt;
    return std::format("mkvmerge reads the cut file as {}, the extraction as {}", after == "[]" ? "nothing" : after,
                       before);
}

} // namespace vsg::audio
