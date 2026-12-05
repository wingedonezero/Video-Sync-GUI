// Subtitle Edit's dictionary files, as that program ships them: the list of
// OCR mistakes and what to write instead, names, words to accept, words that
// do not end a line, and words for splitting run-together text. They sit in
// the folder "subtitleedit" of the OCR folder and are told apart by their
// file names.
//
// Port of the file-reading half of
// python/vsg_core/subtitles/ocr/subtitle_edit.py (SubtitleEditParser,
// SEDictionaries, load_se_config). Applying the rules is the fix-ups' part.

#ifndef VSG_OCR_SUBTITLE_EDIT_H
#define VSG_OCR_SUBTITLE_EDIT_H

#include <map>
#include <set>
#include <string>
#include <vector>

#include "ocr/note.h"

namespace vsg::ocr {

// One line of an OCRFixReplaceList.
struct SeRule {
    std::string from_text; // for a "regex" rule: the pattern
    std::string to_text;
    // "whole_line", "partial_line_always", "partial_line", "begin_line",
    // "end_line", "whole_word", "partial_word_always", "partial_word", "regex"
    std::string rule_type;

    bool operator==(const SeRule &) const = default;
};

// Which of the files are used (subtitle_edit_config.json in the OCR folder; all when it is not there).
struct SeConfig {
    bool ocr_fix_enabled = true;
    bool names_enabled = true;
    bool no_break_enabled = true;
    bool spell_words_enabled = true;
    bool word_split_enabled = true;
    bool interjections_enabled = true;
};
SeConfig load_se_config(const std::string &config_dir, Notes *notes = nullptr);

struct SeDictionaries {
    std::vector<SeRule> whole_lines;
    std::vector<SeRule> partial_lines_always;
    std::vector<SeRule> partial_lines;
    std::vector<SeRule> begin_lines;
    std::vector<SeRule> end_lines;
    std::vector<SeRule> whole_words;
    std::vector<SeRule> partial_words_always;
    std::vector<SeRule> partial_words;
    std::vector<SeRule> regex_rules;

    std::set<std::string> names;
    std::set<std::string> names_blacklist;
    std::set<std::string> no_break_after;
    std::set<std::string> spell_words;
    std::set<std::string> interjections;
    std::set<std::string> word_split_list;

    // Every word these files vouch for: the names not blacklisted, the spell words, the interjections, the split words.
    std::set<std::string> all_valid_words() const;
    size_t replacement_count() const;
};

// The files of a folder by kind ("ocr_fix", "names", "no_break",
// "spell_words", "interjections", "word_split"), each kind's in the order of
// their names. (The Python app takes them as the file system lists them.)
std::map<std::string, std::vector<std::string>> se_available_files(const std::string &se_dir);

SeDictionaries parse_se_ocr_fix_list(const std::string &path, Notes *notes = nullptr);
// The names and the blacklist, as written.
std::pair<std::set<std::string>, std::set<std::string>> parse_se_names(const std::string &path, Notes *notes = nullptr);
std::set<std::string> parse_se_no_break_list(const std::string &path, Notes *notes = nullptr);
std::set<std::string> parse_se_spell_words(const std::string &path, Notes *notes = nullptr);
std::set<std::string> parse_se_word_split_list(const std::string &path, Notes *notes = nullptr);

// Every file of the folder that the settings allow, read and put together.
SeDictionaries load_se_dictionaries(const std::string &se_dir, const SeConfig &config = {}, Notes *notes = nullptr);

} // namespace vsg::ocr

#endif
