#include "media/video_properties.h"

#include <cmath>
#include <format>

#include <json.hpp>

#include "base/log.h"
#include "base/pytext.h"

namespace vsg::media {

namespace {

using nlohmann::json;

// A text field of a JSON object, or the default when the key is not there.
// Nothing when the value is not text (ffprobe writes these as text).
std::optional<std::string> text_field(const json &object, const char *key, std::optional<std::string> fallback) {
    const auto found = object.find(key);
    if (found == object.end()) return fallback;
    if (!found->is_string()) return std::nullopt;
    return found->get<std::string>();
}

std::string lower(std::string_view text) {
    return py::lower_ascii(text);
}
std::string upper(std::string_view text) {
    return py::upper_ascii(text);
}

// "a/b" split at its one slash; nothing when there are more.
std::optional<std::pair<std::string, std::string>> two_parts(const std::string &text) {
    const size_t slash = text.find('/');
    if (text.find('/', slash + 1) != std::string::npos) return std::nullopt;
    return std::pair(text.substr(0, slash), text.substr(slash + 1));
}

struct Classified {
    std::string content_type;
    std::string confidence;
};

// The Python app's _classify_content_type.
Classified classify(const VideoProperties &props, const std::optional<MediaInfoProps> &mi,
                    std::vector<std::string> &log) {
    const std::string codec = props.codec_name.value_or("");
    const bool is_mpeg2 = codec == "mpeg2video" || codec == "mpeg1video";
    if (!is_mpeg2) {
        if (props.interlaced) {
            log.push_back("[ContentType] Non-MPEG2 interlaced (H.264/HEVC interlaced encode)");
            return {"interlaced", "medium"};
        }
        log.push_back("[ContentType] Progressive encode (non-MPEG2)");
        return {"progressive", "high"};
    }
    if (mi) {
        const std::string fps_mode = mi->fps_mode.value_or(""), scan_type = mi->scan_type.value_or(""),
                          scan_order = mi->scan_order.value_or("");
        const bool vfr = upper(fps_mode) == "VFR";
        const bool pulldown = lower(scan_order).find("pulldown") != std::string::npos;
        const bool interlaced = lower(scan_type) == "interlaced";
        if (vfr && pulldown) {
            // mediainfo reads the repeat-field flags of every picture; ffprobe does not
            std::string confidence = "high";
            if (!(props.is_vfr || props.field_order == "progressive")) {
                confidence = "medium";
                log.push_back("[ContentType] NOTE: MediaInfo=VFR+Pulldown but ffprobe=interlaced – trusting MediaInfo");
            }
            log.push_back(
                std::format("[ContentType] Soft telecine detected (MediaInfo: {}, {})", fps_mode, scan_order));
            return {"soft_telecine", confidence};
        }
        if (vfr) {
            log.push_back(
                std::format("[ContentType] VFR MPEG-2 without standard pulldown (ScanOrder: {})", scan_order));
            return {"soft_telecine", "medium"};
        }
        if (interlaced) {
            std::string confidence = "high";
            if (!props.interlaced) {
                confidence = "medium";
                log.push_back("[ContentType] NOTE: MediaInfo=Interlaced but ffprobe=progressive – trusting MediaInfo");
            }
            log.push_back(std::format("[ContentType] Pure interlaced (MediaInfo: {}, {})", fps_mode, scan_type));
            return {"interlaced", confidence};
        }
        log.push_back(std::format("[ContentType] Progressive MPEG-2 (MediaInfo: {}, {})", fps_mode, scan_type));
        return {"progressive", "medium"};
    }
    log.push_back("[ContentType] WARNING: MediaInfo unavailable – using ffprobe only (less reliable for MPEG-2)");
    if (props.is_vfr) {
        log.push_back("[ContentType] Likely soft telecine (ffprobe VFR detected)");
        return {"soft_telecine", "low"};
    }
    if (props.interlaced && props.is_dvd) {
        log.push_back("[ContentType] MPEG-2 DVD interlaced (could be pure interlaced or hard telecine)");
        return {"interlaced", "low"};
    }
    if (props.interlaced) return {"interlaced", "low"};
    return {"unknown", "low"};
}

// What is left to do once a value cannot be read: the Python app stops with
// what it has so far.
struct Unreadable {
    std::string what;
};

// int(x) of a float: towards zero. Python refuses a value that is not finite.
int64_t whole(double x) {
    if (!std::isfinite(x) || std::fabs(x) >= 9.0e18) throw Unreadable{"a frame rate that is no finite number"};
    return static_cast<int64_t>(x);
}

void fill_from_ffprobe(VideoProperties &props, const json &data, const std::function<ToolAnswer()> &ask_mediainfo,
                       std::vector<std::string> &log) {
    const json &stream = data["streams"][0];
    if (!stream.is_object()) throw Unreadable{"the first stream is not an object"};
    props.detection_source = "ffprobe";

    // r_frame_rate is the stream's own rate, avg_frame_rate the container's average
    const std::optional<std::string> r_text = text_field(stream, "r_frame_rate", "24000/1001");
    if (!r_text) throw Unreadable{"r_frame_rate is not text"};
    const std::optional<std::string> avg_text = text_field(stream, "avg_frame_rate", *r_text);
    if (!avg_text) throw Unreadable{"avg_frame_rate is not text"};

    double r_fps = 23.976;
    std::pair<int64_t, int64_t> r_fraction;
    if (r_text->find('/') != std::string::npos) {
        const auto parts = two_parts(*r_text);
        const std::optional<int64_t> num = parts ? py::to_int(parts->first) : std::nullopt,
                                     den = parts ? py::to_int(parts->second) : std::nullopt;
        if (!num || !den) throw Unreadable{std::format("r_frame_rate {} is no fraction", py::repr_str(*r_text))};
        if (*den != 0) r_fps = py::int_true_divide(*num, *den);
        r_fraction = {*num, *den};
    } else {
        if (!r_text->empty()) {
            const std::optional<double> value = py::to_float(*r_text);
            if (!value) throw Unreadable{std::format("r_frame_rate {} is no number", py::repr_str(*r_text))};
            r_fps = *value;
        }
        r_fraction = {whole(r_fps * 1000), 1000};
    }
    double a_fps = r_fps;
    if (avg_text->find('/') != std::string::npos) {
        const auto parts = two_parts(*avg_text);
        const std::optional<int64_t> num = parts ? py::to_int(parts->first) : std::nullopt,
                                     den = parts ? py::to_int(parts->second) : std::nullopt;
        if (!num || !den) throw Unreadable{std::format("avg_frame_rate {} is no fraction", py::repr_str(*avg_text))};
        if (*den != 0) a_fps = py::int_true_divide(*num, *den);
    } else if (!avg_text->empty()) {
        const std::optional<double> value = py::to_float(*avg_text);
        if (!value) throw Unreadable{std::format("avg_frame_rate {} is no number", py::repr_str(*avg_text))};
        a_fps = *value;
    }

    // The two rates more than 1 % apart: a variable rate, as when soft
    // telecine's pulldown was taken out of a DVD's stream.
    const double diff_pct = r_fps > 0 ? std::fabs(r_fps - a_fps) / r_fps * 100 : 0;
    if (diff_pct > 1.0) {
        props.is_vfr = true;
        props.fps = a_fps;
        props.fps_fraction = {whole(a_fps * 1000), 1000};
        props.original_fps = r_fps;
        props.original_fps_fraction = r_fraction;
        if (std::fabs(r_fps - 23.976) < 0.1 && a_fps > 24.0 && a_fps < 25.0) props.is_soft_telecine = true;
    } else {
        props.fps = r_fps;
        props.fps_fraction = r_fraction;
    }

    for (const auto &[key, field] : {std::pair{"width", &props.width}, std::pair{"height", &props.height}}) {
        const auto found = stream.find(key);
        if (found == stream.end()) continue;
        if (!found->is_number_integer()) throw Unreadable{std::format("{} is not a whole number", key)};
        *field = found->get<int64_t>();
    }

    const std::optional<std::string> field_order = text_field(stream, "field_order", "progressive");
    if (!field_order) throw Unreadable{"field_order is not text"};
    if (*field_order == "tt" || *field_order == "tb") {
        props.interlaced = true;
        props.field_order = "tff";
        props.scan_type = "interlaced";
    } else if (*field_order == "bb" || *field_order == "bt") {
        props.interlaced = true;
        props.field_order = "bff";
        props.scan_type = "interlaced";
    } else if (*field_order == "progressive") {
        props.interlaced = false;
        props.field_order = "progressive";
        props.scan_type = "progressive";
    } else {
        props.field_order = "unknown";
    }

    // The stream's own duration, else the file's (Matroska often has only that)
    const auto seconds = [](const json &object, const char *key) -> std::optional<std::string> {
        const std::optional<std::string> text = text_field(object, key, std::string());
        if (!text) throw Unreadable{std::format("{} is not text", key)};
        return text->empty() || *text == "N/A" ? std::nullopt : text;
    };
    std::optional<std::string> duration = seconds(stream, "duration");
    if (!duration) {
        const auto format = data.find("format");
        if (format != data.end()) {
            if (!format->is_object()) throw Unreadable{"format is not an object"};
            duration = seconds(*format, "duration");
        }
    }
    if (duration) {
        const std::optional<double> value = py::to_float(*duration);
        if (!value) throw Unreadable{std::format("duration {} is no number", py::repr_str(*duration))};
        props.duration_ms = *value * 1000.0;
    }

    if (const std::optional<std::string> frames = seconds(stream, "nb_frames")) {
        const std::optional<int64_t> value = py::to_int(*frames);
        if (!value) throw Unreadable{std::format("nb_frames {} is no whole number", py::repr_str(*frames))};
        props.frame_count = *value;
    } else if (props.duration_ms > 0 && props.fps > 0) {
        props.frame_count = whole(props.duration_ms * props.fps / 1000.0);
    }

    // A DVD is MPEG-2 (rarely MPEG-1) at one of the DVD-Video sizes; the codec
    // keeps a 480p H.264 encode from being taken for one.
    props.is_sd = props.height <= 576;
    const std::optional<std::string> codec = text_field(stream, "codec_name", std::string());
    if (!codec) throw Unreadable{"codec_name is not text"};
    const bool dvd_codec = *codec == "mpeg2video" || *codec == "mpeg1video";
    const bool dvd_width = props.width == 720 || props.width == 704;
    props.is_dvd = dvd_codec && dvd_width &&
                   (props.height == 480 || props.height == 486 || props.height == 576 || props.height == 578);
    props.codec_name = *codec;

    // mediainfo, for what an MPEG-2 stream's picture headers say
    MediaInfoProps mi;
    const ToolAnswer mediainfo = ask_mediainfo();
    if (!mediainfo.found)
        log.push_back("[MediaInfo] mediainfo not found – skipping");
    else if (!mediainfo.output)
        log.push_back("[MediaInfo] WARNING: mediainfo returned non-zero");
    else
        mi = parse_mediainfo(*mediainfo.output);
    if (!mi.empty()) {
        props.detection_source = "ffprobe+mediainfo";
        props.mediainfo = mi;
        if (mi.original_fps && *mi.original_fps > 0) { // (a value that is not a number is not above 0)
            props.original_fps = *mi.original_fps;
            const double original = *mi.original_fps;
            if (std::fabs(original - 23.976) < 0.01)
                props.original_fps_fraction = {24000, 1001};
            else if (std::fabs(original - 29.970) < 0.01)
                props.original_fps_fraction = {30000, 1001};
            else if (std::fabs(original - 25.0) < 0.01)
                props.original_fps_fraction = {25, 1};
            else
                props.original_fps_fraction = {whole(original * 1000), 1000};
        }
        if (upper(mi.fps_mode.value_or("")) == "VFR") {
            props.is_vfr = true;
            if (lower(mi.scan_order.value_or("")).find("pulldown") != std::string::npos) props.is_soft_telecine = true;
        }
    }

    const Classified kind = classify(props, props.mediainfo, log);
    props.content_type = kind.content_type;
    props.detection_confidence = kind.confidence;

    if (props.is_vfr) {
        // (an original rate of 0 counts as none, as in Python)
        if (props.original_fps && *props.original_fps != 0 && props.original_fps_fraction)
            log.push_back(std::format("[VideoProps] FPS: {:.3f} (VFR avg), Original: {:.3f} ({}/{})", props.fps,
                                      *props.original_fps, props.original_fps_fraction->first,
                                      props.original_fps_fraction->second));
        else
            log.push_back(std::format("[VideoProps] FPS: {:.3f} (VFR)", props.fps));
    } else {
        log.push_back(std::format("[VideoProps] FPS: {:.3f} ({}/{})", props.fps, props.fps_fraction.first,
                                  props.fps_fraction.second));
    }
    log.push_back(std::format("[VideoProps] Resolution: {}x{}", props.width, props.height));
    log.push_back(std::format("[VideoProps] Scan: {}, Field order: {}", props.scan_type, props.field_order));
    log.push_back(std::format("[VideoProps] Duration: {:.0f}ms, Frames: ~{}", props.duration_ms, props.frame_count));
    log.push_back(std::format("[VideoProps] Content type: {}{}{} [confidence: {}]", props.content_type,
                              props.is_dvd ? " (DVD)" : "", props.is_sd && !props.is_dvd ? " (SD)" : "",
                              kind.confidence));
    log.push_back(std::format("[VideoProps] Detection source: {}", props.detection_source));
}

} // namespace

std::vector<std::string> video_properties_command(const std::string &ffprobe, const std::string &video) {
    return {ffprobe,
            "-v",
            "quiet",
            "-select_streams",
            "v:0",
            "-show_entries",
            "stream=r_frame_rate,avg_frame_rate,field_order,nb_frames,duration,codec_name,width,height",
            "-show_entries",
            "format=duration",
            "-show_entries",
            "stream_side_data=",
            "-of",
            "json",
            video};
}

std::vector<std::string> mediainfo_command(const std::string &mediainfo, const std::string &video) {
    // (mediainfo turns each "\n" of the template into a line end itself)
    return {mediainfo,
            "--Inform=Video;mi_fps=%FrameRate%\\nmi_fps_mode=%FrameRate_Mode%\\nmi_scan_type=%ScanType%\\nmi_scan_"
            "order=%ScanOrder%\\n"
            "mi_original_fps=%FrameRate_Original%\\nmi_codec=%Format%\\n",
            video};
}

std::vector<std::string> video_fps_command(const std::string &ffprobe, const std::string &video) {
    return {ffprobe, "-v",   "quiet", "-select_streams", "v:0", "-show_entries", "stream=r_frame_rate",
            "-of",   "json", video};
}

MediaInfoProps parse_mediainfo(std::string_view output) {
    MediaInfoProps props;
    for (const std::string &line : py::splitlines(py::strip(output))) {
        const size_t equals = line.find('=');
        if (equals == std::string::npos) continue;
        const std::string key = py::strip(std::string_view(line).substr(0, equals)),
                          value = py::strip(std::string_view(line).substr(equals + 1));
        if (value.empty()) continue;
        if (key == "mi_fps" || key == "mi_original_fps") {
            // a value that is no number leaves the field as it was
            const std::optional<double> number = py::to_float(value);
            if (!number) continue;
            (key == "mi_fps" ? props.fps : props.original_fps) = *number;
        } else if (key == "mi_fps_mode") {
            props.fps_mode = value;
        } else if (key == "mi_scan_type") {
            props.scan_type = value;
        } else if (key == "mi_scan_order") {
            props.scan_order = value;
        } else if (key == "mi_codec") {
            props.codec = value;
        }
        props.any = true;
    }
    return props;
}

VideoProperties video_properties(std::string_view name, const ToolAnswer &ffprobe,
                                 const std::function<ToolAnswer()> &mediainfo, std::vector<std::string> &log) {
    log.push_back(std::format("[VideoProps] Detecting properties for: {}", name));
    VideoProperties props;
    if (!ffprobe.output) {
        log.push_back("[VideoProps] WARNING: ffprobe failed, using defaults");
        return props;
    }
    const json data = json::parse(*ffprobe.output, nullptr, false);
    if (data.is_discarded() || !data.is_object()) {
        log.push_back("[VideoProps] WARNING: Detection failed: ffprobe's answer is not the JSON asked for");
        return props;
    }
    const auto streams = data.find("streams");
    if (streams == data.end() || !streams->is_array() || streams->empty()) {
        // (an empty list, or none; a value that is no list is not something ffprobe writes)
        log.push_back("[VideoProps] WARNING: No video streams found");
        return props;
    }
    try {
        fill_from_ffprobe(props, data, mediainfo, log);
    } catch (const Unreadable &fault) {
        log.push_back(std::format("[VideoProps] WARNING: Detection failed: {}", fault.what));
    }
    return props;
}

double video_fps(std::string_view name, const ToolAnswer &ffprobe, std::vector<std::string> &log) {
    constexpr double kFallback = 23.976;
    log.push_back(std::format("[FPS Detection] Detecting FPS from: {}", name));
    if (!ffprobe.output) {
        log.push_back("[FPS Detection] WARNING: ffprobe failed, using default 23.976 fps");
        return kFallback;
    }
    const auto failed = [&](std::string_view why) {
        log.push_back(std::format("[FPS Detection] WARNING: FPS detection failed: {}", why));
        log.push_back("[FPS Detection] Using default: 23.976 fps");
        return kFallback;
    };
    const json data = json::parse(*ffprobe.output, nullptr, false);
    if (data.is_discarded() || !data.is_object()) return failed("ffprobe's answer is not the JSON asked for");
    const auto streams = data.find("streams");
    if (streams == data.end() || !streams->is_array() || streams->empty() || !(*streams)[0].is_object())
        return failed("no video stream");
    const auto rate = (*streams)[0].find("r_frame_rate");
    if (rate == (*streams)[0].end() || !rate->is_string()) return failed("no r_frame_rate");
    const std::string text = rate->get<std::string>();
    double fps = 0;
    if (text.find('/') != std::string::npos) {
        const auto parts = two_parts(text);
        const std::optional<double> num = parts ? py::to_float(parts->first) : std::nullopt,
                                    den = parts ? py::to_float(parts->second) : std::nullopt;
        if (!num || !den || *den == 0) return failed(std::format("r_frame_rate {} is no rate", py::repr_str(text)));
        fps = *num / *den;
    } else {
        const std::optional<double> value = py::to_float(text);
        if (!value) return failed(std::format("r_frame_rate {} is no rate", py::repr_str(text)));
        fps = *value;
    }
    log.push_back(std::format("[FPS Detection] Detected FPS: {:.3f} ({})", fps, text));
    return fps;
}

std::optional<std::pair<int64_t, int64_t>> frame_clock_rate(const VideoProperties &props) {
    const std::string codec = props.codec_name.value_or("");
    if (codec == "mpeg2video" || codec == "mpeg1video") return std::nullopt;
    if (props.content_type != "progressive" || props.is_vfr) return std::nullopt;
    if (props.fps_fraction.first <= 0 || props.fps_fraction.second <= 0) return std::nullopt;
    return props.fps_fraction;
}

VideoComparison compare_video_properties(const VideoProperties &source, const VideoProperties &target,
                                         std::vector<std::string> &log) {
    const std::string rule = "[VideoProps] ─────────────────────────────────────────";
    log.push_back(rule);
    log.push_back("[VideoProps] Comparing source vs target properties...");
    VideoComparison result;
    const std::string &src_type = source.content_type, &tgt_type = target.content_type;
    result.pair_type = src_type + "+" + tgt_type;
    result.content_type_match = src_type == tgt_type;
    const double source_fps = source.fps, target_fps = target.fps;
    const auto shown = [](const VideoProperties &p) {
        return p.is_dvd ? std::string("DVD") : p.codec_name.value_or("?");
    };
    log.push_back(std::format("[VideoProps] Source: {} @ {:.3f}fps ({})", src_type, source_fps, shown(source)));
    log.push_back(std::format("[VideoProps] Target: {} @ {:.3f}fps ({})", tgt_type, target_fps, shown(target)));

    const double diff_pct = target_fps > 0 ? std::fabs(source_fps - target_fps) / target_fps * 100 : 0;
    result.fps_ratio = target_fps > 0 ? source_fps / target_fps : 1.0;
    if (diff_pct < 0.1) {
        result.fps_match = true;
        log.push_back(std::format("[VideoProps] FPS: MATCH ({:.3f} ≈ {:.3f})", source_fps, target_fps));
    } else {
        result.fps_match = false;
        log.push_back(std::format("[VideoProps] FPS: MISMATCH ({:.3f} vs {:.3f}, diff={:.2f}%)", source_fps, target_fps,
                                  diff_pct));
    }

    // A PAL disc of film runs 25/23.976 faster
    const double ratio = result.fps_ratio;
    if (ratio > 1.04 && ratio < 1.05) {
        result.needs_scaling = true;
        result.scale_factor = target_fps / source_fps;
        result.strategy = "scale";
        result.warnings.push_back(std::format("PAL speedup detected (ratio={:.4f})", ratio));
        log.push_back("[VideoProps] PAL speedup detected");
    } else if (ratio > 0 && 1 / ratio > 0.95 && 1 / ratio < 0.96) {
        result.needs_scaling = true;
        result.scale_factor = target_fps / source_fps;
        result.strategy = "scale";
        result.warnings.push_back("Reverse PAL detected");
        log.push_back("[VideoProps] Reverse PAL detected");
    }

    if (src_type == "progressive" && tgt_type == "progressive") {
        if (result.fps_match) {
            result.strategy = "frame-based";
            log.push_back("[VideoProps] Pair: progressive+progressive → frame-based (CFR)");
        }
    } else if (src_type == "interlaced" && tgt_type == "interlaced") {
        if (result.fps_match) {
            result.strategy = "frame-based";
            log.push_back("[VideoProps] Pair: interlaced+interlaced → frame-based (same CFR)");
        } else {
            result.warnings.push_back("Both interlaced but different FPS — unusual");
        }
    } else if (!result.content_type_match && !result.needs_scaling) {
        // a DVD against an encode: 29.970 interlaced against 23.976 progressive is 5 to 4
        const bool is_29_vs_23 = (std::fabs(source_fps - 29.970) < 0.1 && std::fabs(target_fps - 23.976) < 0.1) ||
                                 (std::fabs(target_fps - 29.970) < 0.1 && std::fabs(source_fps - 23.976) < 0.1);
        if (is_29_vs_23) {
            result.strategy = "cross-fps";
            log.push_back(
                std::format("[VideoProps] Pair: {} → cross-fps (29.970↔23.976, 5:4 ratio)", result.pair_type));
            result.warnings.push_back(
                "Cross-FPS pair detected (29.970↔23.976) — frame mapping not yet implemented, will use correlation");
        } else {
            result.strategy = "timestamp-based";
            log.push_back(std::format("[VideoProps] Pair: {} → timestamp-based", result.pair_type));
            result.warnings.push_back(
                std::format("Mixed content types ({}) with non-standard FPS ratio", result.pair_type));
        }
    } else if (result.pair_type.find("soft_telecine") != std::string::npos) {
        result.strategy = "timestamp-based";
        log.push_back(std::format("[VideoProps] Pair: {} → timestamp-based (VFR involved)", result.pair_type));
        if (result.warnings.empty()) result.warnings.push_back("Soft telecine in pair — VFR timestamp handling needed");
    }

    // the lower confidence of the two (the source's when they are level)
    const auto rank = [](const std::string &c) { return c == "high" ? 3 : c == "medium" ? 2 : c == "low" ? 1 : 0; };
    const std::string src_conf = source.detection_confidence.value_or("unknown"),
                      tgt_conf = target.detection_confidence.value_or("unknown");
    result.detection_confidence = rank(tgt_conf) < rank(src_conf) ? tgt_conf : src_conf;

    log.push_back(std::format("[VideoProps] Strategy: {} (pair: {}, confidence: {})", result.strategy, result.pair_type,
                              result.detection_confidence));
    for (const std::string &warning : result.warnings) log.push_back(std::format("[VideoProps] ⚠ {}", warning));
    log.push_back(rule);
    return result;
}

namespace {

ToolAnswer ask(const std::vector<std::string> &command, const ToolLogOptions &options,
               const std::atomic<bool> *cancel) {
    Result<std::string> printed = run_tool(command, options, cancel);
    return {true, printed ? std::optional<std::string>(std::move(*printed)) : std::nullopt};
}

void log_all(const std::vector<std::string> &lines) {
    for (const std::string &line : lines) log_text(LogLevel::Info, "{}", line);
}

} // namespace

VideoProperties detect_video_properties(const std::string &video, const std::string &ffprobe,
                                        const std::string &mediainfo, const ToolLogOptions &options,
                                        const std::atomic<bool> *cancel) {
    const ToolAnswer probed = ask(video_properties_command(ffprobe, video), options, cancel);
    const auto ask_mediainfo = [&] {
        return mediainfo.empty() ? ToolAnswer{false, std::nullopt}
                                 : ask(mediainfo_command(mediainfo, video), options, cancel);
    };
    std::vector<std::string> lines;
    VideoProperties props = video_properties(py::path_name(video), probed, ask_mediainfo, lines);
    log_all(lines);
    return props;
}

double detect_video_fps(const std::string &video, const std::string &ffprobe, const ToolLogOptions &options,
                        const std::atomic<bool> *cancel) {
    std::vector<std::string> lines;
    const double fps = video_fps(py::path_name(video), ask(video_fps_command(ffprobe, video), options, cancel), lines);
    log_all(lines);
    return fps;
}

} // namespace vsg::media
