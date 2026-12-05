// The OCR dictionary editor's rules: what its tabs show of an OCR folder,
// and what each of its buttons does to the folder's files (the replacement
// rules, the user dictionary, the names, which of Subtitle Edit's files are
// used, the word lists' settings).
//
// Port of the changing half of python/vsg_core/subtitles/ocr/dictionaries.py
// (OCRDictionaries: add, update, remove, import, export, the backups),
// save_se_config of subtitle_edit.py, save_config, reorder_word_list and
// update_word_list_config of word_lists.py, and of what the tabs of
// python/vsg_qt/ocr_dictionary_dialog/ui.py do with them (which rows they
// show, their count lines, what a picked row puts into the form, which
// message a button answers with).
//
// Nothing is held between two calls: every call reads the folder's files
// as they are. (The Python window keeps what it read when it was opened.)

#ifndef VSG_OCR_DICT_EDIT_H
#define VSG_OCR_DICT_EDIT_H

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "ocr/dictionaries.h"
#include "ocr/romaji.h"
#include "ocr/subtitle_edit.h"
#include "ocr/word_lists.h"

namespace vsg::ocr {

// What one of the Python calls answers: done or not, and its words.
struct EditAnswer {
    bool ok = false;
    std::string message;
};

// ---- replacements.json ----
// Every save keeps the file as it was beside it (replacements.json.bak) and
// puts the new one in its place whole.
bool save_replacements(const std::string &config_dir, const std::vector<ReplacementRule> &rules);
// A rule as a new last one; not when a rule has its pattern and its type.
EditAnswer add_replacement(const std::string &config_dir, const ReplacementRule &rule);
// Every rule with the pattern and the type (any type when it is empty).
EditAnswer remove_replacement(const std::string &config_dir, const std::string &pattern, const std::string &rule_type);
// The first rule with the pattern, whatever its type, becomes `rule`.
EditAnswer update_replacement(const std::string &config_dir, const std::string &old_pattern,
                              const ReplacementRule &rule);

struct ImportAnswer {
    int64_t added = 0, skipped = 0;
    std::vector<std::string> errors; // rules only: the lines that are no rule
};
// A text file's rules, one a line: pattern|replacement|type|confidence_gated
// (the last two may be left out: literal, false). "#" starts a comment.
ImportAnswer import_replacements(const std::string &config_dir, const std::string &file);
// The rules that are on, in that form.
bool export_replacements(const std::string &config_dir, const std::string &file);

// ---- the user dictionary and the names (one word a line) ----
enum class PlainList { User, Names };
// The words in the order the file is written in (by their lower case).
std::vector<std::string> plain_words(const std::string &config_dir, PlainList list);
// Every save keeps the file as it was beside it (.bak); the file's own
// comment lines are not kept.
bool save_plain_words(const std::string &config_dir, PlainList list, const std::set<std::string> &words);
// Not an empty word, and not one the list has in any case.
EditAnswer add_plain_word(const std::string &config_dir, PlainList list, const std::string &word);
// The word, in whichever case the list has it.
EditAnswer remove_plain_word(const std::string &config_dir, PlainList list, const std::string &word);
ImportAnswer import_plain_words(const std::string &config_dir, PlainList list, const std::string &file);
bool export_plain_words(const std::string &config_dir, PlainList list, const std::string &file);

// ---- subtitle_edit_config.json and ocr_config.json ----
bool save_se_config(const std::string &config_dir, const SeConfig &config);
// The lists in the order given (the file's order, not the order they are asked in).
bool save_word_lists(const std::string &config_dir, const std::vector<WordListConfig> &lists);

// ---- what the tabs show ----
// What the form holds once a row is picked.
struct RuleForm {
    std::string pattern, replacement;
    std::optional<std::string> type; // nothing: the rule's type is none of the six, the list stays as it is
    bool gated = false;
    std::string description;
};
struct RuleRow {
    bool user = true;   // one of the user's own; Subtitle Edit's cannot be changed
    std::string source; // "User", "SE"
    std::string pattern, replacement, type;
    std::string gated; // "Yes", "No"
    std::string description;
    RuleForm form;
};
struct RulesView {
    std::string filter;        // "user", "se", "all"
    std::vector<RuleRow> rows; // the user's rules, then Subtitle Edit's
    std::string count;         // "3 user rules", "11 SE rules (read-only)", "3 user + 11 SE rules"
};
struct WordsView {
    std::vector<std::string> words; // all of them
    std::vector<bool> shown;        // which of them the filter text leaves
    std::string stats;              // "12 words", "Showing 3 of 12 words"
};
struct SeFileRow {
    std::string file, type, status; // "Enabled", "Disabled"
};
struct SeView {
    std::string folder; // where Subtitle Edit's files go
    SeConfig types;
    std::vector<SeFileRow> files;
    std::string stats;
};
struct ListRow {
    std::string order, name, source, words; // as the table shows them ("1,234")
    bool validates = false, protects = false, accept = false;
};
struct ListsView {
    std::vector<ListRow> rows; // in the order the lists are asked
    std::string status;
};
// What is asked to be shown: which rules, and the texts typed into the two filters.
struct DictShow {
    std::string rules = "user";
    std::string user_filter, names_filter;
};
struct DictView {
    RulesView rules;
    WordsView user, names;
    SeView se;
    RomajiStatus romaji; // (romaji.h)
    ListsView lists;
};
// What opening the window makes when it is missing: the folder, an empty
// rule file, the two word lists, Subtitle Edit's folder.
void open_dict_folder(const std::string &config_dir);
// The folder as the window shows it (opened first: open_dict_folder).
DictView dict_view(const std::string &config_dir, const DictShow &show = {});
// The parts of it, for one tab alone (they make nothing).
// (rules_view: a filter that is none of the three shows the user's rules.)
RulesView rules_view(const std::string &config_dir, const std::string &filter);
WordsView words_view(const std::string &config_dir, PlainList list, const std::string &filter);
SeView se_view(const std::string &config_dir);
ListsView lists_view(const std::string &config_dir);

// ---- one thing done in the window ----
// A message box the window shows after it.
struct DictMessage {
    std::string kind; // "warning", "information"
    std::string title, text;
};
// A step is a JSON object; "do" names it:
//
//   add_rule      pattern, replacement, type, gated, description: the form
//                 as it is filled in, then "Add New"
//   update_rule   filter, row: the row picked (its values fill the form);
//                 pattern, ...: what is typed over them; "Update Selected"
//   delete_rule   filter, row; "Delete Selected", answered Yes
//   import_rules, export_rules   file
//   reset_rules   "Reset to Defaults", answered Yes: no rules
//   add_word      list ("user", "names"), word
//   delete_words  list, words: the words picked, in the order they go
//   import_words, export_words   list, file
//   clear_words   list
//   se_type       kind ("ocr_fix", "names", "no_break", "spell_words",
//                 "interjections", "word_split"), on
//   list_flag     row, flag ("validates", "protects", "accept"), on
//   move_list     row, up
//   reset_lists   "Reset to Defaults", answered Yes
//
// The answer: the message boxes the window shows for it. A step that is not
// one of these, lacks what it needs, or names a row that is not there, is
// an error and nothing is done.
Result<std::vector<DictMessage>> apply_dict_step(const std::string &config_dir, std::string_view step_json);

// A steps file: {"steps": [...], "show": {"rules": "all", "user_filter":
// "...", "names_filter": "..."}}, either of them or both.
struct DictRequest {
    std::vector<std::string> steps; // each a JSON text
    DictShow show;
};
Result<DictRequest> dict_request(std::string_view steps_json);

} // namespace vsg::ocr

#endif
