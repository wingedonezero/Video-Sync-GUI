#include "ocr/report.h"

#include <algorithm>
#include <fstream>
#include <set>

#include "base/pyjson.h"
#include "base/pystats.h"
#include "base/pytext.h"

namespace vsg::ocr {

OcrReport::OcrReport(std::string source_file, std::string output_file, std::string timestamp, std::string language,
                     bool suggestions)
    : source_file_(std::move(source_file)), output_file_(std::move(output_file)), timestamp_(std::move(timestamp)),
      language_(std::move(language)), suggestions_(suggestions) {}

OcrReport::~OcrReport() = default;

void OcrReport::add_subtitle_result(ReportSubtitle result) {
    ++total_subtitles_;
    if (py::strip(result.text).empty())
        ++failed_subtitles_;
    else
        ++successful_subtitles_;
    if (result.confidence > 0) {
        min_confidence_ = std::min(min_confidence_, result.confidence);
        max_confidence_ = std::max(max_confidence_, result.confidence);
    }
    for (const auto &[kind, count] : result.fixes_applied) {
        const auto known = std::ranges::find(fixes_by_type_, kind, &std::pair<std::string, int64_t>::first);
        if (known == fixes_by_type_.end())
            fixes_by_type_.emplace_back(kind, count);
        else
            known->second += count;
        total_fixes_applied_ += count;
    }
    if (result.is_positioned) ++positioned_subtitles_;
    if (!result.line_regions.empty()) {
        const std::set<std::string> regions(result.line_regions.begin(), result.line_regions.end());
        if (regions.contains("top")) ++top_positioned_;
        if (regions.size() > 1) ++split_subtitles_;
    }
    subtitles_.push_back(std::move(result));
}

std::vector<std::string> OcrReport::suggestions_for(const std::string &word) {
    if (!suggestions_) return {};
    // the Python app opens the dictionary anew for every word, so the words
    // the fix-ups taught theirs for the run are not known to this one
    if (!spell_checker_looked_for_) {
        spell_checker_ = SpellChecker::open("en_US");
        spell_checker_looked_for_ = true;
    }
    if (!spell_checker_ || word.empty()) return {};
    std::vector<std::string> all = spell_checker_->suggest(word);
    if (all.size() > 5) all.resize(5);
    return all;
}

void OcrReport::add_unknown_word(const std::string &word, const std::string &context, const std::string &timestamp,
                                 double confidence) {
    for (ReportUnknownWord &known : unknown_words_) {
        if (known.word == word) {
            ++known.occurrences;
            return;
        }
    }
    unknown_words_.push_back({word, context, timestamp, confidence, 1, suggestions_for(word)});
}

void OcrReport::add_low_confidence_line(ReportLowConfidenceLine line) {
    low_confidence_lines_.push_back(std::move(line));
}

void OcrReport::finalize() {
    if (successful_subtitles_ > 0) {
        std::vector<double> sure;
        for (const ReportSubtitle &s : subtitles_)
            if (s.confidence > 0) sure.push_back(s.confidence);
        if (!sure.empty()) average_confidence_ = pystats::builtin_sum(sure) / static_cast<double>(sure.size());
    }
    std::ranges::stable_sort(unknown_words_, [](const ReportUnknownWord &a, const ReportUnknownWord &b) {
        return a.occurrences > b.occurrences;
    });
    std::ranges::stable_sort(
        low_confidence_lines_,
        [](const ReportLowConfidenceLine &a, const ReportLowConfidenceLine &b) { return a.confidence < b.confidence; });
}

std::string OcrReport::json_text() const {
    py::JsonWriter w;
    w.open('{');
    w.key("metadata");
    w.open('{');
    w.key("source_file"), w.text(source_file_);
    w.key("output_file"), w.text(output_file_);
    w.key("timestamp"), w.text(timestamp_);
    w.key("language"), w.text(language_);
    w.key("duration_seconds"), w.number(duration_seconds);
    w.close('}');
    w.key("statistics");
    w.open('{');
    w.key("total_subtitles"), w.whole(total_subtitles_);
    w.key("successful_subtitles"), w.whole(successful_subtitles_);
    w.key("failed_subtitles"), w.whole(failed_subtitles_);
    w.key("average_confidence"), w.number(py::round_digits(average_confidence_, 2));
    w.key("min_confidence"), w.number(py::round_digits(min_confidence_, 2));
    w.key("max_confidence"), w.number(py::round_digits(max_confidence_, 2));
    w.key("total_fixes_applied"), w.whole(total_fixes_applied_);
    w.key("positioned_subtitles"), w.whole(positioned_subtitles_);
    w.close('}');
    w.key("pixel_verification"), w.counts(pixel_verification);
    w.key("fixes_by_type"), w.counts(fixes_by_type_);
    w.key("unknown_words");
    w.open('[');
    for (const ReportUnknownWord &word : unknown_words_) {
        w.item();
        w.open('{');
        w.key("word"), w.text(word.word);
        w.key("context"), w.text(word.context);
        w.key("timestamp"), w.text(word.timestamp);
        w.key("confidence"), w.number(word.confidence);
        w.key("occurrences"), w.whole(word.occurrences);
        w.key("suggestions"), w.texts(word.suggestions);
        w.close('}');
    }
    w.close(']');
    w.key("low_confidence_lines");
    w.open('[');
    for (const ReportLowConfidenceLine &line : low_confidence_lines_) {
        w.item();
        w.open('{');
        w.key("text"), w.text(line.text);
        w.key("timestamp"), w.text(line.timestamp);
        w.key("confidence"), w.number(line.confidence);
        w.key("subtitle_index"), w.whole(line.subtitle_index);
        w.key("potential_issues"), w.texts(line.potential_issues);
        w.close('}');
    }
    w.close(']');
    w.key("subtitles");
    w.open('[');
    for (const ReportSubtitle &s : subtitles_) {
        w.item();
        w.open('{');
        w.key("index"), w.whole(s.index);
        w.key("timestamp_start"), w.text(s.timestamp_start);
        w.key("timestamp_end"), w.text(s.timestamp_end);
        w.key("text"), w.text(s.text);
        w.key("confidence"), w.number(s.confidence);
        w.key("was_modified"), w.truth(s.was_modified);
        w.key("fixes_applied"), w.counts(s.fixes_applied);
        w.key("unknown_words"), w.texts(s.unknown_words);
        w.key("position_x"), w.whole(s.position_x);
        w.key("position_y"), w.whole(s.position_y);
        w.key("is_positioned"), w.truth(s.is_positioned);
        w.key("line_regions"), w.texts(s.line_regions);
        w.close('}');
    }
    w.close(']');
    w.close('}');
    return std::move(w.out);
}

std::string OcrReport::summary_json() const {
    py::JsonWriter w;
    w.open('{');
    w.key("total_subtitles"), w.whole(total_subtitles_);
    w.key("successful"), w.whole(successful_subtitles_);
    w.key("failed"), w.whole(failed_subtitles_);
    w.key("average_confidence"), w.number(py::round_digits(average_confidence_, 2));
    w.key("total_fixes"), w.whole(total_fixes_applied_);
    w.key("unknown_word_count"), w.whole(static_cast<int64_t>(unknown_words_.size()));
    w.key("low_confidence_count"), w.whole(static_cast<int64_t>(low_confidence_lines_.size()));
    w.key("positioned_subtitles"), w.whole(positioned_subtitles_);
    w.key("top_unknown_words");
    w.open('[');
    for (size_t i = 0; i < unknown_words_.size() && i < 10; ++i) w.item(), w.text(unknown_words_[i].word);
    w.close(']');
    w.key("pixel_verification"), w.counts(pixel_verification);
    w.close('}');
    return std::move(w.out);
}

Result<void> OcrReport::save(const std::string &path) const {
    std::ofstream out(path, std::ios::binary);
    const std::string text = json_text();
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    if (!out) return fail(Msg::OcrReportNotWritten, "the OCR report could not be written: " + path);
    return {};
}

} // namespace vsg::ocr
