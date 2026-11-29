// The user's own files of the OCR folder: the replacement rules
// (replacements.json), the user dictionary and the names list.
//
// Port of the reading half of python/vsg_core/subtitles/ocr/dictionaries.py
// (OCRDictionaries: _ensure_defaults, load_replacements, _load_wordlist).
// Its other half, changing these files (add, remove, import, export, the
// backups), belongs to the dictionary editor of the GUI and comes with it.

#ifndef VSG_OCR_DICTIONARIES_H
#define VSG_OCR_DICTIONARIES_H

#include <set>
#include <string>
#include <vector>

#include "ocr/note.h"

namespace vsg::ocr {

// One rule of replacements.json.
struct ReplacementRule {
    std::string pattern;
    std::string replacement;
    // "literal" (anywhere in the text), "word" (a whole word), "word_start",
    // "word_end", "word_middle" (inside a word only), "regex"
    std::string rule_type = "literal";
    bool confidence_gated = false; // applied only to a line read with low confidence
    bool enabled = true;
    std::string description;
};

// The files a fresh OCR folder gets: an empty rule file, and the two word
// lists with their comment lines. The folder is made when it is missing;
// a file that is there is left alone.
void ensure_default_files(const std::string &config_dir, Notes *notes = nullptr);

// replacements.json's rules, in the file's order. No rules when the file is
// missing or cannot be read (a note says so).
std::vector<ReplacementRule> load_replacements(const std::string &config_dir, Notes *notes = nullptr);

// A word list as written, one word a line ("#" starts a comment): the user
// dictionary, the names. Empty when the file is not UTF-8.
std::set<std::string> load_plain_wordlist(const std::string &path, Notes *notes = nullptr);

} // namespace vsg::ocr

#endif
