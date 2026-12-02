#include "ocr/record.h"

#include "base/pytext.h"

namespace vsg::ocr {
namespace {

// text[:50]
std::string first_characters(const std::string &text, size_t count) {
    const std::u32string all = py::code_points(text);
    return all.size() <= count ? text : py::utf8(std::u32string_view(all).substr(0, count));
}

} // namespace

void record_subtitle(OcrReport &report, OcrDebugger &debugger, const subtitles::ImageSubtitle &subtitle,
                     const subtitles::RgbaImage &image, const std::vector<subtitles::PgsObject> *pgs_objects,
                     const Reading &reading, const std::vector<OcrResult> &results) {
    const int64_t index = subtitle.index;
    const std::string start = timestamp_text(subtitle.start_ms), end = timestamp_text(subtitle.end_ms);
    const bool debug = debugger.enabled();

    for (const PixelCheck &check : reading.checks) debugger.add_verification_result(index, check.status, check.details);
    if (reading.recovered) debugger.count_recovered();
    if (reading.checks.empty()) return;
    const std::string &first = reading.checks.front().status;
    if (first == "empty") { // no pixels and nothing read
        debugger.add_subtitle(index, start, end, "", 0.0, &image);
        return;
    }
    if (first == "paddle_empty" && !reading.recovered) { // pixels, and the model read nothing either way
        if (debug) {
            debugger.add_subtitle(index, start, end, "[paddle_empty]", 0.0, &image);
            debugger.add_paddle_line_image(index, rgba_on_black(image));
        }
        return;
    }

    if (debug) {
        const RgbImage plain = rgba_on_black(image);
        debugger.add_paddle_line_image(index, annotate_lines(plain, reading.model_lines));
        debugger.add_pixel_line_image(index, annotate_lines(plain, reading.lines));
        debugger.add_region_image(index, draw_regions(plain, reading.regions, image.width, image.height));

        std::vector<DebugGroup> groups;
        for (const Region &region : reading.regions) {
            DebugGroup group;
            group.zone = region.zone;
            group.line_count = static_cast<int64_t>(region.lines.size());
            for (const Line &line : region.lines) group.line_ids.push_back(line.line_id);
            group.bbox = {region.left_x(), region.top_y(), region.right_x(), region.bot_y()};
            group.confidence = py::round_digits(region.confidence, 3);
            group.reasons = region.reasons;
            groups.push_back(std::move(group));
        }
        debugger.add_grouping_data(index, std::move(groups));

        if (pgs_objects) {
            std::vector<DebugPgsObject> objects;
            for (const subtitles::PgsObject &object : *pgs_objects)
                objects.push_back({object, pgs_object_zone(object, image.width, image.height)});
            debugger.add_pgs_object_data(index, std::move(objects));
        }
        debugger.add_subtitle(index, start, end, reading.raw_text, 90.0, &image, reading.raw_text);
    }

    std::string all_texts;
    for (size_t i = 0; i < results.size(); ++i) {
        const OcrResult &result = results[i];
        for (const ProcessedLine &line : result.lines) {
            if (!line.error.empty())
                continue; // the fix-ups failed on this line: it stays as read, with nothing recorded
            for (const std::string &word : line.fix.unknown_words) {
                report.add_unknown_word(word, first_characters(line.fix.text, 50), start, 90.0);
                debugger.add_unknown_word(index, word);
            }
            if (line.fix.was_modified)
                for (const auto &[name, count] : line.fix.fixes_applied)
                    debugger.add_fix(index, name, "Applied " + std::to_string(count) + " time(s)", line.raw);
        }
        ReportSubtitle entry;
        entry.index = index;
        entry.timestamp_start = start;
        entry.timestamp_end = end;
        entry.text = result.text;
        entry.confidence = result.confidence;
        entry.fixes_applied = result.fixes_applied;
        entry.unknown_words = result.unknown_words;
        entry.is_positioned = true;
        report.add_subtitle_result(std::move(entry));
        all_texts += (i ? "\n" : "") + result.text;
    }
    if (debug && !results.empty()) debugger.set_processed_text(index, all_texts);
}

} // namespace vsg::ocr
