// The word lists of the OCR fix-ups, and the one place that says of a word
// whether it is known (not to be reported as unknown), protected (not to be
// "fixed") and good as the result of a fix.
//
// Port of python/vsg_core/subtitles/ocr/word_lists.py.
//
// The lists, in the order they are asked (settings in ocr_config.json in the
// OCR folder; these are the defaults when that file is not there):
//
//   System Dictionary   the machine's spell checker (enchant), English
//   User Dictionary     user_dictionary.txt
//   Names               names.txt
//   SE Spell Words      subtitleedit/en_US_se.xml       Subtitle Edit's lists
//   SE Names            subtitleedit/en_names.xml
//   SE Interjections    subtitleedit/en_interjections_se.xml
//   Romaji              romaji_dictionary.txt: known and protected, but
//                       never a good result of a fix
//   SE Word Split       subtitleedit/eng_WordSplitList.txt: for splitting
//                       run-together words only
//
// A word found in another language's dictionary the machine has (Italian,
// French, German, Spanish, Portuguese, Dutch) is known and protected too,
// and so is a hyphenated word whose every part is.

#ifndef VSG_OCR_WORD_LISTS_H
#define VSG_OCR_WORD_LISTS_H

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "ocr/note.h"
#include "ocr/spell.h"

namespace vsg::ocr {

struct WordListConfig {
    std::string name;
    std::string source =
        "user"; // "user", "se" (Subtitle Edit), "built" (made by the app), "system" (the spell checker)
    bool enabled = true;
    bool validates_known = true;          // its words are not reported as unknown
    bool protects_from_fix = true;        // its words are left alone by the fix-ups
    bool accepts_as_fix_result = true;    // a fix may turn a word into one of its words
    int64_t order = 100;                  // lower is asked first
    std::optional<std::string> file_path; // under the OCR folder
};

// The lists the app sets up when ocr_config.json is not there.
std::vector<WordListConfig> default_word_lists();

struct WordList {
    WordListConfig config;
    std::unordered_set<std::string> words;

    // In the list as it is written or in lower case.
    bool contains(const std::string &word) const;
};

struct ValidationResult {
    bool is_known = false;
    std::optional<std::string> source_name; // the list it was found in
    bool is_protected = false;
};

// How many words each list vouched for, and which were unknown, for the log.
struct ValidationStats {
    int64_t total_validated = 0;
    std::map<std::string, int64_t> by_source;
    std::vector<std::string> unknown_words; // each once, in the order met

    void add_validated(const std::string &source_name);
    void add_unknown(const std::string &word);
    std::string summary() const;
};

// The words of a text file, one a line (lines starting with "#" are
// comments), in lower case.
std::unordered_set<std::string> load_text_wordlist(const std::string &path, Notes *notes = nullptr);
// The text of every <word> element of a Subtitle Edit XML list, in lower case.
std::unordered_set<std::string> load_se_xml_wordlist(const std::string &path, const std::string &element_name = "word",
                                                     Notes *notes = nullptr);
// A Subtitle Edit names file: its names in lower case, without the ones its
// blacklist holds (second: the blacklist as written).
std::pair<std::unordered_set<std::string>, std::unordered_set<std::string>> load_se_names_xml(const std::string &path,
                                                                                              Notes *notes = nullptr);

// The words of a list as its settings name them: a text file, a Subtitle
// Edit names file (without its blacklist), another XML list; none for the
// spell checker's list and for a list with no file.
std::unordered_set<std::string> load_list_words(const std::string &config_dir, const WordListConfig &config,
                                                Notes *notes = nullptr);

class ValidationManager {
  public:
    // The languages whose dictionaries protect foreign words, with their names for the log.
    static const std::vector<std::pair<std::string, std::string>> &protection_languages();

    // config_dir: the OCR folder (ocr_config.json and the list files are under it).
    explicit ValidationManager(std::string config_dir);

    // initialize_validation_manager: the lists set up from ocr_config.json
    // (or the defaults) and loaded, the spell checker taken, the other
    // languages' dictionaries opened. `spell_checker` may be null; it is
    // the caller's and must outlive the manager. `languages`: the ones to
    // look for; the app's six when not given.
    void initialize(SpellChecker *spell_checker, Notes *notes = nullptr,
                    const std::vector<std::pair<std::string, std::string>> *languages = nullptr);

    std::vector<WordListConfig> load_config(Notes *notes = nullptr) const;
    void add_word_list(WordListConfig config, std::unordered_set<std::string> words);
    // The lists by their order.
    std::vector<const WordList *> word_lists() const;
    const WordList *word_list_by_name(const std::string &name) const;

    ValidationResult is_known_word(const std::string &word, bool track_stats = false);
    bool is_protected_word(const std::string &word) const;
    bool is_valid_fix_result(const std::string &word) const;

    ValidationStats &stats() { return stats_; }
    // One line per list: its order, name, word count, whether it is on, and what it is used for (V, P, A).
    std::string list_summary() const;
    const std::string &config_dir() const { return config_dir_; }

  private:
    bool spell_knows(const std::string &word) const;
    bool in_protection_languages(const std::string &word) const;

    std::string config_dir_;
    std::vector<WordList> lists_;
    SpellChecker *spell_checker_ = nullptr;
    std::vector<std::unique_ptr<SpellChecker>> protection_checkers_;
    ValidationStats stats_;
};

} // namespace vsg::ocr

#endif
