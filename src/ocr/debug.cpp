#include "ocr/debug.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>

#include "base/pyjson.h"
#include "base/pytext.h"
#include "ocr/png.h"

namespace vsg::ocr {
namespace {

using Lines = std::vector<std::string>;

std::string joined(const Lines &lines) {
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) out += (i ? "\n" : "") + lines[i];
    return out;
}

std::string rule(char c, size_t n) {
    return std::string(n, c);
}

// A text of several lines under a heading: every further line two spaces in.
std::string indented(const std::string &text) {
    std::string out = "  ";
    for (char c : text) {
        out += c;
        if (c == '\n') out += "  ";
    }
    return out;
}

std::string number4(int64_t index) {
    return std::format("{:04d}", index);
}
std::string one_place(double x) {
    return std::format("{:.1f}", x);
}

// A list of whole numbers as Python prints one: [1, 2, 3]
std::string list_text(const std::vector<int64_t> &numbers) {
    std::string out = "[";
    for (size_t i = 0; i < numbers.size(); ++i) out += (i ? ", " : "") + std::to_string(numbers[i]);
    return out + "]";
}

int64_t count_of(const std::vector<std::pair<std::string, int64_t>> &counts, const std::string &name) {
    const auto found = std::ranges::find(counts, name, &std::pair<std::string, int64_t>::first);
    return found == counts.end() ? 0 : found->second;
}
int64_t total_of(const std::vector<std::pair<std::string, int64_t>> &counts) {
    int64_t total = 0;
    for (const auto &[name, count] : counts) total += count;
    return total;
}

Result<void> make_folder(const std::string &path) {
    std::error_code error;
    std::filesystem::create_directories(path, error);
    if (error) return fail(Msg::OcrDebugNotWritten, "the folder " + path + " could not be made: " + error.message());
    return {};
}

Result<void> write_text(const std::string &path, const std::string &text) {
    std::ofstream out(path, std::ios::binary);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    if (!out) return fail(Msg::OcrDebugNotWritten, "the file could not be written: " + path);
    return {};
}

Result<void> write_picture(const std::string &path, const RgbImage &image) {
    return write_png(path, image.width, image.height, 3, image.pixels);
}
Result<void> write_picture(const std::string &path, const subtitles::RgbaImage &image) {
    return write_png(path, image.width, image.height, 4, image.pixels);
}

const char *const kStatuses[] = {"clean", "empty", "paddle_empty", "outside", "bleed"};
const char *const kZones[] = {"bot", "top", "pos"};

} // namespace

OcrDebugger::OcrDebugger(std::string logs_dir, std::string base_name, std::string timestamp, bool enabled,
                         double low_confidence_threshold)
    : logs_dir_(std::move(logs_dir)), base_name_(std::move(base_name)), timestamp_(std::move(timestamp)),
      enabled_(enabled), low_confidence_threshold_(low_confidence_threshold) {
    for (const char *status : kStatuses) verification_counts_.emplace_back(status, 0);
    for (const char *zone : kZones) grouping_counts_.emplace_back(zone, 0);
}

std::string OcrDebugger::debug_dir() const {
    return py::path_join(logs_dir_, base_name_ + "_ocr_debug_" + timestamp_);
}

const std::string &OcrDebugger::Subtitle::as_read() const {
    if (raw_ocr_text && !raw_ocr_text->empty()) return *raw_ocr_text;
    if (original_text && !original_text->empty()) return *original_text;
    return text;
}

void OcrDebugger::add_subtitle(int64_t index, const std::string &start_time, const std::string &end_time,
                               const std::string &text, double confidence, const subtitles::RgbaImage *image,
                               const std::optional<std::string> &raw_ocr_text) {
    if (!enabled_) return;
    Subtitle subtitle;
    subtitle.index = index;
    subtitle.start_time = start_time;
    subtitle.end_time = end_time;
    subtitle.text = text;
    subtitle.confidence = confidence;
    if (image) subtitle.image = *image;
    subtitle.raw_ocr_text = raw_ocr_text;
    subtitles_[index] = std::move(subtitle);
    if (confidence < low_confidence_threshold_) low_confidence_indices_.insert(index);
}

