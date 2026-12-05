#include "media/track_list.h"

#include <algorithm>
#include <map>

#include <sys/stat.h>

#include <json.hpp>

#include "base/log.h"
#include "base/pytext.h"

namespace vsg::media {

namespace {

using nlohmann::json;

std::optional<std::string> text(const json &object, const char *key) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_string()) return std::nullopt;
    return it->get<std::string>();
}

std::optional<int64_t> whole(const json &object, const char *key) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_number_integer()) return std::nullopt;
    return it->get<int64_t>();
}

// The readable name of a Matroska codec id, where the app has one.
const std::map<std::string, std::string, std::less<>> &codec_names() {
    static const std::map<std::string, std::string, std::less<>> names = {
        {"V_MPEGH/ISO/HEVC", "HEVC/H.265"},
        {"V_MPEG4/ISO/AVC", "AVC/H.264"},
        {"V_MPEG1", "MPEG-1"},
        {"V_MPEG2", "MPEG-2"},
        {"V_VP9", "VP9"},
        {"V_AV1", "AV1"},
        {"A_AC3", "AC-3"},
        {"A_EAC3", "E-AC3 / DD+"},
        {"A_DTS", "DTS"},
        {"A_TRUEHD", "TrueHD"},
        {"A_FLAC", "FLAC"},
        {"A_AAC", "AAC"},
        {"A_OPUS", "Opus"},
        {"A_VORBIS", "Vorbis"},
        {"A_PCM/INT/LIT", "PCM"},
        {"A_MS/ACM", "MS-ACM"},
        {"S_HDMV/PGS", "PGS"},
        {"S_TEXT/UTF8", "SRT"},
        {"S_TEXT/ASS", "ASS"},
        {"S_TEXT/SSA", "SSA"},
        {"S_VOBSUB", "VobSub"},
    };
    return names;
}

bool contains(const std::optional<std::string> &value, std::string_view part) {
    return value && value->find(part) != std::string::npos;
}

// ffprobe's PCM codec name ("pcm_s24le") in words ("Signed Little Endian").
// Only the start of the name has to fit: "pcm_s16le_planar" reads as "pcm_s16le".
std::optional<std::string> pcm_in_words(const std::string &name) {
    // pcm_ then one of s/u/f, then digits (at least one), then optionally be or le
    if (!name.starts_with("pcm_") || name.size() < 6) return std::nullopt;
    const char kind = name[4];
    if (kind != 's' && kind != 'u' && kind != 'f') return std::nullopt;
    size_t i = 5;
    while (i < name.size() && name[i] >= '0' && name[i] <= '9') i++;
    if (i == 5) return std::nullopt;
    std::string out = kind == 's' ? "Signed" : kind == 'u' ? "Unsigned" : "Floating Point";
    const std::string_view rest = std::string_view(name).substr(i);
    if (rest.starts_with("le")) out += " Little Endian";
    if (rest.starts_with("be")) out += " Big Endian";
    return out;
}

