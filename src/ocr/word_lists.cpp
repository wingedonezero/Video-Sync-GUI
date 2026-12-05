#include "ocr/word_lists.h"

#include <algorithm>
#include <format>

#include <json.hpp>

#include "base/pytext.h"
#include "base/xml.h"
#include "ocr/text_files.h"

namespace vsg::ocr {

namespace {

using nlohmann::json;

// 1234567 as "1,234,567"
std::string with_commas(size_t n) {
    std::string digits = std::to_string(n);
    for (size_t at = digits.size(); at > 3; at -= 3) digits.insert(at - 3, ",");
    return digits;
}

// A Python value's truth, for a setting that is used as a yes or no whatever was written.
bool truth(const json &value) {
    if (value.is_boolean()) return value.get<bool>();
    if (value.is_null()) return false;
    if (value.is_number()) return value.get<double>() != 0;
    if (value.is_string()) return !value.get<std::string>().empty();
    return !value.empty();
}

std::vector<std::string> split_on_hyphen(const std::string &word) {
    std::vector<std::string> parts;
    size_t from = 0;
    for (size_t at = word.find('-'); at != std::string::npos; at = word.find('-', from)) {
        parts.push_back(word.substr(from, at - from));
        from = at + 1;
    }
    parts.push_back(word.substr(from));
    return parts;
}

} // namespace

std::vector<WordListConfig> default_word_lists() {
    const auto list = [](const char *name, const char *source, int64_t order, const char *file, bool known,
                         bool protects, bool accepts) {
        WordListConfig config;
        config.name = name;
        config.source = source;
        config.order = order;
        if (file) config.file_path = file;
        config.validates_known = known;
        config.protects_from_fix = protects;
        config.accepts_as_fix_result = accepts;
        return config;
    };
    return {
        list("System Dictionary", "system", 0, nullptr, true, true, true),
        list("User Dictionary", "user", 10, "user_dictionary.txt", true, true, true),
        list("Names", "user", 20, "names.txt", true, true, true),
        list("SE Spell Words", "se", 30, "subtitleedit/en_US_se.xml", true, true, true),
        list("SE Names", "se", 40, "subtitleedit/en_names.xml", true, true, true),
        list("SE Interjections", "se", 50, "subtitleedit/en_interjections_se.xml", true, true, true),
        // romaji is known, but an English line is never fixed into Japanese
        list("Romaji", "built", 60, "romaji_dictionary.txt", true, true, false),
        // only for splitting run-together words
        list("SE Word Split", "se", 70, "subtitleedit/eng_WordSplitList.txt", false, false, false),
    };
}

bool WordList::contains(const std::string &word) const {
    return words.contains(py::lower(word)) || words.contains(word);
}

void ValidationStats::add_validated(const std::string &source_name) {
    total_validated++;
    by_source[source_name]++;
}

void ValidationStats::add_unknown(const std::string &word) {
    if (std::find(unknown_words.begin(), unknown_words.end(), word) == unknown_words.end())
        unknown_words.push_back(word);
}

std::string ValidationStats::summary() const {
    if (by_source.empty()) return "0 words validated";
    std::string parts;
    for (const auto &[source, count] : by_source)
        parts += std::format("{}{} {}", parts.empty() ? "" : ", ", count, source);
    std::string out = std::format("{} words validated ({})", total_validated, parts);
    if (!unknown_words.empty()) {
        std::string preview;
        for (size_t i = 0; i < unknown_words.size() && i < 5; i++) preview += (i ? ", " : "") + unknown_words[i];
        if (unknown_words.size() > 5) preview += std::format(", ...+{} more", unknown_words.size() - 5);
        out += std::format(", {} unknown: {}", unknown_words.size(), preview);
    }
    return out;
}

std::unordered_set<std::string> load_text_wordlist(const std::string &path, Notes *notes) {
    std::unordered_set<std::string> words;
    if (!file_exists(path)) return words;
    bool failed = false;
    for (const std::string &line : text_lines(path, &failed)) {
        const std::string word = py::strip(line);
        if (!word.empty() && !word.starts_with('#')) words.insert(py::lower(word));
    }
    if (failed && notes)
        notes->push_back({LogLevel::Error, Msg::OcrListUnreadable,
                          std::format("[WordLists] Error loading {}: the file is not UTF-8 all through", path)});
    return words;
}

std::unordered_set<std::string> load_se_xml_wordlist(const std::string &path, const std::string &element_name,
                                                     Notes *notes) {
    std::unordered_set<std::string> words;
    if (!file_exists(path)) return words;
    const Result<XmlElement> root = read_xml_file(path);
    if (!root) {
        if (notes)
            notes->push_back({LogLevel::Error, Msg::XmlUnreadable,
                              std::format("[WordLists] Error loading {}: {}", path, root.error().text)});
        return words;
    }
    // every element of that name anywhere in the file
    for (const XmlElement *element : root->iter(element_name))
        if (!element->text.empty()) words.insert(py::lower(py::strip(element->text)));
    return words;
}

std::pair<std::unordered_set<std::string>, std::unordered_set<std::string>> load_se_names_xml(const std::string &path,
                                                                                              Notes *notes) {
    std::unordered_set<std::string> names, blacklist;
    if (!file_exists(path)) return {names, blacklist};
    const Result<XmlElement> root = read_xml_file(path);
    if (!root) {
        if (notes)
            notes->push_back({LogLevel::Error, Msg::XmlUnreadable,
                              std::format("[WordLists] Error loading {}: {}", path, root.error().text)});
        return {names, blacklist};
    }
    if (const XmlElement *listed = root->find("blacklist"))
        for (const XmlElement *name : listed->findall("name"))
            if (!name->text.empty()) blacklist.insert(py::strip(name->text));
    // the names stand right under the root; the blacklist's own are a level down
    for (const XmlElement *element : root->findall("name")) {
        if (element->text.empty()) continue;
        const std::string name = py::strip(element->text);
        if (!blacklist.contains(name)) names.insert(py::lower(name));
    }
    return {names, blacklist};
}

const std::vector<std::pair<std::string, std::string>> &ValidationManager::protection_languages() {
    // languages often met in anime subtitles
    static const std::vector<std::pair<std::string, std::string>> languages = {
        {"it_IT", "Italian"}, {"fr_FR", "French"},     {"de_DE", "German"},
        {"es_ES", "Spanish"}, {"pt_BR", "Portuguese"}, {"nl_NL", "Dutch"}};
    return languages;
}

ValidationManager::ValidationManager(std::string config_dir) : config_dir_(std::move(config_dir)) {}

std::vector<WordListConfig> ValidationManager::load_config(Notes *notes) const {
    const std::string path = py::path_join(config_dir_, "ocr_config.json");
    if (!file_exists(path)) return default_word_lists();
    const auto unreadable = [&](const std::string &why) {
        if (notes)
            notes->push_back(
                {LogLevel::Error, Msg::OcrListUnreadable, std::format("[WordLists] Error loading config: {}", why)});
        return default_word_lists();
    };
    const std::optional<std::string> text = read_text(path);
    if (!text) return unreadable("the file is not UTF-8 text");
    if (text->starts_with("\xEF\xBB\xBF")) return unreadable("the file starts with a byte order mark");
    const json data = json::parse(*text, nullptr, /*allow_exceptions=*/false);
    if (data.is_discarded() || !data.is_object()) return unreadable("the file is not a JSON object");
    std::vector<WordListConfig> configs;
    if (!data.contains("word_lists")) return configs;
    if (!data["word_lists"].is_array()) return unreadable("\"word_lists\" is not a list");
    for (const json &item : data["word_lists"]) {
        if (!item.is_object()) return unreadable("a word list's settings are not a JSON object");
        WordListConfig config;
        config.name = "Unknown";
        if (item.contains("name")) {
            if (!item["name"].is_string()) return unreadable("a word list's name is not text");
            config.name = item["name"].get<std::string>();
        }
        if (item.contains("source")) {
            if (!item["source"].is_string()) return unreadable("a word list's source is not text");
            config.source = item["source"].get<std::string>();
        }
        if (item.contains("enabled")) config.enabled = truth(item["enabled"]);
        if (item.contains("validates_known")) config.validates_known = truth(item["validates_known"]);
        if (item.contains("protects_from_fix")) config.protects_from_fix = truth(item["protects_from_fix"]);
        if (item.contains("accepts_as_fix_result")) config.accepts_as_fix_result = truth(item["accepts_as_fix_result"]);
        if (item.contains("order")) {
            if (!item["order"].is_number_integer()) return unreadable("a word list's order is not a whole number");
            config.order = item["order"].get<int64_t>();
        }
        if (item.contains("file_path") && !item["file_path"].is_null()) {
            if (!item["file_path"].is_string()) return unreadable("a word list's file is not text");
            config.file_path = item["file_path"].get<std::string>();
        }
        configs.push_back(std::move(config));
    }
    return configs;
}

void ValidationManager::add_word_list(WordListConfig config, std::unordered_set<std::string> words) {
    lists_.push_back({std::move(config), std::move(words)});
}

std::vector<const WordList *> ValidationManager::word_lists() const {
    std::vector<const WordList *> sorted;
    for (const WordList &list : lists_) sorted.push_back(&list);
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const WordList *a, const WordList *b) { return a->config.order < b->config.order; });
    return sorted;
}

