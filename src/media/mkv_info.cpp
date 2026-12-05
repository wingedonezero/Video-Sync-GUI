#include "media/mkv_info.h"

#include <json.hpp>

#include "base/log.h"
#include "base/pytext.h"

namespace vsg::media {

namespace {

using nlohmann::json;

std::string text_or(const json &object, const char *key, std::string fallback) {
    auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : fallback;
}

std::optional<int64_t> whole(const json &object, const char *key) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_number_integer()) return std::nullopt;
    return it->get<int64_t>();
}

bool flag(const json &object, const char *key) {
    auto it = object.find(key);
    return it != object.end() && it->is_boolean() && it->get<bool>();
}

} // namespace

Result<MkvInfo> parse_mkv_info(std::string_view json_text) {
    // The Python app's message for output that is not JSON, kept word for word.
    static const char *const kInvalid = "[ERROR] Failed to parse mkvmerge -J JSON output.";
    const json root = json::parse(json_text, nullptr, /*allow_exceptions=*/false);
    if (root.is_discarded() || !root.is_object()) return fail(Msg::MkvInfoInvalid, kInvalid);

    MkvInfo info;
    info.file_name = text_or(root, "file_name", "");
    if (auto container = root.find("container"); container != root.end() && container->is_object())
        info.container_type = text_or(*container, "type", "");

    if (auto tracks = root.find("tracks"); tracks != root.end()) {
        if (!tracks->is_array()) return fail(Msg::MkvInfoInvalid, kInvalid);
        info.has_tracks = true;
        for (const json &entry : *tracks) {
            if (!entry.is_object() || !entry.contains("id") || !entry["id"].is_number_integer() ||
                !entry.contains("type") || !entry["type"].is_string())
                return fail(Msg::MkvInfoInvalid, "mkvmerge -J: a track without its id or type");
            MkvTrack track;
            track.id = entry["id"].get<int64_t>();
            track.type = entry["type"].get<std::string>();
            track.codec = text_or(entry, "codec", "");
            static const json kNoProperties = json::object();
            auto found = entry.find("properties");
            const json &props = found != entry.end() && found->is_object() ? *found : kNoProperties;
            track.codec_id = text_or(props, "codec_id", "");
            track.has_codec_id = props.contains("codec_id") && props["codec_id"].is_string();
            if (auto layout = props.find("channel_layout"); layout != props.end() && layout->is_string())
                track.channel_layout = layout->get<std::string>();
            track.language = text_or(props, "language", "und");
            track.track_name = text_or(props, "track_name", "");
            track.default_track = flag(props, "default_track");
            track.forced_track = flag(props, "forced_track");
            track.audio_channels = whole(props, "audio_channels");
            track.audio_sampling_frequency = whole(props, "audio_sampling_frequency");
            track.audio_bits_per_sample = whole(props, "audio_bits_per_sample");
            track.bit_depth = whole(props, "bit_depth");

            auto minimum = props.find("minimum_timestamp");
            if (minimum != props.end() && minimum->is_number()) {
                if (minimum->is_number_integer()) track.minimum_timestamp = Ns(minimum->get<int64_t>());
                // Only audio and video carry a meaningful container delay. The
                // Python app: round(minimum_timestamp / 1_000_000), a true
                // division then round(); the same two steps here.
                const double ns = minimum->get<double>();
                if ((track.type == "audio" || track.type == "video") && ns != 0)
                    track.container_delay = Ms(py::round_half_even(ns / 1'000'000.0));
            }
            info.tracks.push_back(std::move(track));
        }
    }

    if (auto attachments = root.find("attachments"); attachments != root.end() && attachments->is_array()) {
        for (const json &entry : *attachments) {
            if (!entry.is_object()) continue;
            MkvAttachment attachment;
            attachment.id = whole(entry, "id").value_or(0);
            attachment.file_name = text_or(entry, "file_name", "");
            attachment.content_type = text_or(entry, "content_type", "");
            attachment.size = whole(entry, "size").value_or(0);
            info.attachments.push_back(std::move(attachment));
        }
    }
    return info;
}

Result<MkvInfo> read_mkv_info(const std::string &mkvmerge, const std::string &file, const ToolLogOptions &log,
                              const std::atomic<bool> *cancel) {
    auto output = run_tool({mkvmerge, "-J", file}, log, cancel);
    if (!output) return std::unexpected(output.error());
    if (output->empty()) return fail(Msg::MkvInfoUnreadable, std::format("mkvmerge -J printed nothing for {}", file));
    auto info = parse_mkv_info(*output);
    if (!info) log_error(info.error());
    return info;
}

} // namespace vsg::media