void OcrDebugger::set_processed_text(int64_t index, const std::string &text) {
    if (!enabled_) return;
    if (const auto found = subtitles_.find(index); found != subtitles_.end()) found->second.text = text;
}

void OcrDebugger::add_unknown_word(int64_t index, const std::string &word) {
    if (!enabled_) return;
    if (const auto found = subtitles_.find(index); found != subtitles_.end()) {
        found->second.unknown_words.push_back(word);
        unknown_word_indices_.insert(index);
    }
}

void OcrDebugger::add_fix(int64_t index, const std::string &fix_name, const std::string &description,
                          const std::string &original_text) {
    if (!enabled_) return;
    const auto found = subtitles_.find(index);
    if (found == subtitles_.end()) return;
    auto &fixes = found->second.fixes_applied;
    const auto known = std::ranges::find(fixes, fix_name, &std::pair<std::string, std::string>::first);
    if (known == fixes.end())
        fixes.emplace_back(fix_name, description);
    else
        known->second = description;
    if (!original_text.empty()) found->second.original_text = original_text;
    fix_indices_.insert(index);
}

void OcrDebugger::add_paddle_line_image(int64_t index, RgbImage image) {
    if (enabled_) paddle_line_images_[index] = std::move(image);
}
void OcrDebugger::add_pixel_line_image(int64_t index, RgbImage image) {
    if (enabled_) pixel_line_images_[index] = std::move(image);
}
void OcrDebugger::add_region_image(int64_t index, RgbImage image) {
    if (enabled_) region_images_[index] = std::move(image);
}

void OcrDebugger::add_verification_result(int64_t index, const std::string &status,
                                          const std::vector<std::pair<std::string, int64_t>> &details) {
    if (!enabled_) return;
    const auto known = std::ranges::find(verification_results_, index, &std::pair<int64_t, Verification>::first);
    if (known == verification_results_.end())
        verification_results_.push_back({index, {status, details}});
    else
        known->second = {status, details};
    if (const auto count = std::ranges::find(verification_counts_, status, &std::pair<std::string, int64_t>::first);
        count != verification_counts_.end())
        ++count->second;
}

void OcrDebugger::count_recovered() {
    const auto count = std::ranges::find(verification_counts_, std::string("paddle_empty_recovered"),
                                         &std::pair<std::string, int64_t>::first);
    if (count == verification_counts_.end())
        verification_counts_.emplace_back("paddle_empty_recovered", 1);
    else
        ++count->second;
}

void OcrDebugger::add_grouping_data(int64_t index, std::vector<DebugGroup> groups) {
    if (!enabled_) return;
    for (const DebugGroup &group : groups)
        if (const auto count = std::ranges::find(grouping_counts_, group.zone, &std::pair<std::string, int64_t>::first);
            count != grouping_counts_.end())
            ++count->second;
    const auto known = std::ranges::find(grouping_data_, index, &std::pair<int64_t, std::vector<DebugGroup>>::first);
    if (known == grouping_data_.end())
        grouping_data_.emplace_back(index, std::move(groups));
    else
        known->second = std::move(groups);
}

void OcrDebugger::add_pgs_object_data(int64_t index, std::vector<DebugPgsObject> objects) {
    if (!enabled_) return;
    const auto known =
        std::ranges::find(pgs_object_data_, index, &std::pair<int64_t, std::vector<DebugPgsObject>>::first);
    if (known == pgs_object_data_.end())
        pgs_object_data_.emplace_back(index, std::move(objects));
    else
        known->second = std::move(objects);
}

Result<void> OcrDebugger::add_pgs_object_crops(int64_t index, const std::vector<subtitles::RgbaImage> &objects) {
    if (!enabled_) return {};
    const std::string folder = py::path_join(debug_dir(), "pgs_crops");
    if (const auto made = make_folder(folder); !made) return made;
    for (size_t i = 0; i < objects.size(); ++i) {
        if (objects[i].pixels.empty()) continue;
        if (const auto written = write_picture(
                py::path_join(folder, "sub_" + number4(index) + "_obj" + std::to_string(i) + ".png"), objects[i]);
            !written)
            return written;
    }
    return {};
}