const WordList *ValidationManager::word_list_by_name(const std::string &name) const {
    for (const WordList &list : lists_)
        if (list.config.name == name) return &list;
    return nullptr;
}

std::unordered_set<std::string> load_list_words(const std::string &config_dir, const WordListConfig &config,
                                                Notes *notes) {
    // the spell checker's own list has no words to load
    if (config.source == "system" || !config.file_path || config.file_path->empty()) return {};
    const std::string path = py::path_join(config_dir, *config.file_path);
    if (config.file_path->ends_with(".txt")) return load_text_wordlist(path, notes);
    if (py::lower(*config.file_path).find("names.xml") != std::string::npos)
        return load_se_names_xml(path, notes).first;
    if (config.file_path->ends_with(".xml")) return load_se_xml_wordlist(path, "word", notes);
    return {};
}

void ValidationManager::initialize(SpellChecker *spell_checker, Notes *notes,
                                   const std::vector<std::pair<std::string, std::string>> *languages) {
    lists_.clear();
    if (spell_checker) spell_checker_ = spell_checker;

    // the other languages' dictionaries, as many as the machine has
    protection_checkers_.clear();
    std::string loaded;
    size_t count = 0;
    for (const auto &[code, name] : languages ? *languages : protection_languages()) {
        if (!SpellChecker::exists(code)) continue;
        if (std::unique_ptr<SpellChecker> checker = SpellChecker::open(code)) {
            protection_checkers_.push_back(std::move(checker));
            loaded += std::format("{}{} ({})", count++ ? ", " : "", name, code);
        }
    }
    if (count && notes)
        notes->push_back({LogLevel::Info, Msg::None,
                          std::format("[WordLists] Loaded {} protection language(s): {}", count, loaded)});

    for (WordListConfig &config : load_config(notes)) {
        std::unordered_set<std::string> words = load_list_words(config_dir_, config, notes);
        add_word_list(std::move(config), std::move(words));
    }
    if (notes) {
        notes->push_back(
            {LogLevel::Info, Msg::None, std::format("[WordLists] Initialized {} word lists:", lists_.size())});
        notes->push_back({LogLevel::Info, Msg::None, list_summary()});
    }
}

