#include "mux/chapter_source.h"

#include <cmath>
#include <format>

#include <json.hpp>

#include "base/pytext.h"

namespace vsg::mux {

namespace {

bool mpeg2(const ChapterProbe &p) {
    return p.codec_name == "mpeg2video" || p.codec_name == "mpeg1video";
}
bool progressive(const ChapterProbe &p) {
    return p.field_order == "progressive";
}
// a DVD's picture sizes, with a DVD's kind of video
bool dvd_picture(const ChapterProbe &p) {
    return mpeg2(p) && (p.width == 720 || p.width == 704) &&
           (p.height == 480 || p.height == 486 || p.height == 576 || p.height == 578);
}

// Python's `str(value or fallback)` of a JSON value that is text or a number.
std::string text_or(const nlohmann::json &object, const char *key, const char *fallback) {
    const auto it = object.find(key);
    if (it == object.end() || it->is_null()) return fallback;
    if (it->is_string()) return it->get_ref<const std::string &>().empty() ? fallback : it->get<std::string>();
    if (it->is_number_integer()) return it->get<int64_t>() == 0 ? fallback : std::to_string(it->get<int64_t>());
    if (it->is_number_float()) return it->get<double>() == 0.0 ? fallback : py::repr_float(it->get<double>());
    return fallback;
}

// Python's `int(value or 0)` of what ffprobe prints for a width or a height.
int64_t whole_or_zero(const nlohmann::json &object, const char *key) {
    const auto it = object.find(key);
    if (it == object.end()) return 0;
    if (it->is_number_integer()) return it->get<int64_t>();
    if (it->is_number_float()) return static_cast<int64_t>(it->get<double>());
    if (it->is_string()) return py::to_int(it->get_ref<const std::string &>()).value_or(0);
    return 0;
}

} // namespace

ChapterProbe parse_chapter_probe(std::string_view ffprobe_json) {
    ChapterProbe fail;
    const nlohmann::json root =
        nlohmann::json::parse(ffprobe_json.empty() ? std::string_view("{}") : ffprobe_json, nullptr, false);
    if (root.is_discarded() || !root.is_object()) return fail;
    const auto streams = root.find("streams");
    if (streams == root.end() || !streams->is_array() || streams->empty() || !streams->front().is_object()) return fail;
    const nlohmann::json &s = streams->front();

    ChapterProbe out;
    out.codec_name = text_or(s, "codec_name", "");
    const std::string rate = text_or(s, "r_frame_rate", "0/1");
    if (const size_t slash = rate.find('/'); slash != std::string::npos) {
        const auto num = py::to_int(std::string_view(rate).substr(0, slash));
        const auto den = py::to_int(std::string_view(rate).substr(slash + 1));
        if (num && den) {
            out.fps_num = *num;
            out.fps_den = *den ? *den : 1;
        } else {
            out.fps_num = 0, out.fps_den = 1;
        }
    } else if (const auto value = py::to_float(rate); value && std::isfinite(*value)) {
        out.fps_num = py::round_half_even(*value * 1000);
        out.fps_den = 1000;
    } else {
        out.fps_num = 0, out.fps_den = 1;
    }
    out.field_order = py::lower(text_or(s, "field_order", "unknown"));
    out.width = whole_or_zero(s, "width");
    out.height = whole_or_zero(s, "height");
    out.ok = true;
    return out;
}

ChapterProbe probe_chapter_video(const std::string &path, const std::string &ffprobe, const media::ToolLogOptions &log,
                                 const std::atomic<bool> *cancel) {
    const auto printed =
        media::run_tool({ffprobe, "-v", "quiet", "-select_streams", "v:0", "-show_entries",
                         "stream=codec_name,r_frame_rate,field_order,width,height", "-of", "json", path},
                        log, cancel);
    if (!printed) return {};
    return parse_chapter_probe(*printed);
}

std::optional<std::string> chapter_donor_refusal(const ChapterProbe &source1, const ChapterProbe &donor) {
    if (!source1.ok) return "Source 1 video probe failed";
    if (!donor.ok) return "donor video probe failed";
    if (mpeg2(donor) || dvd_picture(donor)) return "donor is MPEG-2/DVD";
    if (mpeg2(source1) || dvd_picture(source1)) return "Source 1 is MPEG-2/DVD";
    if (!progressive(donor)) return std::format("donor is {} (not progressive)", donor.field_order);
    if (!progressive(source1)) return std::format("Source 1 is {} (not progressive)", source1.field_order);
    if (source1.fps_num != donor.fps_num || source1.fps_den != donor.fps_den) {
        const double a =
            source1.fps_den ? static_cast<double>(source1.fps_num) / static_cast<double>(source1.fps_den) : 0.0;
        const double b = donor.fps_den ? static_cast<double>(donor.fps_num) / static_cast<double>(donor.fps_den) : 0.0;
        return std::format("fps mismatch ({:.3f} vs {:.3f})", a, b);
    }
    return std::nullopt;
}

std::vector<ChapterChoice> chapter_choices(const std::vector<std::pair<std::string, std::string>> &sources,
                                           const std::function<ChapterProbe(const std::string &)> &probe) {
    std::string first;
    for (const auto &[source, file] : sources)
        if (source == "Source 1") first = file;
    std::optional<ChapterProbe> source1;
    if (!first.empty()) source1 = probe(first);

    std::vector<ChapterChoice> choices;
    for (const auto &[source, file] : sources) {
        if (source == "Source 1") {
            choices.push_back({source, true, "", true});
        } else if (file.empty() || !source1) {
            choices.push_back({source, false, "", false});
        } else {
            const auto refusal = chapter_donor_refusal(*source1, probe(file));
            choices.push_back({source, !refusal, refusal.value_or(""), true});
        }
    }
    return choices;
}

} // namespace vsg::mux