// A whole number with a comma between each three digits (Python's "{:,}").
std::string with_thousands(int64_t value) {
    std::string digits = std::to_string(value < 0 ? -value : value), out;
    for (size_t i = 0; i < digits.size(); i++) {
        if (i && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return (value < 0 ? "-" : "") + out;
}

// Python's floor division by 1000.
int64_t floor_thousands(int64_t value) {
    return value >= 0 ? value / 1000 : -((-value + 999) / 1000);
}

void video_details(const FfprobeStream &d, std::vector<std::string> &out) {
    if (d.width && d.height && *d.width != 0 && *d.height != 0)
        out.push_back(std::format("{}x{}", *d.width, *d.height));

    // "24000/1001" as frames per second. Anything that is not two whole
    // numbers with a non-zero second one is left out.
    if (d.r_frame_rate && *d.r_frame_rate != "0/1") {
        const size_t slash = d.r_frame_rate->find('/');
        if (slash != std::string::npos && d.r_frame_rate->find('/', slash + 1) == std::string::npos) {
            const auto num = py::to_int(std::string_view(*d.r_frame_rate).substr(0, slash));
            const auto den = py::to_int(std::string_view(*d.r_frame_rate).substr(slash + 1));
            if (num && den && *den != 0)
                out.push_back(std::format("{:.3f} fps", static_cast<double>(*num) / static_cast<double>(*den)));
        }
    }
    if (d.bit_rate && !d.bit_rate->empty()) {
        if (const auto bits = py::to_int(*d.bit_rate))
            out.push_back(std::format("{:.1f} Mb/s", static_cast<double>(*bits) / 1'000'000.0));
    }
    if (d.profile) {
        std::string profile = *d.profile;
        if (d.level && *d.level >= 0) {
            // The level as each codec counts it: HEVC in thirtieths (153 is 5.1), AV1 as a place in its list
            // (13 is 5.1), the others in tenths (41 is 4.1; a single digit as it is). A level ffprobe does not
            // know (below 0) is not shown. (The Python app shows the number's first two digits whatever the
            // codec: HEVC's 5.1 as "L1.5", an unknown level as "L-.9". Fixed here, the plan.)
            const int64_t level = *d.level;
            const std::string codec = d.codec_name.value_or("");
            if (codec == "hevc")
                profile += std::format("@L{}.{}", level / 30, (level % 30) / 3);
            else if (codec == "av1")
                profile += std::format("@L{}.{}", 2 + level / 4, level % 4);
            else if (level >= 10)
                profile += std::format("@L{}.{}", level / 10, level % 10);
            else
                profile += std::format("@L{}", level);
        }
        out.push_back(std::move(profile));
    }
    if (d.color_transfer == "smpte2084") out.emplace_back("HDR");
    if (d.color_transfer == "arib-std-b67") out.emplace_back("HLG");
    if (std::find(d.side_data_types.begin(), d.side_data_types.end(), "DOVI configuration record") !=
        d.side_data_types.end())
        out.emplace_back("Dolby Vision");
}

} // namespace

Result<std::vector<FfprobeStream>> parse_ffprobe_streams(std::string_view json_text) {
    json root = json::parse(json_text, nullptr, /*allow_exceptions=*/false);
    if (root.is_discarded()) {
        // What a tool prints as a complaint comes in the same text as its answer. A file ffprobe complains
        // about (an attached picture that is no valid JPEG) still gets its answer read: the part from the
        // first line that begins with "{" to the last "}". (The Python app then reads nothing and lists the
        // file's tracks without their details: fixed here, the plan.)
        const size_t start = json_text.starts_with("{") ? 0 : json_text.find("\n{");
        const size_t end = json_text.rfind('}');
        if (start != std::string_view::npos && end != std::string_view::npos) {
            const size_t from = start == 0 ? 0 : start + 1;
            if (end >= from)
                root = json::parse(json_text.substr(from, end + 1 - from), nullptr, /*allow_exceptions=*/false);
        }
    }
    if (root.is_discarded() || !root.is_object())
        return fail(Msg::MediaNoStreamInfo, "[WARN] Failed to parse ffprobe JSON output.");
    std::vector<FfprobeStream> streams;
    auto found = root.find("streams");
    if (found == root.end() || !found->is_array()) return streams;
    for (const json &entry : *found) {
        if (!entry.is_object()) continue;
        FfprobeStream s;
        s.index = whole(entry, "index").value_or(0);
        s.codec_type = text(entry, "codec_type").value_or("");
        s.codec_name = text(entry, "codec_name");
        s.codec_long_name = text(entry, "codec_long_name");
        s.profile = text(entry, "profile");
        s.level = whole(entry, "level");
        s.width = whole(entry, "width");
        s.height = whole(entry, "height");
        s.r_frame_rate = text(entry, "r_frame_rate");
        s.bit_rate = text(entry, "bit_rate");
        s.color_transfer = text(entry, "color_transfer");
        s.display_aspect_ratio = text(entry, "display_aspect_ratio");
        s.sample_aspect_ratio = text(entry, "sample_aspect_ratio");
        if (auto side = entry.find("side_data_list"); side != entry.end() && side->is_array())
            for (const json &item : *side)
                if (item.is_object())
                    if (auto type = text(item, "side_data_type")) s.side_data_types.push_back(*type);
        streams.push_back(std::move(s));
    }
    return streams;
}

std::string describe_track(const MkvTrack &track, const FfprobeStream *details) {
    static const FfprobeStream kNone;
    const FfprobeStream &d = details ? *details : kNone;

    // The codec's name: a few are told apart by what ffprobe found, the rest
    // come from the codec id.
    std::string codec;
    auto known = codec_names().find(track.codec_id);
    if (contains(d.profile, "DTS-HD MA"))
        codec = "DTS-HD MA";
    else if (contains(d.profile, "DTS-HD HRA"))
        codec = "DTS-HD HRA";
    else if (contains(d.codec_long_name, "Atmos"))
        codec = "TrueHD / Atmos";
    else if (track.codec_id.starts_with("V_MPEG") && known == codec_names().end())
        codec = "MPEG";
    else
        codec = known != codec_names().end() ? known->second : track.codec_id;

    std::string base = std::format("{} ({})", codec, track.language);
    if (!track.track_name.empty()) base += std::format(" '{}'", track.track_name);

    std::vector<std::string> parts;
    if (track.type == "video") {
        video_details(d, parts);
    } else if (track.type == "audio") {
        if (d.bit_rate && !d.bit_rate->empty()) {
            if (const auto bits = py::to_int(*d.bit_rate))
                parts.push_back(std::format("{} kb/s", with_thousands(floor_thousands(*bits))));
        }
        if (track.audio_sampling_frequency && *track.audio_sampling_frequency != 0)
            parts.push_back(std::format("{} Hz", *track.audio_sampling_frequency));
        if (track.audio_bits_per_sample && *track.audio_bits_per_sample != 0)
            parts.push_back(std::format("{}-bit", *track.audio_bits_per_sample));
        if (track.audio_channels && *track.audio_channels != 0)
            parts.push_back(std::format("{} ch", *track.audio_channels));

        // A layout the file names itself, else the usual name for the channel count.
        if (track.channel_layout) {
            if (!track.channel_layout->empty()) parts.push_back(*track.channel_layout);
        } else if (track.audio_channels) {
            switch (*track.audio_channels) {
            case 1: parts.emplace_back("Mono"); break;
            case 2: parts.emplace_back("Stereo"); break;
            case 6: parts.emplace_back("5.1"); break;
            case 8: parts.emplace_back("7.1"); break;
            default: break;
            }
        }
        if (codec == "PCM" && d.codec_name && !d.codec_name->empty())
            if (const auto words = pcm_in_words(*d.codec_name)) base += std::format(" ({})", *words);
    }

    if (parts.empty()) return base;
    std::string joined;
    for (size_t i = 0; i < parts.size(); i++) joined += (i ? ", " : "") + parts[i];
    return base + " | " + joined;
}

std::vector<ListedTrack> list_tracks(const std::string &source, const std::string &path, const TrackListTools &tools,
                                     const ToolLogOptions &log, const std::atomic<bool> *cancel) {
    std::vector<ListedTrack> out;
    struct stat st{};
    if (path.empty() || ::stat(path.c_str(), &st) != 0) return out;

    auto info = read_mkv_info(tools.mkvmerge, path, log, cancel);
    if (!info || !info->has_tracks) return out;

    // ffprobe's streams, by type, in file order.
    std::map<std::string, std::vector<FfprobeStream>, std::less<>> by_type;
    if (auto printed = run_tool({tools.ffprobe, "-v", "error", "-show_streams", "-of", "json", path}, log, cancel);
        printed && !printed->empty()) {
        if (auto streams = parse_ffprobe_streams(*printed)) {
            std::stable_sort(streams->begin(), streams->end(),
                             [](const FfprobeStream &a, const FfprobeStream &b) { return a.index < b.index; });
            for (FfprobeStream &s : *streams) {
                // ffprobe says "subtitle" where mkvmerge says "subtitles"
                if (s.codec_type == "video" || s.codec_type == "audio")
                    by_type[s.codec_type].push_back(std::move(s));
                else if (s.codec_type == "subtitle")
                    by_type["subtitles"].push_back(std::move(s));
            }
        } else {
            log_text(LogLevel::Warning, "{}", streams.error().text);
        }
    }

    // The n-th video track is ffprobe's n-th video stream, and so on.
    std::map<std::string, size_t, std::less<>> seen;
    for (const MkvTrack &track : info->tracks) {
        const size_t nth = seen[track.type]++;
        const FfprobeStream *details = nullptr;
        if (auto found = by_type.find(track.type); found != by_type.end() && nth < found->second.size())
            details = &found->second[nth];

        ListedTrack listed;
        listed.source = source;
        listed.original_path = path;
        listed.id = track.id;
        listed.type = track.type;
        listed.codec_id = track.has_codec_id ? track.codec_id : "N/A";
        listed.lang = track.language;
        listed.name = track.track_name;
        if (track.type == "audio") listed.audio_channels = track.audio_channels;
        listed.description = describe_track(track, details);
        out.push_back(std::move(listed));
    }
    return out;
}

} // namespace vsg::media