// ---- writing the folder ----

Result<void> OcrDebugger::save_picture(const Subtitle &subtitle, const std::string &folder) const {
    if (!subtitle.image) return {};
    return write_picture(py::path_join(folder, "sub_" + number4(subtitle.index) + ".png"), *subtitle.image);
}

std::string OcrDebugger::summary_text() const {
    const std::string all = std::to_string(subtitles_.size());
    Lines lines = {"OCR Debug Summary",
                   rule('=', 50),
                   "Base name: " + base_name_,
                   "Timestamp: " + timestamp_,
                   "Total subtitles: " + all,
                   "",
                   "Files:",
                   "  raw_ocr.txt - Complete raw OCR output (before any fixes)",
                   "",
                   "Issues found:",
                   "  Unknown words: " + std::to_string(unknown_word_indices_.size()) + " subtitles",
                   "  Fixes applied: " + std::to_string(fix_indices_.size()) + " subtitles",
                   "  Low confidence: " + std::to_string(low_confidence_indices_.size()) + " subtitles",
                   "",
                   "Folders:",
                   "  all_subtitles/ - " + all + " images (all subtitles for verification)"};
    if (!unknown_word_indices_.empty())
        lines.push_back("  unknown_words/ - " + std::to_string(unknown_word_indices_.size()) + " images");
    if (!fix_indices_.empty()) lines.push_back("  fixes_applied/ - " + std::to_string(fix_indices_.size()) + " images");
    if (!low_confidence_indices_.empty())
        lines.push_back("  low_confidence/ - " + std::to_string(low_confidence_indices_.size()) + " images");
    if (!paddle_line_images_.empty())
        lines.push_back("  paddle_lines/ - " + std::to_string(paddle_line_images_.size()) +
                        " images (raw paddle bboxes)");
    if (!pixel_line_images_.empty())
        lines.push_back("  pixel_lines/ - " + std::to_string(pixel_line_images_.size()) +
                        " images (pixel-refined bboxes)");
    if (!region_images_.empty())
        lines.push_back("  regions/ - " + std::to_string(region_images_.size()) + " images (bot/top/pos grouping)");
    if (!verification_results_.empty()) {
        const int64_t total = total_of(verification_counts_);
        const int64_t issues = count_of(verification_counts_, "paddle_empty") +
                               count_of(verification_counts_, "outside") + count_of(verification_counts_, "bleed");
        lines.insert(lines.end(), {"", "Pixel verification:", "  Total verified: " + std::to_string(total)});
        for (const char *status : kStatuses) {
            const int64_t count = count_of(verification_counts_, status);
            if (count > 0)
                lines.push_back(
                    std::string("    ") + status + ": " + std::to_string(count) + " (" +
                    one_place(static_cast<double>(count) / static_cast<double>(std::max<int64_t>(total, 1)) * 100) +
                    "%)");
        }
        if (issues) lines.push_back("  Issues: " + std::to_string(issues) + " subs need attention");
        lines.push_back("  pixel_verification/ - detail files + images");
    }
    if (!grouping_data_.empty()) {
        lines.insert(lines.end(),
                     {"", "Region grouping:", "  Total regions: " + std::to_string(total_of(grouping_counts_))});
        for (const char *zone : kZones)
            if (const int64_t count = count_of(grouping_counts_, zone); count > 0)
                lines.push_back(std::string("    ") + zone + ": " + std::to_string(count));
        int64_t multi = 0;
        for (const auto &[index, groups] : grouping_data_)
            for (const DebugGroup &group : groups) multi += group.line_count >= 2;
        if (multi) lines.push_back("  Multi-line regions (2+): " + std::to_string(multi));
    }
    return joined(lines);
}

