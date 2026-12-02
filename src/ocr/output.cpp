#include "ocr/output.h"

#include <algorithm>
#include <format>
#include <set>

#include "base/pystats.h"
#include "base/pytext.h"

namespace vsg::ocr {

namespace {

// text.replace("\n", "\\N")
std::string with_ass_breaks(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (c == '\n')
            out += "\\N";
        else
            out += c;
    }
    return out;
}

// A run of one or more digits (of any script, as a regular expression's \d) at `at`: one past its end, or `at` when
// there is none.
size_t digits_end(std::u32string_view text, size_t at) {
    while (at < text.size() && py::decimal_digit(text[at]) >= 0) at++;
    return at;
}

bool literal(std::u32string_view text, size_t &at, std::u32string_view word) {
    if (text.compare(at, word.size(), word) != 0) return false;
    at += word.size();
    return true;
}

bool number(std::u32string_view text, size_t &at, int64_t *value = nullptr) {
    const size_t end = digits_end(text, at);
    if (end == at) return false;
    if (value) {
        *value = 0;
        for (size_t i = at; i < end; i++)
            *value = std::min<int64_t>(*value * 10 + py::decimal_digit(text[i]), 1'000'000'000'000);
    }
    at = end;
    return true;
}

// \{\\an\d+\\pos\(\d+,\d+\)(?:\\fscx\d+\\fscy\d+)?\} at `at`: one past its end, or nothing.
std::optional<size_t> place_tag_end(std::u32string_view text, size_t at) {
    if (!literal(text, at, U"{\\an") || !number(text, at) || !literal(text, at, U"\\pos(") || !number(text, at) ||
        !literal(text, at, U",") || !number(text, at) || !literal(text, at, U")"))
        return std::nullopt;
    size_t scaled = at;
    if (literal(text, scaled, U"\\fscx") && number(text, scaled) && literal(text, scaled, U"\\fscy") &&
        number(text, scaled) && literal(text, scaled, U"}"))
        return scaled;
    return literal(text, at, U"}") ? std::optional(at) : std::nullopt;
}

// _strip_pos_tag: the text without its place tags, for telling whether two events say the same.
std::u32string without_place_tags(std::u32string_view text) {
    std::u32string out;
    for (size_t i = 0; i < text.size();) {
        if (const auto end = place_tag_end(text, i)) {
            i = *end;
        } else {
            out += text[i++];
        }
    }
    return out;
}

// _extract_pos: the first \pos(x,y) of the text.
std::optional<std::pair<int64_t, int64_t>> place_of(std::u32string_view text) {
    for (size_t i = 0; i < text.size(); i++) {
        size_t at = i;
        int64_t x = 0, y = 0;
        if (literal(text, at, U"\\pos(") && number(text, at, &x) && literal(text, at, U",") && number(text, at, &y) &&
            literal(text, at, U")"))
            return std::pair{x, y};
    }
    return std::nullopt;
}

// _fit_tag: \fscx and \fscy that make a positioned line as wide as its box on the disc.
std::string fit_tag(const OcrResult &result, const FontWidths *widths, double font_size, int64_t play_res_x,
                    const subtitles::Style &style) {
    if (!widths) return {};
    double widest = 0;
    bool first = true;
    for (size_t from = 0; from <= result.text.size();) {
        const size_t end = std::min(result.text.find('\n', from), result.text.size());
        const std::optional<double> width =
            text_width(*widths, std::string_view(result.text).substr(from, end - from), font_size);
        if (!width) return {};
        widest = first ? *width : std::max(widest, *width);
        first = false;
        from = end + 1;
    }
    const std::optional<int64_t> scale =
        box_scale_percent(widest, result.pos_x, result.width, play_res_x, style.margin_l, style.margin_r);
    return scale ? std::format("\\fscx{}\\fscy{}", *scale, *scale) : std::string();
}

} // namespace

