// `vsg-unit ocr-dicts <request.json>`: reads OCR folders through
// src/ocr/dictionaries.h, subtitle_edit.h and word_lists.h and prints, a
// JSON object per folder, what was read and what the word lists answer for a
// list of words. tests/test_ocr_dicts.py compares that with what the Python
// app's code gave for the same folders.
//
// The request: {"words": [...], "folders": [{"path": "...", "machine": true}]}
// ("machine": also with this machine's spell checker and its other languages).

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "base/pytext.h"
#include "media/hash.h"
#include "ocr/dictionaries.h"
#include "ocr/subtitle_edit.h"
#include "ocr/text_files.h"
#include "ocr/word_lists.h"

namespace {

using nlohmann::json;
using namespace vsg::ocr;

template <class Words> json digest(const Words &words) {
    std::vector<std::string> ordered(words.begin(), words.end());
    std::sort(ordered.begin(), ordered.end());
    std::string joined;
    for (size_t i = 0; i < ordered.size(); i++) joined += (i ? "\n" : "") + ordered[i];
    vsg::media::Sha256 sum;
    sum.update(std::span(reinterpret_cast<const uint8_t *>(joined.data()), joined.size()));
    if (ordered.size() > 80) ordered.resize(5);
    return {words.size(), sum.hex(), ordered};
}

json rules_json(const std::vector<SeRule> &rules) {
    json out = json::array();
    for (const SeRule &r : rules) out.push_back({r.from_text, r.to_text, r.rule_type});
    return out;
}

json answers(const std::string &folder, const json &words, SpellChecker *spell, bool other_languages) {
    ValidationManager manager(folder);
    const std::vector<std::pair<std::string, std::string>> none;
    manager.initialize(spell, nullptr, other_languages ? nullptr : &none);
    json lists = json::array(), asked = json::array(), languages = json::array();
    for (const WordList *list : manager.word_lists())
        lists.push_back({list->config.name, list->config.source, list->config.enabled, list->config.validates_known,
                         list->config.protects_from_fix, list->config.accepts_as_fix_result, list->config.order,
                         list->config.file_path ? json(*list->config.file_path) : json(nullptr), digest(list->words)});
    for (const json &entry : words) {
        const std::string word = entry;
        const ValidationResult known = manager.is_known_word(word, /*track_stats=*/true);
        asked.push_back({word, known.is_known, known.source_name ? json(*known.source_name) : json(nullptr),
                         known.is_protected, manager.is_protected_word(word), manager.is_valid_fix_result(word)});
    }
    if (other_languages)
        for (const auto &[code, name] : ValidationManager::protection_languages())
            if (SpellChecker::exists(code)) languages.push_back(code);
    std::sort(languages.begin(), languages.end());
    const ValidationStats &stats = manager.stats();
    json by_source = json::array();
    for (const auto &[source, count] : stats.by_source) by_source.push_back({source, count});
    return {{"lists", lists},
            {"summary", manager.list_summary()},
            {"asked", asked},
            {"protection_languages", languages},
            {"stats", {stats.total_validated, by_source, stats.unknown_words, stats.summary()}}};
}

json read(const json &request, const json &words) {
    const std::string folder = request["path"];
    json made = json::object();
    std::vector<std::string> missing;
    for (const char *name : {"names.txt", "replacements.json", "user_dictionary.txt"})
        if (!file_exists(vsg::py::path_join(folder, name))) missing.emplace_back(name);
    ensure_default_files(folder);
    for (const std::string &name : missing)
        made[name] = read_bytes(vsg::py::path_join(folder, name)).value_or("(not made)");

    json rules = json::array();
    for (const ReplacementRule &r : load_replacements(folder))
        rules.push_back({r.pattern, r.replacement, r.rule_type, r.confidence_gated, r.enabled, r.description});
    const std::string se_dir = vsg::py::path_join(folder, "subtitleedit");
    const SeDictionaries se = load_se_dictionaries(se_dir, load_se_config(folder));
    json se_files = json::object();
    for (const auto &[kind, paths] : se_available_files(se_dir)) {
        se_files[kind] = json::array();
        for (const std::string &path : paths) se_files[kind].push_back(vsg::py::path_name(path));
    }
    json out = {{"rules", rules},
                {"user_words", load_plain_wordlist(vsg::py::path_join(folder, "user_dictionary.txt"))},
                {"names", load_plain_wordlist(vsg::py::path_join(folder, "names.txt"))},
                {"made", made},
                {"se_files", se_files},
                {"se",
                 {{"whole_lines", rules_json(se.whole_lines)},
                  {"partial_lines_always", rules_json(se.partial_lines_always)},
                  {"partial_lines", rules_json(se.partial_lines)},
                  {"begin_lines", rules_json(se.begin_lines)},
                  {"end_lines", rules_json(se.end_lines)},
                  {"whole_words", rules_json(se.whole_words)},
                  {"partial_words_always", rules_json(se.partial_words_always)},
                  {"partial_words", rules_json(se.partial_words)},
                  {"regex_rules", rules_json(se.regex_rules)},
                  {"names", se.names},
                  {"names_blacklist", se.names_blacklist},
                  {"no_break_after", se.no_break_after},
                  {"spell_words", se.spell_words},
                  {"interjections", se.interjections},
                  {"word_split_list", se.word_split_list},
                  {"all_valid_words", se.all_valid_words()},
                  {"replacement_count", se.replacement_count()}}}};
    out["plain"] = answers(folder, words, nullptr, false);
    if (request.value("machine", false)) {
        const auto english = SpellChecker::open("en_US");
        out["machine"] = english ? answers(folder, words, english.get(), true) : json(nullptr);
    }
    return out;
}

} // namespace

int run_ocr_dicts_cases(const char *path) {
    std::ifstream in(path);
    const json request = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    for (const json &folder : request["folders"]) std::printf("%s\n", read(folder, request["words"]).dump().c_str());
    return 0;
}