std::string OcrDebugger::raw_ocr_text() const {
    Lines lines = {"Raw OCR Output (Unedited)",
                   rule('=', 50),
                   "",
                   "This file contains the raw OCR output before any post-processing fixes.",
                   "Use this to see exactly what the OCR engine produced and tune your",
                   "dictionary rules accordingly.",
                   "",
                   "Format: [index] timecode | confidence% | raw text",
                   rule('=', 50),
                   ""};
    for (const auto &[index, sub] : subtitles_) {
        std::string shown; // on one line: a line break as the two characters \n
        for (char c : sub.as_read()) shown += c == '\n' ? std::string("\\n") : std::string(1, c);
        lines.push_back("[" + number4(sub.index) + "] " + sub.start_time + " -> " + sub.end_time + " | " +
                        std::format("{:5.1f}", sub.confidence) + "% | " + shown);
    }
    lines.insert(lines.end(), {"", "", rule('=', 50), "Detailed View (with line breaks preserved)", rule('=', 50), ""});
    for (const auto &[index, sub] : subtitles_) {
        lines.insert(lines.end(),
                     {rule('-', 50), "[" + number4(sub.index) + "] " + sub.start_time + " -> " + sub.end_time,
                      "Confidence: " + one_place(sub.confidence) + "%", "", "Raw OCR:", indented(sub.as_read())});
        if (sub.as_read() != sub.text) lines.insert(lines.end(), {"", "After fixes:", indented(sub.text)});
        lines.emplace_back("");
    }
    return joined(lines);
}

Result<void> OcrDebugger::save_all_subtitles() const {
    const std::string folder = py::path_join(debug_dir(), "all_subtitles");
    if (const auto made = make_folder(folder); !made) return made;
    Lines lines = {"All Subtitles - Raw Verification",
                   rule('=', 50),
                   "",
                   "All subtitle images and their OCR output for manual verification.",
                   "Compare the images against the raw_ocr.txt output to check accuracy.",
                   ""};
    for (const auto &[index, sub] : subtitles_) {
        lines.insert(lines.end(),
                     {rule('-', 50), "Index: " + std::to_string(sub.index),
                      "Time: " + sub.start_time + " -> " + sub.end_time,
                      "Confidence: " + one_place(sub.confidence) + "%", "Image: sub_" + number4(sub.index) + ".png", "",
                      "Raw OCR:", indented(sub.as_read())});
        if (sub.as_read() != sub.text) lines.insert(lines.end(), {"", "After fixes:", indented(sub.text)});
        lines.emplace_back("");
        if (const auto written = save_picture(sub, folder); !written) return written;
    }
    return write_text(py::path_join(folder, "all_subtitles.txt"), joined(lines));
}

Result<void> OcrDebugger::save_unknown_words() const {
    const std::string folder = py::path_join(debug_dir(), "unknown_words");
    if (const auto made = make_folder(folder); !made) return made;
    Lines lines = {"Unknown Words Debug",
                   rule('=', 50),
                   "",
                   "Subtitles containing words not in dictionary.",
                   "Check if these are actual errors or valid words (names, romaji, etc.)",
                   ""};
    for (const int64_t index : unknown_word_indices_) {
        const Subtitle &sub = subtitles_.at(index);
        std::string words;
        for (size_t i = 0; i < sub.unknown_words.size(); ++i) words += (i ? ", " : "") + sub.unknown_words[i];
        lines.insert(lines.end(),
                     {rule('-', 50), "Index: " + std::to_string(sub.index),
                      "Time: " + sub.start_time + " -> " + sub.end_time,
                      "Confidence: " + one_place(sub.confidence) + "%", "Image: sub_" + number4(sub.index) + ".png", "",
                      "OCR Text:", indented(sub.text), "", "Unknown words: " + words, ""});
        if (const auto written = save_picture(sub, folder); !written) return written;
    }
    return write_text(py::path_join(folder, "unknown_words.txt"), joined(lines));
}

