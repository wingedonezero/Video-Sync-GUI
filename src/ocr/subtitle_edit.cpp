#include "ocr/subtitle_edit.h"

#include <algorithm>
#include <filesystem>
#include <format>

#include <json.hpp>

#include "base/pytext.h"
#include "ocr/text_files.h"
#include "ocr/xml.h"

namespace vsg::ocr {

namespace {

using nlohmann::json;

bool truth(const json &value) {
    if (value.is_boolean()) return value.get<bool>();
    if (value.is_null()) return false;
    if (value.is_number()) return value.get<double>() != 0;
    if (value.is_string()) return !value.get<std::string>().empty();
    return !value.empty();
}

// The root of an XML list, or nothing with a note: missing (a warning), or not well-formed (an error).
std::optional<XmlElement> open_list(const std::string &path, const char *what, Notes *notes) {
    if (!file_exists(path)) {
        if (notes)
            notes->push_back({LogLevel::Warning, Msg::OcrXmlUnreadable, std::format("{} not found: {}", what, path)});
        return std::nullopt;
    }
    Result<XmlElement> root = read_xml_file(path);
    if (!root) {
        if (notes)
            notes->push_back({LogLevel::Error, Msg::OcrXmlUnreadable,
                              std::format("XML parse error in {}: {}", path, root.error().text)});
        return std::nullopt;
    }
    return std::move(*root);
}

// The elements `element` of a section, each as a rule from its two attributes; one without a "from" is passed over.
void take(const XmlElement *section, const char *element, const char *from, const char *to, const char *type,
          std::vector<SeRule> &into) {
    if (!section) return;
    for (const XmlElement *e : section->findall(element))
        if (const std::string &from_text = e->get(from); !from_text.empty())
            into.push_back({from_text, e->get(to), type});
}

std::set<std::string> texts_of(const XmlElement &root, const char *element) {
    std::set<std::string> out;
    for (const XmlElement *e : root.findall(element))
        if (!e->text.empty()) out.insert(py::strip(e->text));
    return out;
}

} // namespace

SeConfig load_se_config(const std::string &config_dir, Notes *notes) {
    SeConfig config;
    const std::string path = py::path_join(config_dir, "subtitle_edit_config.json");
    if (!file_exists(path)) return config;
    const std::optional<std::string> text = read_text(path);
    const json data = text && !text->starts_with("\xEF\xBB\xBF")
                          ? json::parse(*text, nullptr, /*allow_exceptions=*/false)
                          : json(json::value_t::discarded);
    if (data.is_discarded() || !data.is_object()) {
        if (notes)
            notes->push_back({LogLevel::Error, Msg::OcrListUnreadable,
                              std::format("Error loading SE config: {} is not a JSON object", path)});
        return config;
    }
    const auto flag = [&](const char *key, bool &into) {
        if (data.contains(key)) into = truth(data[key]);
    };
    flag("ocr_fix_enabled", config.ocr_fix_enabled);
    flag("names_enabled", config.names_enabled);
    flag("no_break_enabled", config.no_break_enabled);
    flag("spell_words_enabled", config.spell_words_enabled);
    flag("word_split_enabled", config.word_split_enabled);
    flag("interjections_enabled", config.interjections_enabled);
    return config;
}

std::set<std::string> SeDictionaries::all_valid_words() const {
    std::set<std::string> words;
    for (const std::string &name : names)
        if (!names_blacklist.contains(name)) words.insert(name);
    words.insert(spell_words.begin(), spell_words.end());
    words.insert(interjections.begin(), interjections.end());
    words.insert(word_split_list.begin(), word_split_list.end());
    return words;
}

size_t SeDictionaries::replacement_count() const {
    return whole_lines.size() + partial_lines_always.size() + partial_lines.size() + begin_lines.size() +
           end_lines.size() + whole_words.size() + partial_words_always.size() + partial_words.size() +
           regex_rules.size();
}

std::map<std::string, std::vector<std::string>> se_available_files(const std::string &se_dir) {
    std::map<std::string, std::vector<std::string>> files = {{"ocr_fix", {}},       {"names", {}},
                                                             {"no_break", {}},      {"spell_words", {}},
                                                             {"interjections", {}}, {"word_split", {}}};
    std::error_code error;
    std::vector<std::string> paths;
    for (std::filesystem::directory_iterator it(se_dir, error), end; !error && it != end; it.increment(error))
        paths.push_back(it->path().string());
    std::sort(paths.begin(), paths.end());
    for (const std::string &path : paths) {
        const std::string name = py::lower(py::path_name(path));
        if (name.ends_with("_ocrfixreplacelist.xml"))
            files["ocr_fix"].push_back(path);
        else if (name.ends_with("_names.xml") || name == "names.xml")
            files["names"].push_back(path);
        else if (name.ends_with("_nobreakafterlist.xml"))
            files["no_break"].push_back(path);
        else if (name.ends_with("_se.xml") && name.find("interjection") == std::string::npos)
            files["spell_words"].push_back(path);
        else if (name.find("interjection") != std::string::npos && name.ends_with(".xml"))
            files["interjections"].push_back(path);
        else if (name.ends_with("_wordsplitlist.txt"))
            files["word_split"].push_back(path);
    }
    return files;
}

SeDictionaries parse_se_ocr_fix_list(const std::string &path, Notes *notes) {
    SeDictionaries result;
    const std::optional<XmlElement> root = open_list(path, "OCR fix list", notes);
    if (!root) return result;
    // each section's lines; some sections go by two element names
    take(root->find("WholeLines"), "Line", "from", "to", "whole_line", result.whole_lines);
    take(root->find("PartialLinesAlways"), "LinePart", "from", "to", "partial_line_always",
         result.partial_lines_always);
    take(root->find("PartialLinesAlways"), "WordPart", "from", "to", "partial_line_always",
         result.partial_lines_always);
    take(root->find("PartialLines"), "LinePart", "from", "to", "partial_line", result.partial_lines);
    take(root->find("PartialLines"), "WordPart", "from", "to", "partial_line", result.partial_lines);
    take(root->find("BeginLines"), "Line", "from", "to", "begin_line", result.begin_lines);
    take(root->find("BeginLines"), "Beginning", "from", "to", "begin_line", result.begin_lines);
    take(root->find("EndLines"), "Line", "from", "to", "end_line", result.end_lines);
    take(root->find("EndLines"), "Ending", "from", "to", "end_line", result.end_lines);
    take(root->find("WholeWords"), "Word", "from", "to", "whole_word", result.whole_words);
    take(root->find("PartialWordsAlways"), "WordPart", "from", "to", "partial_word_always",
         result.partial_words_always);
    take(root->find("PartialWords"), "WordPart", "from", "to", "partial_word", result.partial_words);
    take(root->find("RegularExpressions"), "Regex", "find", "replaceWith", "regex", result.regex_rules);
    take(root->find("RegularExpressions"), "RegEx", "find", "replaceWith", "regex", result.regex_rules);
    if (notes)
        notes->push_back(
            {LogLevel::Info, Msg::None,
             std::format("Loaded OCR fix list: {} rules from {}", result.replacement_count(), py::path_name(path))});
    return result;
}

std::pair<std::set<std::string>, std::set<std::string>> parse_se_names(const std::string &path, Notes *notes) {
    std::set<std::string> names, blacklist;
    const std::optional<XmlElement> root = open_list(path, "Names file", notes);
    if (!root) return {names, blacklist};
    if (const XmlElement *listed = root->find("blacklist")) blacklist = texts_of(*listed, "name");
    names = texts_of(*root, "name");
    return {names, blacklist};
}

std::set<std::string> parse_se_no_break_list(const std::string &path, Notes *notes) {
    const std::optional<XmlElement> root = open_list(path, "No break list", notes);
    return root ? texts_of(*root, "Item") : std::set<std::string>();
}

std::set<std::string> parse_se_spell_words(const std::string &path, Notes *notes) {
    const std::optional<XmlElement> root = open_list(path, "Spell words file", notes);
    return root ? texts_of(*root, "word") : std::set<std::string>();
}

std::set<std::string> parse_se_word_split_list(const std::string &path, Notes *notes) {
    std::set<std::string> words;
    if (!file_exists(path)) {
        if (notes)
            notes->push_back(
                {LogLevel::Warning, Msg::OcrListUnreadable, std::format("Word split list not found: {}", path)});
        return words;
    }
    const std::optional<std::string> text = read_text(path);
    if (!text) {
        if (notes)
            notes->push_back({LogLevel::Error, Msg::OcrListUnreadable,
                              std::format("Error loading word split list {}: the file is not UTF-8 text", path)});
        return words;
    }
    for (const std::string &line : py::splitlines(*text)) {
        const std::string word = py::strip(line);
        if (!word.empty() && !word.starts_with('#')) words.insert(word);
    }
    return words;
}

SeDictionaries load_se_dictionaries(const std::string &se_dir, const SeConfig &config, Notes *notes) {
    SeDictionaries result;
    const std::map<std::string, std::vector<std::string>> available = se_available_files(se_dir);
    const auto add = [](std::vector<SeRule> &into, const std::vector<SeRule> &more) {
        into.insert(into.end(), more.begin(), more.end());
    };
    if (config.ocr_fix_enabled)
        for (const std::string &path : available.at("ocr_fix")) {
            const SeDictionaries one = parse_se_ocr_fix_list(path, notes);
            add(result.whole_lines, one.whole_lines);
            add(result.partial_lines_always, one.partial_lines_always);
            add(result.partial_lines, one.partial_lines);
            add(result.begin_lines, one.begin_lines);
            add(result.end_lines, one.end_lines);
            add(result.whole_words, one.whole_words);
            add(result.partial_words_always, one.partial_words_always);
            add(result.partial_words, one.partial_words);
            add(result.regex_rules, one.regex_rules);
        }
    if (config.names_enabled)
        for (const std::string &path : available.at("names")) {
            const auto [names, blacklist] = parse_se_names(path, notes);
            result.names.insert(names.begin(), names.end());
            result.names_blacklist.insert(blacklist.begin(), blacklist.end());
        }
    const auto merge = [&](bool enabled, const char *kind, std::set<std::string> &into,
                           std::set<std::string> (*parse)(const std::string &, Notes *)) {
        if (!enabled) return;
        for (const std::string &path : available.at(kind)) {
            const std::set<std::string> words = parse(path, notes);
            into.insert(words.begin(), words.end());
        }
    };
    merge(config.no_break_enabled, "no_break", result.no_break_after, parse_se_no_break_list);
    merge(config.spell_words_enabled, "spell_words", result.spell_words, parse_se_spell_words);
    merge(config.interjections_enabled, "interjections", result.interjections, parse_se_spell_words); // the same form
    merge(config.word_split_enabled, "word_split", result.word_split_list, parse_se_word_split_list);
    return result;
}

} // namespace vsg::ocr
