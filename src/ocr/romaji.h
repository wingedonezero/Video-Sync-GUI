// The romaji list of the OCR folder (romaji_dictionary.txt): Japanese words
// written in Latin letters, so that an OCR run does not report "sugoi" or
// "arigatou" as unknown. It is made from JMdict, the Japanese dictionary of
// the Electronic Dictionary Research and Development Group: every reading
// of every entry (written in kana) is turned into Latin letters.
//
// Port of python/vsg_core/subtitles/ocr/romaji_dictionary.py (KanaToRomaji,
// JMdictParser, RomajiDictionary but for its download) and of what the
// Romaji tab of python/vsg_qt/ocr_dictionary_dialog/ui.py shows.

#ifndef VSG_OCR_ROMAJI_H
#define VSG_OCR_ROMAJI_H

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"

namespace vsg::ocr {

// Kana as Latin letters (Hepburn, as the Python table has it): "がっこう" is
// "gakkou", "コーヒー" "koohii". A small tsu doubles the first letter of
// what follows it, a long vowel mark repeats the vowel before it; what is
// no kana stays as it is.
std::string kana_to_romaji(std::string_view text);
// The word a reading gives once it is in Latin letters: in lower case, or
// nothing when it is no word for the list (not letters alone, or shorter
// than three characters).
std::optional<std::string> romaji_word(std::string_view romaji);

struct JmdictWords {
    std::set<std::string> words;
    int64_t entries = 0;
};
// A JMdict file's readings as words: of every <entry>, wherever it stands,
// every <r_ele> inside it, and of that its first <reb>. A file whose name
// ends ".gz" is unpacked as it is read. `on_entries` is told every 10,000
// entries how many there were. Fails with GzipUnreadable or XmlUnreadable
// (the XML fault in the words Python gives it: "mismatched tag: line 4,
// column 23").
Result<JmdictWords> read_jmdict(const std::string &path, const std::function<void(int64_t)> &on_entries = {});
// The words every list gets beside JMdict's (particles, name endings,
// words often heard in anime).
std::set<std::string> romaji_extra_words();

// Where the JMdict file is fetched from, in the order they are tried: the
// project's own two servers (the English-only edition, the smaller one).
std::vector<std::string> jmdict_addresses();
// The list file's name, and the name the JMdict file is kept under.
std::string romaji_list_path(const std::string &config_dir);
std::string jmdict_path(const std::string &config_dir);
// The list written: three comment lines, an empty line, the words in order,
// each on a line. The new file is put in the old one's place whole.
bool save_romaji_list(const std::string &config_dir, const std::set<std::string> &words);

// What the Romaji tab shows.
struct RomajiStatus {
    bool list_exists = false;
    int64_t words = 0;          // the list's words (each once, in lower case)
    bool jmdict_cached = false; // the JMdict file is in the folder
    std::string state;          // "ready", "empty" (a list with no words), "none"
    std::string status;         // "Ready", "Empty (needs rebuild)", "Not built yet"
    std::string button;         // what the build button says for that
    std::string word_count;     // "203,828"
    std::string list_path;
    std::string cache;      // "Cached", "Not downloaded"
    std::string validation; // what the Romaji word list is used for: "Validates, Protects, No Fix Accept"
};
RomajiStatus romaji_status(const std::string &config_dir);

struct RomajiBuilt {
    bool ok = false;
    std::string message; // "Built romaji dictionary with 203828 words", or why not
};
// How far a build is: what it is doing, and where a count is known how many of how many (0 of 0: not known).
using RomajiProgress = std::function<void(const std::string &status, int64_t current, int64_t total)>;
// The list made from the JMdict file of the folder (which must be there:
// fetching it is the caller's): read, the extra words added, written.
RomajiBuilt build_romaji_list(const std::string &config_dir, const RomajiProgress &progress = {});

} // namespace vsg::ocr

#endif