bool ValidationManager::spell_knows(const std::string &word) const {
    return spell_checker_->check(word) || spell_checker_->check(py::lower(word));
}

bool ValidationManager::in_protection_languages(const std::string &word) const {
    for (const std::unique_ptr<SpellChecker> &checker : protection_checkers_)
        if (checker->check(word) || checker->check(py::lower(word))) return true;
    return false;
}

ValidationResult ValidationManager::is_known_word(const std::string &word, bool track_stats) {
    // the spell checker first, when its list is on
    const WordList *system = word_list_by_name("System Dictionary");
    if (system && system->config.enabled && system->config.validates_known && spell_checker_ && spell_knows(word)) {
        if (track_stats) stats_.add_validated("System");
        return {true, "System Dictionary", system->config.protects_from_fix};
    }
    for (const WordList *list : word_lists()) {
        if (!list->config.enabled || !list->config.validates_known || list->config.source == "system") continue;
        if (list->contains(word)) {
            if (track_stats) stats_.add_validated(list->config.name);
            return {true, list->config.name, list->config.protects_from_fix};
        }
    }
    // a word of another language is known, and left alone like romaji
    if (in_protection_languages(word)) {
        if (track_stats) stats_.add_validated("Foreign Language");
        return {true, "Foreign Language", true};
    }
    // "Onee-chan", "Nee-san": known when every part is
    if (word.find('-') != std::string::npos) {
        const std::vector<std::string> parts = split_on_hyphen(word);
        if (std::all_of(parts.begin(), parts.end(), [](const std::string &part) { return !part.empty(); })) {
            bool all_known = true, any_protected = false;
            for (const std::string &part : parts) {
                const ValidationResult result = is_known_word(part);
                all_known = all_known && result.is_known;
                any_protected = any_protected || result.is_protected;
            }
            if (all_known) {
                if (track_stats) stats_.add_validated("Compound");
                return {true, "Compound", any_protected};
            }
        }
    }
    if (track_stats) stats_.add_unknown(word);
    return {};
}

