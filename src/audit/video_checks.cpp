// The checks of the output's video against its source's: the picture's size,
// its field order, 3D mode, colours, pixel format, shape, frame rate, the HDR
// records, Dolby Vision.
//
// Ports of the Python app's postprocess/auditors/video_metadata.py and
// dolby_vision.py (with the helpers of base.py they use).

#include <format>

#include "audit/check.h"
#include "base/pytext.h"

namespace vsg::audit {

namespace {

// The first stream of a kind in ffprobe's answer; the first track of a kind
// in mkvmerge's.
const json *first_of(const json *in, std::string_view list, std::string_view key, std::string_view kind) {
    for (const json &one : list_at(in, list)) {
        const json *type = get(one, key);
        if (type && type->is_string() && type->get_ref<const std::string &>() == kind) return &one;
    }
    return nullptr;
}

const json *video_stream(const json *ffprobe) {
    return first_of(ffprobe, "streams", "codec_type", "video");
}

// A record ffprobe lists beside a stream (its "side data"), by its type.
const json *side_data(const json *stream, std::string_view type) {
    for (const json &one : list_at(stream, "side_data_list"))
        if (text_or(&one, "side_data_type", "") == type) return &one;
    return nullptr;
}

bool has_dolby_vision(const json *stream) {
    for (const json &one : list_at(stream, "side_data_list"))
        if (text_or(&one, "side_data_type", "").find("DOVI configuration") != std::string::npos) return true;
    return false;
}

// "4:4:4", "4:2:2", "4:2:0" or "4:1:1" from a pixel format's name.
std::optional<std::string> chroma_subsampling(const std::string &pix_fmt) {
    if (pix_fmt.empty()) return std::nullopt;
    const std::string name = py::lower(pix_fmt);
    const auto has = [&name](std::initializer_list<const char *> parts) {
        for (const char *part : parts)
            if (name.find(part) != std::string::npos) return true;
        return false;
    };
    if (has({"yuv444", "rgb", "gbrp", "gbrap"})) return "4:4:4";
    if (has({"yuv422", "yuyv422", "uyvy422"})) return "4:2:2";
    if (has({"yuv420", "nv12", "nv21"})) return "4:2:0";
    if (has({"yuv411"})) return "4:1:1";
    return std::nullopt;
}

int chroma_quality(const std::string &chroma) {
    return chroma == "4:4:4" ? 3 : chroma == "4:2:2" ? 2 : chroma == "4:2:0" ? 1 : 0;
}

} // namespace

void check_video_metadata(Check &c) {
    const json *actual = video_stream(c.output_ffprobe);
    for (const mux::PlanItem &item : c.job.items) {
        if (item.track.type != mux::TrackType::Video) continue;
        const std::string *file = c.source_file(item.track.source);
        if (!file) continue;
        const json *source_listed = c.metadata.mkvmerge(*file);
        const json *source_probed = c.metadata.ffprobe(*file);
        if (!truthy(source_probed)) continue;
        const json *source = video_stream(source_probed);
        if (!source || !actual) continue;

        // the picture's size
        if (differ(get(source, "width"), get(actual, "width")) || differ(get(source, "height"), get(actual, "height")))
            c.report(std::format("Resolution mismatch! Source: {}x{}, Output: {}x{}", py_str(get(source, "width")),
                                 py_str(get(source, "height")), py_str(get(actual, "width")),
                                 py_str(get(actual, "height"))));

        // interlaced or not, as ffprobe reads the stream
        const std::string source_field = text_or(source, "field_order", "progressive");
        const std::string actual_field = text_or(actual, "field_order", "progressive");
        if (source_field != actual_field) {
            const bool interlaced =
                source_field == "tt" || source_field == "bb" || source_field == "tb" || source_field == "bt";
            c.report(std::format("Field order mismatch! Source: '{}', Output: '{}'{}", source_field, actual_field,
                                 interlaced && actual_field == "progressive"
                                     ? " - CRITICAL: Interlaced content marked as progressive, will cause playback "
                                       "issues"
                                     : ""));
        }

        // the container's own field order and 3D mode
        if (truthy(source_listed)) {
            const json *source_track = first_of(source_listed, "tracks", "type", "video");
            const json *actual_track = first_of(&c.output_mkvmerge, "tracks", "type", "video");
            if (source_track && actual_track) {
                const json *source_flag = get(get(source_track, "properties"), "field_order");
                const json *actual_flag = get(get(actual_track, "properties"), "field_order");
                if (differ(source_flag, actual_flag))
                    c.report(std::format("MKV field_order flag mismatch! Source: {}, Output: {}{}", py_str(source_flag),
                                         py_str(actual_flag),
                                         truthy(source_flag) && !truthy(actual_flag)
                                             ? " - field order information was lost, may cause deinterlacing issues"
                                             : ""));
                const json *source_stereo = get(get(source_track, "properties"), "stereo_mode");
                const json *actual_stereo = get(get(actual_track, "properties"), "stereo_mode");
                if (differ(source_stereo, actual_stereo))
                    c.report(std::format("Stereo mode (3D) mismatch! Source: {}, Output: {}", py_str(source_stereo),
                                         py_str(actual_stereo)));
            }
        }

        // the transfer curve (HDR10 and HLG are told by it)
        const std::string source_transfer = text_or(source, "color_transfer", "");
        const std::string actual_transfer = text_or(actual, "color_transfer", "");
        if (!source_transfer.empty() && source_transfer != actual_transfer)
            c.report(std::format("Color transfer mismatch! Source: '{}', Output: '{}'{}", source_transfer,
                                 actual_transfer,
                                 source_transfer == "smpte2084"      ? " - HDR10 metadata was lost"
                                 : source_transfer == "arib-std-b67" ? " - HLG metadata was lost"
                                                                     : ""));

        static const std::pair<const char *, const char *> kColour[] = {
            {"color_primaries", "Color primaries"},
            {"color_space", "Color space"},
            {"color_range", "Color range"},
            {"chroma_location", "Chroma location"},
        };
        for (const auto &[key, label] : kColour)
            if (differ(get(source, key), get(actual, key)))
                c.report(std::format("{} mismatch! Source: '{}', Output: '{}'", label, py_str(get(source, key)),
                                     py_str(get(actual, key))));

        // the pixel format, and the chroma subsampling it names
        const std::string source_pixels = text_or(source, "pix_fmt", "");
        const std::string actual_pixels = text_or(actual, "pix_fmt", "");
        if (differ(get(source, "pix_fmt"), get(actual, "pix_fmt")))
            c.report(std::format("Pixel format mismatch! Source: '{}', Output: '{}'{}", py_str(get(source, "pix_fmt")),
                                 py_str(get(actual, "pix_fmt")),
                                 source_pixels.find("yuv420p10") != std::string::npos &&
                                         actual_pixels.find("yuv420p") != std::string::npos
                                     ? " - CRITICAL: 10-bit video downgraded to 8-bit"
                                     : ""));
        const auto source_chroma = chroma_subsampling(source_pixels);
        const auto actual_chroma = chroma_subsampling(actual_pixels);
        if (source_chroma && actual_chroma && *source_chroma != *actual_chroma)
            c.report(std::format("Chroma subsampling mismatch! Source: {}, Output: {}{}", *source_chroma,
                                 *actual_chroma,
                                 chroma_quality(*actual_chroma) < chroma_quality(*source_chroma)
                                     ? " - CRITICAL: chroma subsampling was downgraded (quality loss)"
                                     : ""));
        else if (source_chroma && actual_chroma)
            c.log(std::format("  ✓ Chroma subsampling preserved: {}", *actual_chroma));

        // the picture's shape and the frame rate
        if (differ(get(source, "display_aspect_ratio"), get(actual, "display_aspect_ratio")))
            c.report(std::format("Display aspect ratio mismatch! Source: '{}', Output: '{}'",
                                 py_str(get(source, "display_aspect_ratio")),
                                 py_str(get(actual, "display_aspect_ratio"))));
        if (differ(get(source, "avg_frame_rate"), get(actual, "avg_frame_rate")))
            c.report(std::format("Frame rate mismatch! Source: '{}', Output: '{}'",
                                 py_str(get(source, "avg_frame_rate")), py_str(get(actual, "avg_frame_rate"))));

        // HDR10's mastering display record
        const json *source_mastering = side_data(source, "Mastering display metadata");
        const json *actual_mastering = side_data(actual, "Mastering display metadata");
        if (truthy(source_mastering) && !truthy(actual_mastering)) {
            c.report(std::format("Mastering display metadata (HDR10) was lost during merge - lost data: {}",
                                 py_repr(source_mastering)));
        } else if (truthy(source_mastering) && truthy(actual_mastering)) {
            for (const char *key : {"red_x", "red_y", "green_x", "green_y", "blue_x", "blue_y", "white_point_x",
                                    "white_point_y", "max_luminance", "min_luminance"})
                if (differ(get(source_mastering, key), get(actual_mastering, key)))
                    c.report(std::format("Mastering display {} mismatch", key));
        }

        // the content light level record
        const json *source_light = side_data(source, "Content light level metadata");
        const json *actual_light = side_data(actual, "Content light level metadata");
        if (truthy(source_light) && !truthy(actual_light)) {
            c.report(std::format("Content light level metadata (MaxCLL/MaxFALL) was lost during merge - lost data: "
                                 "MaxCLL={}, MaxFALL={}",
                                 py_str(get(source_light, "max_content")), py_str(get(source_light, "max_average"))));
        } else if (truthy(source_light) && truthy(actual_light)) {
            if (differ(get(source_light, "max_content"), get(actual_light, "max_content")) ||
                differ(get(source_light, "max_average"), get(actual_light, "max_average")))
                c.report(std::format("Content light level mismatch! Source: MaxCLL={}/MaxFALL={}, Output: "
                                     "MaxCLL={}/MaxFALL={}",
                                     py_str(get(source_light, "max_content")), py_str(get(source_light, "max_average")),
                                     py_str(get(actual_light, "max_content")),
                                     py_str(get(actual_light, "max_average"))));
        }
    }
    if (c.issues.empty()) c.log("✅ All video metadata preserved correctly.");
}

void check_dolby_vision(Check &c) {
    const json *actual = video_stream(c.output_ffprobe);
    for (const mux::PlanItem &item : c.job.items) {
        if (item.track.type != mux::TrackType::Video) continue;
        const std::string *file = c.source_file(item.track.source);
        if (!file) continue;
        const json *probed = c.metadata.ffprobe(*file);
        if (!truthy(probed)) continue;
        const json *source = video_stream(probed);
        if (!source || !actual) continue;
        const bool had = has_dolby_vision(source), has = has_dolby_vision(actual);
        if (had && !has)
            c.report("Dolby Vision metadata was present in source but is MISSING from the output - significant "
                     "quality loss for compatible displays");
        else if (had && has)
            c.log("✅ Dolby Vision metadata preserved successfully.");
    }
    // no source's video has any
    bool any = false;
    for (const mux::PlanItem &item : c.job.items) {
        if (item.track.type != mux::TrackType::Video) continue;
        const std::string *file = c.source_file(item.track.source);
        if (!file) continue;
        if (has_dolby_vision(video_stream(c.metadata.ffprobe(*file)))) {
            any = true;
            break;
        }
    }
    if (!any) c.log("✅ No Dolby Vision metadata to preserve.");
}

} // namespace vsg::audit
