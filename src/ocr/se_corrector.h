// Subtitle Edit's OCR fixes applied to one line of text: the rules read by
// subtitle_edit.h, in the order the Python app applies them.
//
//   whole line -> line starts -> line ends -> parts of a line -> parts of a
//   word (the "always" kind) -> regular expressions
// and then, only with a spell checker, word by word: a word that no word
// list protects is looked up in the whole-word rules and then tried against
// the part-of-word rules, and a change is kept only when a word list accepts
// what it makes.
//
// Port of SubtitleEditCorrector and WordSplitter of
// python/vsg_core/subtitles/ocr/subtitle_edit.py.

#ifndef VSG_OCR_SE_CORRECTOR_H
#define VSG_OCR_SE_CORRECTOR_H

#include <map>
#include <string>
#include <vector>

#include "base/error.h"
#include "ocr/note.h"
#include "ocr/pyregex.h"
#include "ocr/spell.h"
#include "ocr/subtitle_edit.h"
#include "ocr/word_lists.h"

namespace vsg::ocr {

class SeCorrector {
  public:
    // `spell_checker` (may be null: then nothing is done word by word) and
    // `manager` are the caller's and must outlive this. A regular expression
    // that cannot be used is left out; `notes` says which.
    SeCorrector(SeDictionaries dictionaries, const SpellChecker *spell_checker, const ValidationManager *manager,
                Notes *notes = nullptr);

    struct Fixed {
        std::string text;
        std::vector<std::string> fixes; // one entry per fix made: "whole_word: tbe -> the", "regex: ...", "word_split"
    };
    // An error when a regular expression's replacement is one Python refuses
    // or a pattern cannot be run: the Python app then leaves the line as it was.
    Result<Fixed> apply(const std::string &text) const;

    const SeDictionaries &dictionaries() const { return dictionaries_; }
    size_t regex_count() const { return regexes_.size(); }

  private:
    struct RegexRule {
        std::string pattern;
        PyRegex regex;
        std::string replacement;
    };
    bool is_protected(const std::string &word) const;
    bool is_valid_fix_result(const std::string &word) const;
    // The word fixed and what was done, or nothing.
    bool try_fix_word(const std::string &word, std::string &fixed, std::string &description) const;

    SeDictionaries dictionaries_;
    const SpellChecker *spell_checker_;
    const ValidationManager *manager_;
    std::vector<RegexRule> regexes_;
    std::map<std::string, std::string> whole_words_;
};

// "$1" in a replacement written for .NET becomes "\1", as the Python app
// rewrites it before handing it to the regular expression module (whose \d
// decides what a digit is).
std::string dollar_groups(const std::string &replacement, RegexDialect dialect);

// text.replace(from, to), with Python's meaning of an empty `from` (`to`
// goes in before every character and at the end). `count`: text.count(from).
std::string py_replace(const std::string &text, const std::string &from, const std::string &to,
                       size_t *count = nullptr);

} // namespace vsg::ocr

#endif