bool ValidationManager::is_protected_word(const std::string &word) const {
    const WordList *system = word_list_by_name("System Dictionary");
    if (system && system->config.enabled && system->config.protects_from_fix && spell_checker_ && spell_knows(word))
        return true;
    for (const WordList *list : word_lists()) {
        if (!list->config.enabled || !list->config.protects_from_fix || list->config.source == "system") continue;
        if (list->contains(word)) return true;
    }
    if (in_protection_languages(word)) return true;
    if (word.find('-') != std::string::npos) {
        const std::vector<std::string> parts = split_on_hyphen(word);
        if (std::all_of(parts.begin(), parts.end(),
                        [&](const std::string &part) { return !part.empty() && is_protected_word(part); }))
            return true;
    }
    return false;
}

bool ValidationManager::is_valid_fix_result(const std::string &word) const {
    const WordList *system = word_list_by_name("System Dictionary");
    if (system && system->config.enabled && system->config.accepts_as_fix_result && spell_checker_ && spell_knows(word))
        return true;
    for (const WordList *list : word_lists()) {
        if (!list->config.enabled || !list->config.accepts_as_fix_result || list->config.source == "system") continue;
        if (list->contains(word)) return true;
    }
    return false;
}

std::string ValidationManager::list_summary() const {
    std::string out;
    for (const WordList *list : word_lists()) {
        std::string flags;
        if (list->config.validates_known) flags += 'V';
        if (list->config.protects_from_fix) flags += 'P';
        if (list->config.accepts_as_fix_result) flags += 'A';
        if (!out.empty()) out += '\n';
        out += std::format("  [{:02d}] {}: {} words ({}) [{}]", list->config.order, list->config.name,
                           with_commas(list->words.size()), list->config.enabled ? "enabled" : "disabled",
                           flags.empty() ? "-" : flags);
    }
    return out;
}

} // namespace vsg::ocr