Result<void> OcrDebugger::save_fixes() const {
    const std::string folder = py::path_join(debug_dir(), "fixes_applied");
    if (const auto made = make_folder(folder); !made) return made;
    Lines lines = {"Fixes Applied Debug",
                   rule('=', 50),
                   "",
                   "Subtitles where post-processing fixes were applied.",
                   "Review to see if fixes are correct or if OCR needs improvement.",
                   ""};
    for (const int64_t index : fix_indices_) {
        const Subtitle &sub = subtitles_.at(index);
        lines.insert(lines.end(), {rule('-', 50), "Index: " + std::to_string(sub.index),
                                   "Time: " + sub.start_time + " -> " + sub.end_time,
                                   "Confidence: " + one_place(sub.confidence) + "%",
                                   "Image: sub_" + number4(sub.index) + ".png", ""});
        if (sub.original_text && !sub.original_text->empty())
            lines.insert(lines.end(), {"Original OCR:", indented(*sub.original_text), ""});
        lines.insert(lines.end(), {"After fixes:", indented(sub.text), "", "Fixes applied:"});
        for (const auto &[name, description] : sub.fixes_applied) lines.push_back("  - " + name + ": " + description);
        lines.emplace_back("");
        if (const auto written = save_picture(sub, folder); !written) return written;
    }
    return write_text(py::path_join(folder, "fixes_applied.txt"), joined(lines));
}

Result<void> OcrDebugger::save_low_confidence() const {
    const std::string folder = py::path_join(debug_dir(), "low_confidence");
    if (const auto made = make_folder(folder); !made) return made;
    Lines lines = {"Low Confidence Debug",
                   rule('=', 50),
                   "",
                   "Subtitles with confidence below " + py::repr_float(low_confidence_threshold_) + "%.",
                   "These likely have OCR errors that need manual review.",
                   ""};
    // the least sure first; among equally sure ones, in the order of their numbers
    std::vector<int64_t> order(low_confidence_indices_.begin(), low_confidence_indices_.end());
    std::ranges::stable_sort(
        order, [&](int64_t a, int64_t b) { return subtitles_.at(a).confidence < subtitles_.at(b).confidence; });
    for (const int64_t index : order) {
        const Subtitle &sub = subtitles_.at(index);
        lines.insert(lines.end(),
                     {rule('-', 50), "Index: " + std::to_string(sub.index),
                      "Time: " + sub.start_time + " -> " + sub.end_time,
                      "Confidence: " + one_place(sub.confidence) + "%", "Image: sub_" + number4(sub.index) + ".png", "",
                      "OCR Text:", indented(sub.text), ""});
        if (const auto written = save_picture(sub, folder); !written) return written;
    }
    return write_text(py::path_join(folder, "low_confidence.txt"), joined(lines));
}

Result<void> OcrDebugger::save_line_images(const std::map<int64_t, RgbImage> &images, const char *name) const {
    const std::string folder = py::path_join(debug_dir(), name);
    if (const auto made = make_folder(folder); !made) return made;
    for (const auto &[index, image] : images)
        if (const auto written = write_picture(py::path_join(folder, "sub_" + number4(index) + ".png"), image);
            !written)
            return written;
    return {};
}

