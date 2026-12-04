#include "ocr/romaji.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <unordered_map>
#include <vector>

#include <unistd.h>

#include "base/pytext.h"
#include "base/xml.h"
#include "base/zip.h"
#include "ocr/text_files.h"
#include "ocr/word_lists.h"

namespace vsg::ocr {

namespace {

struct KanaRow {
    const char *kana, *romaji;
};
#include "ocr/romaji_tables.inc"

const std::unordered_map<std::u32string, const char *> &kana_table() {
    static const std::unordered_map<std::u32string, const char *> table = [] {
        std::unordered_map<std::u32string, const char *> made;
        for (const KanaRow &row : kKana) made.emplace(py::code_points(row.kana), row.romaji);
        return made;
    }();
    return table;
}

// The kana at a place of the text: two characters that are read as one
// before a single one (the Python code tries its longest entries first).
// How many characters it takes, 0 for none.
size_t kana_at(const std::u32string &text, size_t at, const char **romaji) {
    const auto &table = kana_table();
    for (const size_t length : {size_t{2}, size_t{1}}) {
        if (at + length > text.size()) continue;
        if (const auto found = table.find(text.substr(at, length)); found != table.end()) {
            *romaji = found->second;
            return length;
        }
    }
    return 0;
}

// f"{n:,}"
std::string with_commas(int64_t n) {
    std::string digits = std::to_string(n);
    for (size_t at = digits.size(); at > 3;) digits.insert(at -= 3, ",");
    return digits;
}

bool exists(const std::string &path) {
    std::error_code error;
    return std::filesystem::exists(path, error);
}

} // namespace

std::string kana_to_romaji(std::string_view utf8) {
    const std::u32string text = py::code_points(utf8);
    // The Python code gathers pieces in a list and looks at the last of
    // them for a long vowel mark; a piece may be empty.
    std::string out, last;
    bool any = false;
    const auto add = [&](std::string piece) {
        out += piece;
        last = std::move(piece);
        any = true;
    };
    for (size_t i = 0; i < text.size();) {
        const char *romaji = nullptr;
        const size_t length = kana_at(text, i, &romaji);
        if (length == 0) {
            add(py::utf8(text.substr(i, 1)));
            ++i;
            continue;
        }
        const char32_t kana = text[i];
        if (length == 1 && (kana == U'っ' || kana == U'ッ') && i + 1 < text.size()) {
            // a small tsu: the first letter of what follows, once more
            const char *next = nullptr;
            if (kana_at(text, i + 1, &next) != 0 && *next) add(std::string(1, *next));
        } else if (length == 1 && kana == U'ー' && any) {
            // a long vowel mark: the vowel the last piece ends with, once more
            if (!last.empty() && std::string_view("aeiou").find(last.back()) != std::string_view::npos)
                add(std::string(1, last.back()));
        } else {
            add(romaji);
        }
        i += length;
    }
    return out;
}

std::optional<std::string> romaji_word(std::string_view romaji) {
    const std::u32string letters = py::code_points(romaji);
    if (letters.size() < 3) return std::nullopt;
    for (const char32_t c : letters)
        if (!py::is_alpha(c)) return std::nullopt;
    return py::lower(romaji);
}

Result<JmdictWords> read_jmdict(const std::string &path, const std::function<void(int64_t)> &on_entries) {
    JmdictWords out;
    XmlStream stream("entry", [&](const XmlElement &entry) {
        ++out.entries;
        for (const XmlElement *reading : entry.iter("r_ele")) {
            const XmlElement *kana = reading->find("reb");
            if (!kana || kana->text.empty()) continue;
            if (auto word = romaji_word(kana_to_romaji(py::strip(kana->text)))) out.words.insert(std::move(*word));
        }
        if (on_entries && out.entries % 10000 == 0) on_entries(out.entries);
    });
    Result<void> fed;
    if (path.ends_with(".gz")) {
        const Result<void> read = read_gzip(path, [&](std::string_view bytes) {
            fed = stream.feed(bytes);
            return fed.has_value();
        });
        // (a fault of the document found before the file's own is the one said)
        if (!fed) return std::unexpected(fed.error());
        if (!read) return std::unexpected(read.error());
    } else {
        const std::optional<std::string> bytes = read_bytes(path);
        if (!bytes) return fail(Msg::XmlUnreadable, std::format("{} cannot be opened", path));
        fed = stream.feed(*bytes);
        if (!fed) return std::unexpected(fed.error());
    }
    if (auto ended = stream.feed({}, /*last=*/true); !ended) return std::unexpected(ended.error());
    return out;
}

std::set<std::string> romaji_extra_words() {
    return std::set<std::string>(std::begin(kRomajiExtra), std::end(kRomajiExtra));
}

std::vector<std::string> jmdict_addresses() {
    // (the Python code's two, the https one first)
    return {"https://www.edrdg.org/pub/Nihongo/JMdict_e.gz", "http://ftp.edrdg.org/pub/Nihongo/JMdict_e.gz"};
}

std::string romaji_list_path(const std::string &config_dir) {
    return py::path_join(config_dir, "romaji_dictionary.txt");
}

std::string jmdict_path(const std::string &config_dir) {
    return py::path_join(config_dir, "JMdict_e.gz");
}

bool save_romaji_list(const std::string &config_dir, const std::set<std::string> &words) {
    std::string text = std::format("# Romaji Dictionary - Japanese words in romanized form\n"
                                   "# Generated from JMdict - {} words\n"
                                   "# https://www.edrdg.org/jmdict/j_jmdict.html\n\n",
                                   words.size());
    for (const std::string &word : words) text += word + "\n";
    // written beside the old list and then put in its place
    const std::string path = romaji_list_path(config_dir);
    const std::string part = std::format("{}.{}.part", path, getpid());
    std::error_code error;
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    if (out) std::filesystem::rename(part, path, error);
    if (!out || error) {
        std::filesystem::remove(part, error);
        return false;
    }
    return true;
}

RomajiStatus romaji_status(const std::string &config_dir) {
    RomajiStatus status;
    status.list_path = romaji_list_path(config_dir);
    status.list_exists = exists(status.list_path);
    status.jmdict_cached = exists(jmdict_path(config_dir));
    if (status.list_exists) {
        // (a list that is not UTF-8 all through counts for no words)
        bool failed = false;
        std::set<std::string> words;
        for (const std::string &line : text_lines(status.list_path, &failed)) {
            const std::string word = py::strip(line);
            if (!word.empty() && !word.starts_with('#')) words.insert(py::lower(word));
        }
        status.words = failed ? 0 : static_cast<int64_t>(words.size());
    }
    if (status.list_exists && status.words > 0) {
        status.state = "ready";
        status.status = "Ready";
        status.button = "Update Dictionary";
    } else if (status.list_exists) {
        status.state = "empty";
        status.status = "Empty (needs rebuild)";
        status.button = "Build Dictionary";
    } else {
        status.state = "none";
        status.status = "Not built yet";
        status.button = "Build Dictionary (Download JMdict)";
    }
    status.word_count = with_commas(status.words);
    status.cache = status.jmdict_cached ? "Cached" : "Not downloaded";
    // what the word list named Romaji is used for (the first of that name, in the order the lists are asked)
    status.validation = "Not configured";
    std::vector<WordListConfig> lists = ValidationManager(config_dir).load_config();
    std::stable_sort(lists.begin(), lists.end(),
                     [](const WordListConfig &a, const WordListConfig &b) { return a.order < b.order; });
    for (const WordListConfig &list : lists) {
        if (list.name != "Romaji") continue;
        status.validation.clear();
        if (list.validates_known) status.validation += "Validates, ";
        if (list.protects_from_fix) status.validation += "Protects, ";
        status.validation += list.accepts_as_fix_result ? "Accept Fix" : "No Fix Accept";
        break;
    }
    return status;
}

RomajiBuilt build_romaji_list(const std::string &config_dir, const RomajiProgress &progress) {
    const auto say = [&](const std::string &status, int64_t current) {
        if (progress) progress(status, current, 0);
    };
    say("Parsing JMdict...", 0);
    Result<JmdictWords> read = read_jmdict(
        jmdict_path(config_dir), [&](int64_t entries) { say(std::format("Parsing... {} entries", entries), entries); });
    if (!read) return {false, "Error: " + read.error().text};
    for (std::string word : romaji_extra_words()) read->words.insert(std::move(word));
    say("Saving dictionary...", 0);
    if (!save_romaji_list(config_dir, read->words)) return {false, "Failed to save dictionary"};
    return {true, std::format("Built romaji dictionary with {} words", read->words.size())};
}

} // namespace vsg::ocr
