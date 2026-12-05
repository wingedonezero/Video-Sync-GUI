// The fix-ups: what is done to a line of text after the OCR model has read
// it, from the files of the OCR folder.
//
//   1. lines that are only stray capitals are dropped ("U B D N TR S A")
//   2. the user's replacement rules (replacements.json)
//   3. Subtitle Edit's OCR fixes (se_corrector.h)
//   4. the user's rules marked "only when the line was read with low
//      confidence"
//   5. the words no word list and no spell checker knows are listed (they
//      are reported, never changed)
//
// Port of python/vsg_core/subtitles/ocr/postprocess.py (OCRPostProcessor).

#ifndef VSG_OCR_POSTPROCESS_H
#define VSG_OCR_POSTPROCESS_H

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/error.h"
#include "ocr/dictionaries.h"
#include "ocr/note.h"
#include "ocr/pyregex.h"
#include "ocr/reading.h"
#include "ocr/se_corrector.h"
#include "ocr/spell.h"
#include "ocr/word_lists.h"

namespace vsg::ocr {

struct PostProcessConfig {
    bool cleanup_enabled = true; // off: nothing is changed, unknown words are still listed

    double low_confidence_threshold = 60.0;     // the confidence-gated rules apply below this
    double garbage_confidence_threshold = 35.0; // a line read with less is looked at harder

    bool enable_unambiguous_fixes = true;     // the user's rules
    bool enable_confidence_fixes = true;      // the user's confidence-gated rules
    bool enable_dictionary_validation = true; // the spell checker, and the list of unknown words
    bool enable_garbage_detection = true;
    bool enable_subtitle_edit = true;

    // false: as on a machine without enchant (no spell checker, and no other
    // languages' dictionaries protecting words); what the tests compare on every machine
    bool use_spell_checker = true;
};

class PostProcessor {
  public:
    // Reads the OCR folder (and makes the files a fresh one gets). `notes`:
    // what could not be read or used, for the log.
    explicit PostProcessor(const std::string &config_dir, PostProcessConfig config = {}, Notes *notes = nullptr);
    ~PostProcessor();
    PostProcessor(const PostProcessor &) = delete;
    PostProcessor &operator=(const PostProcessor &) = delete;

    // One line through the fix-ups. An error where the Python code raises
    // (a rule's replacement text it refuses): the pipeline then keeps the
    // line as it was read.
    Result<TextFix> process(const std::string &text, double confidence = 100.0);

    // process() as the reading code takes it (this object must outlive the function).
    TextProcessor as_text_processor();

    bool has_spell_checker() const { return spell_checker_ != nullptr; }
    bool has_se_corrector() const { return se_corrector_ != nullptr; }
    ValidationManager &validation() { return *validation_; }

  private:
    // A rule with its pattern ready; `name` is the pattern as the user wrote it.
    struct Compiled {
        std::string name;
        PyRegex regex;
        std::string replacement;
    };
    static void put(std::vector<Compiled> &into, Compiled rule);

    bool is_garbage_line(const std::string &text, double confidence = 100.0) const;
    std::string clean_garbage(const std::string &text, TextFix &result) const;
    std::string remove_garbage_fragments(const std::string &text, TextFix &result) const;
    Result<std::string> apply_replacement_rules(std::string text, TextFix &result) const;
    Result<std::string> apply_confidence_rules(std::string text, double confidence, TextFix &result) const;
    std::vector<std::string> find_unknown_words(const std::string &text);
    bool is_valid_word(const std::string &word);

    PostProcessConfig config_;
    std::unique_ptr<SpellChecker> spell_checker_;
    std::unique_ptr<ValidationManager> validation_;
    std::unique_ptr<SeCorrector> se_corrector_;

    std::vector<ReplacementRule> literal_rules_;
    std::vector<Compiled> word_rules_, word_start_rules_, word_end_rules_, regex_rules_;
    std::vector<ReplacementRule> confidence_rules_;
    std::optional<PyRegex> short_word_sequence_; // three or more one- or two-letter "words" of capitals in a row
};

} // namespace vsg::ocr

#endif