Result<void> OcrDebugger::save_verification() const {
    const std::string base = py::path_join(debug_dir(), "pixel_verification");
    if (const auto made = make_folder(base); !made) return made;
    const int64_t total = total_of(verification_counts_);
    Lines summary = {"Pixel Verification Summary",
                     rule('=', 50),
                     "",
                     "Total subtitles verified: " + std::to_string(total),
                     "",
                     std::format("  {:<15} {:>6}  {:>8}", "Status", "Count", "%"),
                     "  " + rule('-', 15) + " " + rule('-', 6) + "  " + rule('-', 8)};
    for (const char *status : kStatuses) {
        const int64_t count = count_of(verification_counts_, status);
        const std::string share =
            std::format("{:.2f}%", static_cast<double>(count) / static_cast<double>(std::max<int64_t>(total, 1)) * 100);
        summary.push_back(std::format("  {:<15} {:>6}  {:>8}", status, count, share));
    }
    summary.insert(summary.end(), {"", "Status definitions:", "  clean        — paddle lines cover all visible pixels",
                                   "  empty        — no pixels at all (blank sub / timing marker)",
                                   "  paddle_empty — paddle returned nothing but pixels exist",
                                   "  outside      — pixels found outside all paddle bboxes",
                                   "  bleed        — outside pixels touch a paddle bbox edge (character overflow)"});
    if (const auto written = write_text(py::path_join(base, "verification_summary.txt"), joined(summary)); !written)
        return written;

    for (const char *status : {"paddle_empty", "outside", "bleed"}) {
        std::vector<std::pair<int64_t, const Verification *>> caught;
        for (const auto &[index, result] : verification_results_)
            if (result.status == status) caught.emplace_back(index, &result);
        if (caught.empty()) continue;
        std::ranges::sort(caught, {}, &std::pair<int64_t, const Verification *>::first);
        const std::string folder = py::path_join(base, status);
        if (const auto made = make_folder(folder); !made) return made;
        Lines lines = {std::string("Verification: ") + status, rule('=', 50), "Count: " + std::to_string(caught.size()),
                       ""};
        for (const auto &[index, result] : caught) {
            const auto sub = subtitles_.find(index);
            lines.insert(lines.end(), {rule('-', 50), "Index: " + std::to_string(index)});
            if (sub != subtitles_.end())
                lines.insert(lines.end(), {"Time: " + sub->second.start_time + " -> " + sub->second.end_time,
                                           "Text: " + sub->second.text});
            for (const auto &[key, value] : result->details) lines.push_back("  " + key + ": " + std::to_string(value));
            lines.emplace_back("");
            if (sub != subtitles_.end())
                if (const auto written = save_picture(sub->second, folder); !written) return written;
            if (const auto paddle = paddle_line_images_.find(index); paddle != paddle_line_images_.end())
                if (const auto written =
                        write_picture(py::path_join(folder, "sub_" + number4(index) + "_paddle.png"), paddle->second);
                    !written)
                    return written;
        }
        if (const auto written = write_text(py::path_join(folder, std::string(status) + ".txt"), joined(lines));
            !written)
            return written;
    }
    return {};
}

Result<void> OcrDebugger::save_grouping() const {
    const std::string base = py::path_join(debug_dir(), "grouping");
    if (const auto made = make_folder(base); !made) return made;
    py::JsonWriter w(/*ensure_ascii=*/true); // json.dump as it comes: other characters as \uXXXX
    w.open('{');
    for (const auto &[index, groups] : grouping_data_) {
        w.key(std::to_string(index));
        w.open('[');
        for (const DebugGroup &group : groups) {
            w.item();
            w.open('{');
            w.key("zone"), w.text(group.zone);
            w.key("line_count"), w.whole(group.line_count);
            w.key("line_ids"), w.wholes(group.line_ids);
            w.key("bbox"), w.wholes(group.bbox);
            w.key("confidence"), w.number(group.confidence);
            w.key("reasons"), w.texts(group.reasons);
            w.close('}');
        }
        w.close(']');
    }
    w.close('}');
    if (const auto written = write_text(py::path_join(base, "grouping_detail.json"), w.out); !written) return written;

    Lines lines = {"Region Grouping Detail",
                   rule('=', 60),
                   "",
                   "Total subs with grouping: " + std::to_string(grouping_data_.size()),
                   "Total regions: " + std::to_string(total_of(grouping_counts_)),
                   "  bot: " + std::to_string(count_of(grouping_counts_, "bot")),
                   "  top: " + std::to_string(count_of(grouping_counts_, "top")),
                   "  pos: " + std::to_string(count_of(grouping_counts_, "pos")),
                   ""};
    std::vector<const std::pair<int64_t, std::vector<DebugGroup>> *> by_index;
    for (const auto &entry : grouping_data_) by_index.push_back(&entry);
    std::ranges::sort(by_index, {}, [](const auto *entry) { return entry->first; });
    int64_t multi = 0;
    for (const auto *entry : by_index)
        for (const DebugGroup &group : entry->second) multi += group.line_count >= 2;
    lines.insert(lines.end(), {"Multi-line regions (2+ lines): " + std::to_string(multi), ""});
    for (const auto *entry : by_index) {
        const std::vector<DebugGroup> &groups = entry->second;
        int64_t total_lines = 0;
        for (const DebugGroup &group : groups) total_lines += group.line_count;
        if (total_lines <= 1 && groups.size() <= 1) { // one line in one group: on one line
            if (!groups.empty())
                lines.push_back("[" + number4(entry->first) + "] " + groups[0].zone +
                                " 1L bbox=" + list_text(groups[0].bbox));
            continue;
        }
        lines.push_back("[" + number4(entry->first) + "] " + std::to_string(total_lines) + "L \xE2\x86\x92 " +
                        std::to_string(groups.size()) + "R:");
        for (const DebugGroup &group : groups) {
            lines.push_back("  " + group.zone + ": " + std::to_string(group.line_count) +
                            "L ids=" + list_text(group.line_ids) + " bbox=" + list_text(group.bbox) +
                            " conf=" + std::format("{:.2f}", group.confidence));
            for (const std::string &reason : group.reasons) lines.push_back("    " + reason);
        }
    }
    return write_text(py::path_join(base, "grouping_summary.txt"), joined(lines));
}