std::optional<double> text_width(const FontWidths &widths, std::string_view text, double font_size) {
    int64_t total = 0;
    for (const char32_t c : py::code_points(text)) {
        const auto found = widths.advances.find(c);
        if (found == widths.advances.end()) return std::nullopt;
        total += found->second;
    }
    return static_cast<double>(total) * font_size / static_cast<double>(widths.height_units);
}

std::optional<int64_t> box_scale_percent(double width, int64_t pos_x, int64_t box_width, int64_t play_res_x,
                                         int64_t margin_l, int64_t margin_r) {
    if (width <= 0 || box_width <= 0) return std::nullopt;
    const int64_t limit = std::min({box_width, play_res_x - margin_l - margin_r, play_res_x - pos_x});
    if (limit <= 0) return std::nullopt;
    const auto scale = static_cast<int64_t>(static_cast<double>(100 * limit) / width);
    return scale > 0 && scale != 100 ? std::optional(scale) : std::nullopt;
}

void merge_repeated_events(std::vector<subtitles::Event> &events) {
    constexpr double max_gap_ms = 200.0; // further apart, the text really went away and came back
    constexpr int64_t place_tolerance =
        3; // the model's boxes wander a pixel or two; two speakers are 30 and more apart
    std::set<size_t> merged;
    for (size_t i = 0; i < events.size(); i++) {
        if (merged.contains(i)) continue;
        const std::u32string own = py::code_points(events[i].text);
        const std::u32string text_i = without_place_tags(own);
        const auto place_i = place_of(own);
        for (size_t j = i + 1; j < events.size(); j++) {
            if (merged.contains(j)) continue;
            const std::u32string other = py::code_points(events[j].text);
            const auto place_j = place_of(other);
            bool place_ok = true;
            if (place_i && place_j)
                place_ok = std::abs(place_i->first - place_j->first) <= place_tolerance &&
                           std::abs(place_i->second - place_j->second) <= place_tolerance;
            else if (place_i || place_j)
                place_ok = false; // one is positioned, the other not
            // (a different picture: within one picture the same text twice is two speakers)
            if (events[j].style == events[i].style && without_place_tags(other) == text_i &&
                events[j].original_index != events[i].original_index && place_ok &&
                events[j].start_ms - events[i].end_ms <= max_gap_ms) {
                events[i].end_ms = std::max(events[i].end_ms, events[j].end_ms);
                merged.insert(j);
            } else if (events[j].start_ms - events[i].end_ms > max_gap_ms * 10) {
                // events of other groups lie in between, so the search goes on past a mismatch, but not this far
                break;
            }
        }
    }
    for (auto it = merged.rbegin(); it != merged.rend(); ++it)
        events.erase(events.begin() + static_cast<ptrdiff_t>(*it));
}

