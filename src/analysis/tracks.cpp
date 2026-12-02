#include "analysis/tracks.h"

#include <format>

#include "base/pytext.h"

namespace vsg::analysis {

namespace {

constexpr std::pair<std::string_view, std::string_view> kLang2To3[] = {
    {"en", "eng"}, {"ja", "jpn"}, {"jp", "jpn"}, {"zh", "zho"}, {"cn", "zho"}, {"es", "spa"}, {"de", "deu"},
    {"fr", "fra"}, {"it", "ita"}, {"pt", "por"}, {"ru", "rus"}, {"ko", "kor"}, {"ar", "ara"}, {"tr", "tur"},
    {"pl", "pol"}, {"nl", "nld"}, {"sv", "swe"}, {"no", "nor"}, {"fi", "fin"}, {"da", "dan"}, {"cs", "ces"},
    {"sk", "slk"}, {"sl", "slv"}, {"hu", "hun"}, {"el", "ell"}, {"he", "heb"}, {"id", "ind"}, {"vi", "vie"},
    {"th", "tha"}, {"hi", "hin"}, {"ur", "urd"}, {"fa", "fas"}, {"uk", "ukr"}, {"ro", "ron"}, {"bg", "bul"},
    {"sr", "srp"}, {"hr", "hrv"}, {"ms", "msa"}, {"bn", "ben"}, {"ta", "tam"}, {"te", "tel"},
};

// The order matters for the names found by their start (A_AC3 before A_EAC3 never clash; A_PCM takes A_PCM/INT/LIT).
constexpr std::pair<std::string_view, std::string_view> kCodecNames[] = {
    {"A_FLAC", "FLAC"},     {"A_AAC", "AAC"},   {"A_AC3", "AC3"},       {"A_EAC3", "E-AC3"}, {"A_DTS", "DTS"},
    {"A_TRUEHD", "TrueHD"}, {"A_OPUS", "Opus"}, {"A_VORBIS", "Vorbis"}, {"A_PCM", "PCM"},    {"A_MP3", "MP3"},
};

// A track's language as the comparisons use it: trimmed, lower case.
std::string lang_key(std::string_view text) {
    return py::lower_ascii(py::strip(text));
}

std::string codec_id_of(const media::MkvTrack &track) {
    return track.has_codec_id ? track.codec_id : "unknown";
}

std::string codec_name_of(const std::string &codec_id) {
    for (const auto &[id, name] : kCodecNames)
        if (codec_id == id) return std::string(name);
    for (const auto &[id, name] : kCodecNames)
        if (codec_id.starts_with(id)) return std::string(name);
    std::string out = codec_id; // the id without every "A_" in it
    for (size_t at; (at = out.find("A_")) != std::string::npos;) out.erase(at, 2);
    return out;
}

Note info(std::string text) {
    return {LogLevel::Info, Msg::None, std::move(text)};
}
Note warn(Msg code, std::string text) {
    return {LogLevel::Warning, code, std::move(text)};
}

double ms(Ms value) {
    return static_cast<double>(value.value);
}

} // namespace

std::optional<std::string> normalize_lang(std::string_view lang) {
    const std::string s = lang_key(lang);
    if (s.empty() || s == "und") return std::nullopt;
    if (s.size() == 2)
        for (const auto &[two, three] : kLang2To3)
            if (s == two) return std::string(three);
    return s;
}

std::optional<std::pair<size_t, int64_t>> audio_stream_for(const media::MkvInfo &info, std::string_view lang) {
    std::vector<const media::MkvTrack *> audio;
    for (const media::MkvTrack &track : info.tracks)
        if (track.type == "audio") audio.push_back(&track);
    if (audio.empty()) return std::nullopt;
    if (!lang.empty())
        for (size_t i = 0; i < audio.size(); i++)
            if (lang_key(audio[i]->language) == lang) return std::pair{i, audio[i]->id};
    return std::pair{size_t{0}, audio[0]->id};
}

std::string format_track_details(const media::MkvTrack &track, size_t index) {
    const int64_t channels = track.audio_channels.value_or(2);
    std::string channel_text;
    switch (channels) {
    case 1: channel_text = "Mono"; break;
    case 2: channel_text = "2.0"; break;
    case 6: channel_text = "5.1"; break;
    case 8: channel_text = "7.1"; break;
    default: channel_text = std::format("{}ch", channels);
    }
    std::string out =
        std::format("Track {}: {}, {} {}", index, track.language, codec_name_of(codec_id_of(track)), channel_text);
    if (!track.track_name.empty()) out += std::format(", '{}'", track.track_name);
    return out;
}

TrackChoice select_audio_track(const std::vector<media::MkvTrack> &audio_tracks, std::string_view language,
                               std::optional<int64_t> explicit_index, std::string_view source_label) {
    TrackChoice out;
    if (audio_tracks.empty()) {
        out.log.push_back(
            warn(Msg::AnalysisNoAudioTrack, std::format("[WARN] No audio tracks found in {}.", source_label)));
        return out;
    }
    std::optional<size_t> selected;
    std::string reason = "first";
    if (explicit_index) {
        if (*explicit_index >= 0 && *explicit_index < static_cast<int64_t>(audio_tracks.size())) {
            selected = static_cast<size_t>(*explicit_index);
            reason = "explicit";
            out.log.push_back(info(std::format("[{}] Selected (explicit): {}", source_label,
                                               format_track_details(audio_tracks[*selected], *selected))));
        } else {
            out.log.push_back(
                warn(Msg::AnalysisTrackIndexInvalid,
                     std::format("[WARN] Invalid track index {}, falling back to first track", *explicit_index)));
            selected = 0;
            out.log.push_back(info(
                std::format("[{}] Selected (fallback): {}", source_label, format_track_details(audio_tracks[0], 0))));
        }
    } else if (!language.empty()) {
        for (size_t idx = 0; idx < audio_tracks.size(); idx++)
            if (lang_key(audio_tracks[idx].language) == lang_key(language)) {
                selected = idx;
                reason = "language";
                out.log.push_back(info(std::format("[{}] Selected (lang={}): {}", source_label, language,
                                                   format_track_details(audio_tracks[idx], idx))));
                break;
            }
    }
    if (!selected) {
        selected = 0;
        reason = "first";
        out.log.push_back(info(
            std::format("[{}] Selected (first track): {}", source_label, format_track_details(audio_tracks[0], 0))));
    }
    const media::MkvTrack &track = audio_tracks[*selected];
    out.track = TrackSelection{track.id,
                               *selected,
                               reason,
                               track.language,
                               codec_name_of(codec_id_of(track)),
                               track.audio_channels.value_or(2),
                               format_track_details(track, *selected)};
    return out;
}

Ms ContainerDelayInfo::audio_delay(int64_t track_id) const {
    for (const auto &[id, delay] : audio_delays)
        if (id == track_id) return delay;
    return Ms(0);
}

ContainerDelays container_delay_info(const media::MkvInfo &file, std::string_view source_label) {
    ContainerDelays out;
    const std::string label = source_label.empty() ? std::string() : std::string(source_label) + " ";
    for (const media::MkvTrack &track : file.tracks)
        if (track.container_delay.value != 0 && (track.type == "video" || track.type == "audio"))
            out.log.push_back(info(std::format("[Container Delay] {}{} track {} has container delay: {:+.1f}ms", label,
                                               py::capitalize_ascii(track.type), track.id, ms(track.container_delay))));
    // The first video track defines the timeline.
    for (const media::MkvTrack &track : file.tracks)
        if (track.type == "video") {
            out.info.video_delay = track.container_delay;
            out.info.has_video = true;
            break;
        }
    for (const media::MkvTrack &track : file.tracks)
        if (track.type == "audio") {
            // a track id listed twice keeps its first place and its last delay, as a Python dict does
            bool seen = false;
            for (auto &[id, delay] : out.info.audio_delays)
                if (id == track.id) {
                    delay = track.container_delay - out.info.video_delay;
                    seen = true;
                }
            if (!seen) out.info.audio_delays.emplace_back(track.id, track.container_delay - out.info.video_delay);
        }
    return out;
}

DelayChain calculate_delay_chain(Ms correlation_delay, double correlation_delay_raw, Ms container_delay,
                                 std::string_view source_key) {
    DelayChain out;
    out.final_delay = correlation_delay + container_delay;
    out.final_raw_ms = correlation_delay_raw + ms(container_delay);
    out.log.push_back(info(std::format("[Delay Calculation] {} delay chain:", source_key)));
    out.log.push_back(info(std::format("[Delay Calculation]   Correlation delay: {:+.6f}ms (raw) → {:+d}ms (rounded)",
                                       correlation_delay_raw, correlation_delay.value)));
    if (container_delay.value != 0) {
        out.log.push_back(
            info(std::format("[Delay Calculation]   + Container delay:  {:+.6f}ms", ms(container_delay))));
        out.log.push_back(
            info(std::format("[Delay Calculation]   = Final delay:      {:+.6f}ms (raw) → {:+d}ms (rounded)",
                             out.final_raw_ms, out.final_delay.value)));
    }
    return out;
}

TrackDelay find_actual_correlation_track_delay(const ContainerDelayInfo &container, const media::MkvInfo *info_in,
                                               std::optional<int64_t> correlation_ref_track, std::string_view ref_lang,
                                               Ms default_delay) {
    TrackDelay out{default_delay, {}};
    if (!info_in) return out;
    std::vector<const media::MkvTrack *> audio;
    for (const media::MkvTrack &track : info_in->tracks)
        if (track.type == "audio") audio.push_back(&track);

    if (correlation_ref_track && *correlation_ref_track >= 0 &&
        *correlation_ref_track < static_cast<int64_t>(audio.size())) {
        const int64_t id = audio[static_cast<size_t>(*correlation_ref_track)]->id;
        const Ms delay = container.audio_delay(id);
        if (delay != default_delay) {
            out.log.push_back(
                info(std::format("[Container Delay Override] Using Source 1 audio index {} (track ID {}) delay: "
                                 "{:+.3f}ms (global reference was {:+.3f}ms)",
                                 *correlation_ref_track, id, ms(delay), ms(default_delay))));
            out.delay = delay;
        }
    } else if (!ref_lang.empty()) {
        for (size_t i = 0; i < audio.size(); i++)
            if (lang_key(audio[i]->language) == lang_key(ref_lang)) {
                const Ms delay = container.audio_delay(audio[i]->id);
                if (delay != default_delay) {
                    out.log.push_back(info(std::format(
                        "[Container Delay Override] Using Source 1 audio index {} (track ID {}, lang={}) delay: "
                        "{:+.3f}ms (global reference was {:+.3f}ms)",
                        i, audio[i]->id, ref_lang, ms(delay), ms(default_delay))));
                    out.delay = delay;
                }
                break; // only the first track in that language is looked at
            }
    }
    return out;
}

} // namespace vsg::analysis
