// The OCR debug folder of a track: what was read from every subtitle, what
// the fix-ups changed, which words were unknown, how the pixel check and the
// grouping went, each as a text file to read and, where there is something
// to look at, the subtitle's picture.
//
//   <base name>_ocr_debug_<timestamp>/
//     summary.txt            the counts
//     raw_ocr.txt            every subtitle's text as read, and after the fix-ups
//     all_subtitles/         every picture, with the texts
//     unknown_words/         the subtitles with a word no list knows
//     fixes_applied/         the subtitles the fix-ups changed
//     low_confidence/        the subtitles read with little confidence
//     paddle_lines/          the model's boxes drawn on the picture
//     pixel_lines/           the boxes shrunk to the pixels
//     regions/               the groups, coloured by where they go
//     pixel_verification/    the pixel check: a summary, and what it caught
//     grouping/              every subtitle's groups, as JSON and as text
//     pgs_objects/           a Blu-ray track's objects and their zones
//     pgs_crops/             its objects as pictures, when asked for
//
// Port of python/vsg_core/subtitles/ocr/debug.py (OCRDebugger). The text and
// JSON files are the Python app's byte for byte; the pictures hold the same
// pixels (see png.h and annotate.h).
//
// Nothing is kept when the debugger is not enabled, as in the Python app.
// That includes its counts of the pixel check, which the report and the
// job's final audit read (see "Set aside for later" in the plan).

#ifndef VSG_OCR_DEBUG_H
#define VSG_OCR_DEBUG_H

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/error.h"
#include "ocr/annotate.h"
#include "ocr/reading.h"
#include "subtitles/image_subs.h"

namespace vsg::ocr {

// A group as the debug folder records it.
struct DebugGroup {
    std::string zone;
    int64_t line_count = 0;
    std::vector<int64_t> line_ids;
    std::vector<int64_t> bbox; // left, top, right, bottom
    double confidence = 0.0;   // to three places
    std::vector<std::string> reasons;
};

struct DebugPgsObject {
    subtitles::PgsObject object;
    std::string zone;
};

class OcrDebugger {
  public:
    OcrDebugger(std::string logs_dir, std::string base_name, std::string timestamp, bool enabled,
                double low_confidence_threshold = 60.0);

    bool enabled() const { return enabled_; }
    std::string debug_dir() const;

    // `text`: after the fix-ups (the text as read until set_processed_text gives the fixed one).
    void add_subtitle(int64_t index, const std::string &start_time, const std::string &end_time,
                      const std::string &text, double confidence, const subtitles::RgbaImage *image,
                      const std::optional<std::string> &raw_ocr_text = std::nullopt);
    void set_processed_text(int64_t index, const std::string &text);
    void add_unknown_word(int64_t index, const std::string &word);
    void add_fix(int64_t index, const std::string &fix_name, const std::string &description,
                 const std::string &original_text);
    void add_paddle_line_image(int64_t index, RgbImage image);
    void add_pixel_line_image(int64_t index, RgbImage image);
    void add_region_image(int64_t index, RgbImage image);
    void add_verification_result(int64_t index, const std::string &status,
                                 const std::vector<std::pair<std::string, int64_t>> &details = {});
    // A picture whose text came from the second question to the model. Counted even when not enabled, as the Python app
    // does.
    void count_recovered();
    void add_grouping_data(int64_t index, std::vector<DebugGroup> groups);
    void add_pgs_object_data(int64_t index, std::vector<DebugPgsObject> objects);
    // A Blu-ray subtitle's objects as pictures; written at once.
    Result<void> add_pgs_object_crops(int64_t index, const std::vector<subtitles::RgbaImage> &objects);

    // Writes the folder. Nothing when not enabled or when no subtitle was added.
    Result<void> save() const;

    // "clean", "empty", "paddle_empty", "outside", "bleed", then "paddle_empty_recovered" once one was counted
    const std::vector<std::pair<std::string, int64_t>> &verification_counts() const { return verification_counts_; }
    // "bot", "top", "pos"
    const std::vector<std::pair<std::string, int64_t>> &grouping_counts() const { return grouping_counts_; }

  private:
    struct Subtitle {
        int64_t index = 0;
        std::string start_time, end_time;
        std::string text; // after the fix-ups
        double confidence = 0.0;
        std::optional<subtitles::RgbaImage> image;
        std::optional<std::string> raw_ocr_text;
        std::vector<std::string> unknown_words;
        std::vector<std::pair<std::string, std::string>> fixes_applied; // name, description
        std::optional<std::string> original_text;

        // the text as read: raw_ocr_text, or original_text, or text, the first that is not empty
        const std::string &as_read() const;
    };
    struct Verification {
        std::string status;
        std::vector<std::pair<std::string, int64_t>> details;
    };

    std::string summary_text() const;
    std::string raw_ocr_text() const;
    Result<void> save_all_subtitles() const;
    Result<void> save_unknown_words() const;
    Result<void> save_fixes() const;
    Result<void> save_low_confidence() const;
    Result<void> save_line_images(const std::map<int64_t, RgbImage> &images, const char *folder) const;
    Result<void> save_verification() const;
    Result<void> save_grouping() const;
    Result<void> save_pgs_objects() const;
    Result<void> save_picture(const Subtitle &subtitle, const std::string &folder) const;

    std::string logs_dir_, base_name_, timestamp_;
    bool enabled_;
    double low_confidence_threshold_;

    std::map<int64_t, Subtitle> subtitles_;
    std::set<int64_t> unknown_word_indices_, fix_indices_, low_confidence_indices_;
    std::map<int64_t, RgbImage> paddle_line_images_, pixel_line_images_, region_images_;
    std::vector<std::pair<int64_t, Verification>> verification_results_; // in the order first given, as Python's dict
    std::vector<std::pair<std::string, int64_t>> verification_counts_;
    std::vector<std::pair<int64_t, std::vector<DebugGroup>>> grouping_data_;
    std::vector<std::pair<std::string, int64_t>> grouping_counts_;
    std::vector<std::pair<int64_t, std::vector<DebugPgsObject>>> pgs_object_data_;
};

} // namespace vsg::ocr

#endif