subtitles::Data track_from_results(const std::vector<OcrResult> &results, const TrackSource &source,
                                   const OutputConfig &config, const FontWidths *widths,
                                   const std::vector<std::pair<std::string, int64_t>> &pixel_verification) {
    subtitles::Data data;
    data.source_path = source.source_file;
    data.source_format = "ocr";
    data.encoding = "utf-8";
    data.script_info = {{"Title", "OCR Output", {}, false},
                        {"ScriptType", "v4.00+", {}, false},
                        {"WrapStyle", "0", {}, false},
                        {"ScaledBorderAndShadow", "yes", {}, false},
                        {"PlayResX", std::to_string(source.output_resolution.first), {}, false},
                        {"PlayResY", std::to_string(source.output_resolution.second), {}, false}};

    subtitles::Style base;
    base.fontname = config.font_name;
    base.fontsize = static_cast<double>(config.font_size);
    base.primary_color = config.primary_color;
    base.outline_color = config.outline_color;
    base.outline = config.outline_width;
    base.shadow = config.shadow_depth;
    base.margin_v = config.margin_v;
    subtitles::Style bottom = base, top = base;
    bottom.name = "Default";
    bottom.alignment = 2; // bottom centre
    top.name = "Top";
    top.alignment = 8; // top centre
    data.styles = {bottom, top};

    subtitles::OcrMetadata meta;
    std::vector<double> confidences;
    for (const OcrResult &result : results) {
        subtitles::OcrRecord record;
        record.index = result.index;
        record.image = std::format("sub_{:04d}.png", result.index);
        record.confidence = result.confidence;
        record.raw_text = result.raw_ocr_text;
        record.fixes_applied = result.fixes_applied;
        record.unknown_words = result.unknown_words;
        record.x = result.x, record.y = result.y, record.width = result.width, record.height = result.height;
        record.frame_width = result.frame_width, record.frame_height = result.frame_height;
        record.is_forced = result.is_forced;
        for (const std::vector<int> &colour : result.subtitle_colors)
            record.subtitle_colors.emplace_back(colour.begin(), colour.end());
        record.dominant_color.assign(result.dominant_color.begin(), result.dominant_color.end());

        // a kept colour as ASS writes it: blue, green, red
        std::string colour_tag;
        if (result.dominant_color.size() >= 3)
            colour_tag = std::format("\\1c&H{:02X}{:02X}{:02X}&", result.dominant_color[2], result.dominant_color[1],
                                     result.dominant_color[0]);

        subtitles::Event event;
        event.start_ms = result.start_ms;
        event.end_ms = result.end_ms;
        event.original_index = result.index;
        event.text = with_ass_breaks(result.text);
        event.style = "Default";
        if (result.pos_x > 0 || result.pos_y > 0) {
            // anchored at the middle of its left edge, at the place its pixels have on the frame
            event.text = std::format("{{\\an4\\pos({},{}){}{}}}", result.pos_x, result.pos_y,
                                     fit_tag(result, widths, static_cast<double>(config.font_size),
                                             source.output_resolution.first, bottom),
                                     colour_tag) +
                         event.text;
            meta.positioned_subtitles++;
        } else if (result.zone == "bot" || result.zone == "top") {
            if (!colour_tag.empty()) event.text = "{" + colour_tag + "}" + event.text;
            if (result.zone == "top") event.style = "Top";
        }
        event.ocr = std::move(record);
        data.events.push_back(std::move(event));

        confidences.push_back(result.confidence);
        for (const auto &[name, count] : result.fixes_applied) {
            meta.total_fixes_applied += count;
            const auto found = std::find_if(meta.fixes_by_type.begin(), meta.fixes_by_type.end(),
                                            [&](const auto &entry) { return entry.first == name; });
            if (found == meta.fixes_by_type.end())
                meta.fixes_by_type.emplace_back(name, count);
            else
                found->second += count;
        }
        for (const std::string &word : result.unknown_words) {
            auto found = std::find_if(meta.unknown_words.begin(), meta.unknown_words.end(),
                                      [&](const subtitles::OcrUnknownWord &entry) { return entry.word == word; });
            if (found == meta.unknown_words.end())
                found = meta.unknown_words.insert(meta.unknown_words.end(), {word, result.index, 0});
            found->occurrences++;
        }
        // (a box that starts above the lower quarter counts as positioned too, on top of the count above)
        if (result.frame_height > 0 && static_cast<double>(result.y) / static_cast<double>(result.frame_height) * 100 <
                                           config.bottom_threshold_percent)
            meta.positioned_subtitles++;
    }

    meta.engine = source.engine;
    meta.language = source.language;
    meta.source_format = source.source_format;
    meta.source_file = source.source_file;
    meta.source_resolution = {source.source_resolution.first, source.source_resolution.second};
    meta.total_subtitles = static_cast<int64_t>(results.size());
    for (const OcrResult &result : results) (py::is_blank(result.text) ? meta.failed : meta.successful)++;
    if (!confidences.empty()) {
        meta.average_confidence = pystats::builtin_sum(confidences) / static_cast<double>(confidences.size());
        meta.min_confidence = *std::min_element(confidences.begin(), confidences.end());
        meta.max_confidence = *std::max_element(confidences.begin(), confidences.end());
    }
    meta.pixel_verification = pixel_verification;
    data.ocr_metadata = std::move(meta);

    if (config.preserve_positions) merge_repeated_events(data.events);
    return data;
}

} // namespace vsg::ocr
