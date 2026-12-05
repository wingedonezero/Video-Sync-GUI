#include "ocr/dictionaries.h"

#include <filesystem>
#include <format>
#include <fstream>

#include <json.hpp>

#include "base/pytext.h"
#include "ocr/text_files.h"

namespace vsg::ocr {

namespace {

using nlohmann::json;

bool write_new_file(const std::string &path, std::string_view text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    return static_cast<bool>(out);
}

// A Python value's truth, for a setting used as a yes or no whatever was written.
bool truth(const json &value) {
    if (value.is_boolean()) return value.get<bool>();
    if (value.is_null()) return false;
    if (value.is_number()) return value.get<double>() != 0;
    if (value.is_string()) return !value.get<std::string>().empty();
    return !value.empty();
}

} // namespace

void ensure_default_files(const std::string &config_dir, Notes *notes) {
    std::error_code error;
    std::filesystem::create_directories(config_dir, error);
    const auto make = [&](const char *name, std::string_view text) {
        const std::string path = py::path_join(config_dir, name);
        if (file_exists(path)) return;
        if (!write_new_file(path, text) && notes)
            notes->push_back({LogLevel::Error, Msg::OcrListUnreadable, std::format("cannot write {}", path)});
    };
    // (the rule file as Python's json.dump writes an empty one)
    make("replacements.json", "{\n  \"version\": 1,\n  \"rules\": []\n}");
    make("user_dictionary.txt", "# User Dictionary - one word per line\n# Words here won't be flagged as unknown\n");
    make("names.txt", "# Names Dictionary - one name per line\n# Character names, places, etc.\n");
}

std::vector<ReplacementRule> load_replacements(const std::string &config_dir, Notes *notes) {
    const std::string path = py::path_join(config_dir, "replacements.json");
    if (!file_exists(path)) return {};
    const auto unreadable = [&](const std::string &why) {
        if (notes)
            notes->push_back(
                {LogLevel::Error, Msg::OcrListUnreadable, std::format("Error loading replacements: {}", why)});
        return std::vector<ReplacementRule>();
    };
    const std::optional<std::string> text = read_text(path);
    if (!text) return unreadable("the file is not UTF-8 text");
    if (text->starts_with("\xEF\xBB\xBF")) return unreadable("the file starts with a byte order mark");
    const json data = json::parse(*text, nullptr, /*allow_exceptions=*/false);
    if (data.is_discarded() || !data.is_object()) return unreadable("the file is not a JSON object");
    std::vector<ReplacementRule> rules;
    if (!data.contains("rules")) return rules;
    if (!data["rules"].is_array()) return unreadable("\"rules\" is not a list");
    for (const json &item : data["rules"]) {
        if (!item.is_object()) return unreadable("a rule is not a JSON object");
        ReplacementRule rule;
        const auto text_of = [&](const char *key, std::string &into) {
            if (!item.contains(key)) return true;
            if (!item[key].is_string()) return false;
            into = item[key].get<std::string>();
            return true;
        };
        if (!text_of("pattern", rule.pattern) || !text_of("replacement", rule.replacement) ||
            !text_of("type", rule.rule_type) || !text_of("description", rule.description))
            return unreadable("a rule's pattern, replacement, type or description is not text");
        if (item.contains("confidence_gated")) rule.confidence_gated = truth(item["confidence_gated"]);
        if (item.contains("enabled")) rule.enabled = truth(item["enabled"]);
        rules.push_back(std::move(rule));
    }
    return rules;
}

std::set<std::string> load_plain_wordlist(const std::string &path, Notes *notes) {
    std::set<std::string> words;
    if (!file_exists(path)) return words;
    const std::optional<std::string> text = read_text(path);
    if (!text) {
        if (notes)
            notes->push_back({LogLevel::Error, Msg::OcrListUnreadable,
                              std::format("Error loading wordlist {}: the file is not UTF-8 text", path)});
        return words;
    }
    for (const std::string &line : py::splitlines(*text)) {
        const std::string word = py::strip(line);
        if (!word.empty() && !word.starts_with('#')) words.insert(word);
    }
    return words;
}

} // namespace vsg::ocr