Result<void> OcrDebugger::save_pgs_objects() const {
    const std::string base = py::path_join(debug_dir(), "pgs_objects");
    if (const auto made = make_folder(base); !made) return made;
    py::JsonWriter w(/*ensure_ascii=*/true);
    std::vector<std::pair<std::string, int64_t>> zone_counts = {{"bot", 0}, {"top", 0}, {"pos", 0}};
    int64_t total = 0;
    w.open('{');
    for (const auto &[index, objects] : pgs_object_data_) {
        w.key(std::to_string(index));
        w.open('[');
        for (const DebugPgsObject &entry : objects) {
            w.item();
            w.open('{');
            w.key("pgs_x"), w.whole(entry.object.pgs_x);
            w.key("pgs_y"), w.whole(entry.object.pgs_y);
            w.key("obj_w"), w.whole(entry.object.obj_w);
            w.key("obj_h"), w.whole(entry.object.obj_h);
            w.key("zone"), w.text(entry.zone);
            w.close('}');
            if (const auto count = std::ranges::find(zone_counts, entry.zone, &std::pair<std::string, int64_t>::first);
                count != zone_counts.end())
                ++count->second;
            ++total;
        }
        w.close(']');
    }
    w.close('}');
    if (const auto written = write_text(py::path_join(base, "pgs_objects.json"), w.out); !written) return written;
    const Lines lines = {"PGS Object Classification",
                         rule('=', 60),
                         "",
                         "Total display sets with objects: " + std::to_string(pgs_object_data_.size()),
                         "Total objects: " + std::to_string(total),
                         "  bot: " + std::to_string(count_of(zone_counts, "bot")),
                         "  top: " + std::to_string(count_of(zone_counts, "top")),
                         "  pos: " + std::to_string(count_of(zone_counts, "pos"))};
    return write_text(py::path_join(base, "pgs_objects_summary.txt"), joined(lines));
}

Result<void> OcrDebugger::save() const {
    if (!enabled_ || subtitles_.empty()) return {};
    if (const auto made = make_folder(debug_dir()); !made) return made;
    if (const auto done = write_text(py::path_join(debug_dir(), "summary.txt"), summary_text()); !done) return done;
    if (const auto done = write_text(py::path_join(debug_dir(), "raw_ocr.txt"), raw_ocr_text()); !done) return done;
    if (const auto done = save_all_subtitles(); !done) return done;
    if (!unknown_word_indices_.empty())
        if (const auto done = save_unknown_words(); !done) return done;
    if (!fix_indices_.empty())
        if (const auto done = save_fixes(); !done) return done;
    if (!low_confidence_indices_.empty())
        if (const auto done = save_low_confidence(); !done) return done;
    if (!paddle_line_images_.empty())
        if (const auto done = save_line_images(paddle_line_images_, "paddle_lines"); !done) return done;
    if (!pixel_line_images_.empty())
        if (const auto done = save_line_images(pixel_line_images_, "pixel_lines"); !done) return done;
    if (!region_images_.empty())
        if (const auto done = save_line_images(region_images_, "regions"); !done) return done;
    if (!verification_results_.empty())
        if (const auto done = save_verification(); !done) return done;
    if (!grouping_data_.empty())
        if (const auto done = save_grouping(); !done) return done;
    if (!pgs_object_data_.empty())
        if (const auto done = save_pgs_objects(); !done) return done;
    return {};
}

} // namespace vsg::ocr
