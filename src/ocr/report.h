// The OCR report of a track: every event's text and what the fix-ups did to
// it, the unknown words with where each was first met and what the spell
// checker would write instead, and the totals. Saved as a JSON file beside
// the logs, and summed up for the job's report.
//
// Port of python/vsg_core/subtitles/ocr/report.py (OCRReport). The file is
// the Python app's, key for key and digit for digit.

#ifndef VSG_OCR_REPORT_H
#define VSG_OCR_REPORT_H

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/error.h"
#include "ocr/spell.h"

namespace vsg::ocr {

struct ReportUnknownWord {
    std::string word;
    std::string context;   // the start of the line it was first met in
    std::string timestamp; // that subtitle's start
    double confidence = 0.0;
    int64_t occurrences = 1;
    std::vector<std::string> suggestions; // the spell checker's first five
};

struct ReportLowConfidenceLine {
    std::string text;
    std::string timestamp;
    double confidence = 0.0;
    int64_t subtitle_index = 0;
    std::vector<std::string> potential_issues;
};

// One event of the track.
struct ReportSubtitle {
    int64_t index = 0;
    std::string timestamp_start;
    std::string timestamp_end;
    std::string text;
    double confidence = 0.0;
    bool was_modified = false;
    std::vector<std::pair<std::string, int64_t>> fixes_applied;
    std::vector<std::string> unknown_words;
    int64_t position_x = 0;
    int64_t position_y = 0;
    bool is_positioned = false;
    std::vector<std::string> line_regions;
};

class OcrReport {
  public:
    // `timestamp`: when the run began, as text (the Python app's
    // datetime.now().isoformat()). `suggestions`: whether the machine's
    // spell checker is asked what it would write for an unknown word.
    OcrReport(std::string source_file, std::string output_file, std::string timestamp, std::string language = "eng",
              bool suggestions = true);
    ~OcrReport();

    void add_subtitle_result(ReportSubtitle result);
    // A word met again only counts once more; the first meeting's line stays.
    void add_unknown_word(const std::string &word, const std::string &context, const std::string &timestamp,
                          double confidence);
    void add_low_confidence_line(ReportLowConfidenceLine line);
    // The average, and the two lists put in order (most frequent word first, least sure line first).
    void finalize();

    // The report as the JSON text the Python app saves, and that text written to a file.
    std::string json_text() const;
    Result<void> save(const std::string &path) const;
    // The short form for the job's report, as JSON text.
    std::string summary_json() const;

    double duration_seconds = 0.0;
    // "clean", "empty", "paddle_empty", "outside", "bleed", "paddle_empty_recovered": how many pictures the pixel check
    // called each
    std::vector<std::pair<std::string, int64_t>> pixel_verification;

    int64_t total_subtitles() const { return total_subtitles_; }
    int64_t total_fixes_applied() const { return total_fixes_applied_; }
    double average_confidence() const { return average_confidence_; }
    const std::vector<ReportUnknownWord> &unknown_words() const { return unknown_words_; }
    const std::vector<ReportSubtitle> &subtitles() const { return subtitles_; }

  private:
    std::vector<std::string> suggestions_for(const std::string &word);

    std::string source_file_, output_file_, timestamp_, language_;
    bool suggestions_;
    std::unique_ptr<SpellChecker> spell_checker_;
    bool spell_checker_looked_for_ = false;

    int64_t total_subtitles_ = 0, successful_subtitles_ = 0, failed_subtitles_ = 0;
    double average_confidence_ = 0.0, min_confidence_ = 100.0, max_confidence_ = 0.0;
    std::vector<ReportSubtitle> subtitles_;
    std::vector<ReportUnknownWord> unknown_words_;
    std::vector<ReportLowConfidenceLine> low_confidence_lines_;
    int64_t total_fixes_applied_ = 0;
    std::vector<std::pair<std::string, int64_t>> fixes_by_type_;
    int64_t positioned_subtitles_ = 0, top_positioned_ = 0, split_subtitles_ = 0;
};

} // namespace vsg::ocr

#endif
