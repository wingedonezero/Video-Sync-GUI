#include "ocr/dict_edit.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <numeric>

#include <json.hpp>
#include <unistd.h>

#include "base/pyjson.h"
#include "base/pytext.h"
#include "ocr/text_files.h"

namespace vsg::ocr {

namespace {

using nlohmann::json;

const std::array<const char *, 6> kRuleTypes = {"literal", "word", "word_start", "word_end", "word_middle", "regex"};

bool is_rule_type(std::string_view type) {
    return std::find(kRuleTypes.begin(), kRuleTypes.end(), type) != kRuleTypes.end();
}

// f"{n:,}"
std::string with_commas(size_t n) {
    std::string digits = std::to_string(n);
    for (size_t at = digits.size(); at > 3;) digits.insert(at -= 3, ",");
    return digits;
}

// ---- files ----
bool write_whole(const std::string &path, std::string_view text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    return static_cast<bool>(out);
}

// The new file is written beside the old one and then put in its place, so
// a write that fails half way leaves the old one whole.
bool write_in_place(const std::string &path, std::string_view text) {
    static int count = 0;
    const std::string part = std::format("{}.{}-{}.part", path, getpid(), ++count);
    std::error_code error;
    if (!write_whole(part, text)) {
        std::filesystem::remove(part, error);
        return false;
    }
    std::filesystem::rename(part, path, error);
    if (error) {
        std::filesystem::remove(part, error);
        return false;
    }
    return true;
}

// The texts a file is given one after another. The Python code saves after
// every single change, each time keeping the file before it as the backup:
// what is left on disk is the last text, and as its backup the one before
// it (the file as it was, when there was only one change). That is written
// here, once.
struct Saves {
    std::optional<std::string> before, last;
    void push(std::string text) {
        before = std::move(last);
        last = std::move(text);
    }
};

bool commit(const std::string &path, const Saves &saves) {
    if (!saves.last) return true;
    // (a backup that cannot be written does not stop the save: Python only warns)
    if (saves.before) {
        write_whole(path + ".bak", *saves.before);
    } else if (const std::optional<std::string> old = read_bytes(path)) {
        write_whole(path + ".bak", *old);
    }
    return write_in_place(path, *saves.last);
}

bool save_once(const std::string &path, std::string text) {
    Saves saves;
    saves.push(std::move(text));
    return commit(path, saves);
}

// ---- replacements.json ----
std::string rules_path(const std::string &config_dir) {
    return py::path_join(config_dir, "replacements.json");
}

// json.dump({"version": 1, "rules": [...]}, indent=2, ensure_ascii=False)
std::string rules_text(const std::vector<ReplacementRule> &rules) {
    py::JsonWriter w(/*ensure_ascii=*/false);
    w.open('{');
    w.key("version");
    w.whole(1);
    w.key("rules");
    w.open('[');
    for (const ReplacementRule &rule : rules) {
        w.item();
        w.open('{');
        w.key("pattern");
        w.text(rule.pattern);
        w.key("replacement");
        w.text(rule.replacement);
        w.key("type");
        w.text(rule.rule_type);
        w.key("confidence_gated");
        w.truth(rule.confidence_gated);
        w.key("enabled");
        w.truth(rule.enabled);
        w.key("description");
        w.text(rule.description);
        w.close('}');
    }
    w.close(']');
    w.close('}');
    return w.out;
}

bool has_rule(const std::vector<ReplacementRule> &rules, const ReplacementRule &rule) {
    return std::any_of(rules.begin(), rules.end(), [&](const ReplacementRule &existing) {
        return existing.pattern == rule.pattern && existing.rule_type == rule.rule_type;
    });
}

std::vector<std::string> split_on(std::string_view text, char at) {
    std::vector<std::string> parts;
    size_t from = 0;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i < text.size() && text[i] != at) continue;
        parts.emplace_back(text.substr(from, i - from));
        from = i + 1;
    }
    return parts;
}

// A text file as its lines (path.read_text().splitlines()), or why not.
std::optional<std::vector<std::string>> lines_of(const std::string &file, std::string *why = nullptr) {
    const std::optional<std::string> text = read_text(file);
    if (!text) {
        if (why) *why = read_bytes(file) ? "the file is not UTF-8 text" : "the file cannot be opened";
        return std::nullopt;
    }
    return py::splitlines(*text);
}

// ---- the two word lists ----
struct ListWords {
    const char *file, *header, *export_header;
    const char *empty, *exists, *not_found, *not_saved; // the Python calls' words ({} takes the word)
};

const ListWords &words_of(PlainList list) {
    static const ListWords user = {
        "user_dictionary.txt",      "User Dictionary", "# User Dictionary", "Word cannot be empty", "Word", "Word",
        "Failed to save dictionary"};
    static const ListWords names = {
        "names.txt", "Names Dictionary",    "# Names Dictionary", "Name cannot be empty", "Name",
        "Name",      "Failed to save names"};
    return list == PlainList::Names ? names : user;
}

std::string list_path(const std::string &config_dir, PlainList list) {
    return py::path_join(config_dir, words_of(list).file);
}

// sorted(words, key=str.lower); two words that differ only in case (Python
// writes those in an order of its own from run to run) by the words themselves.
std::vector<std::string> sorted_words(const std::set<std::string> &words) {
    std::vector<std::pair<std::string, std::string>> keyed;
    for (const std::string &word : words) keyed.emplace_back(py::lower(word), word);
    std::sort(keyed.begin(), keyed.end());
    std::vector<std::string> out;
    for (auto &[key, word] : keyed) out.push_back(std::move(word));
    return out;
}

std::string joined(const std::vector<std::string> &lines) {
    std::string text;
    for (size_t i = 0; i < lines.size(); ++i) text += (i ? "\n" : "") + lines[i];
    return text;
}

// The list as its file: a comment line, an empty line, the words; no line end after the last.
std::string words_text(PlainList list, const std::set<std::string> &words) {
    std::vector<std::string> lines = {std::format("# {} - one word per line", words_of(list).header), ""};
    for (std::string &word : sorted_words(words)) lines.push_back(std::move(word));
    return joined(lines);
}

bool has_word(const std::set<std::string> &words, const std::string &lowered) {
    return std::any_of(words.begin(), words.end(), [&](const std::string &w) { return py::lower(w) == lowered; });
}

// ---- the word lists' settings ----
std::string lists_path(const std::string &config_dir) {
    return py::path_join(config_dir, "ocr_config.json");
}

// The lists' places in the order they are asked (sorted by their order, the file's order among equals).
std::vector<size_t> asked_order(const std::vector<WordListConfig> &lists) {
    std::vector<size_t> places(lists.size());
    std::iota(places.begin(), places.end(), size_t{0});
    std::stable_sort(places.begin(), places.end(), [&](size_t a, size_t b) { return lists[a].order < lists[b].order; });
    return places;
}

WordListConfig *first_named(std::vector<WordListConfig> &lists, const std::string &name) {
    for (WordListConfig &list : lists)
        if (list.name == name) return &list;
    return nullptr;
}

// ---- Subtitle Edit ----
struct SeKind {
    const char *key, *shown;
    bool SeConfig::*enabled;
};
// (in the order the window lists the files' kinds)
const std::array<SeKind, 6> kSeKinds = {{{"ocr_fix", "OCR Fix List", &SeConfig::ocr_fix_enabled},
                                         {"names", "Names", &SeConfig::names_enabled},
                                         {"no_break", "No Break After", &SeConfig::no_break_enabled},
                                         {"spell_words", "Spell Words", &SeConfig::spell_words_enabled},
                                         {"interjections", "Interjections", &SeConfig::interjections_enabled},
                                         {"word_split", "Word Split", &SeConfig::word_split_enabled}}};

std::string se_folder(const std::string &config_dir) {
    return py::path_join(config_dir, "subtitleedit");
}

// The type the form shows for one of Subtitle Edit's rules.
std::string form_type_of_se(const std::string &se_type) {
    if (se_type == "begin_line") return "word_start";
    if (se_type == "end_line") return "word_end";
    if (se_type == "whole_word") return "word";
    if (se_type == "partial_word" || se_type == "partial_word_always") return "word_middle";
    if (se_type == "regex") return "regex";
    return "literal";
}

// ---- a step's values ----
Error refused(std::string why) {
    return Error{Msg::OcrDictStepRefused, std::move(why)};
}

// The form's "get_rule": nothing when no pattern is left once the spaces around it are gone.
std::optional<ReplacementRule> rule_of_form(const RuleForm &form) {
    ReplacementRule rule;
    rule.pattern = py::strip(form.pattern);
    if (rule.pattern.empty()) return std::nullopt;
    rule.replacement = form.replacement;
    rule.rule_type = form.type.value_or("literal");
    rule.confidence_gated = form.gated;
    rule.enabled = true;
    rule.description = py::strip(form.description);
    return rule;
}

// The form's fields a step gives, written over what the form holds.
Result<void> fill_form(RuleForm &form, const json &step) {
    const auto text = [&](const char *key, std::string &into) {
        if (!step.contains(key)) return true;
        if (!step[key].is_string()) return false;
        into = step[key].get<std::string>();
        return true;
    };
    std::string type = form.type.value_or("literal");
    if (!text("pattern", form.pattern) || !text("replacement", form.replacement) || !text("type", type) ||
        !text("description", form.description))
        return std::unexpected(refused("a rule's pattern, replacement, type and description are texts"));
    if (!is_rule_type(type))
        return std::unexpected(refused(
            std::format("a rule's type is literal, word, word_start, word_end, word_middle or regex; not {}", type)));
    form.type = type;
    if (step.contains("gated")) {
        if (!step["gated"].is_boolean()) return std::unexpected(refused("\"gated\" is true or false"));
        form.gated = step["gated"].get<bool>();
    }
    return {};
}

Result<std::string> text_of(const json &step, const char *key) {
    if (!step.contains(key) || !step[key].is_string())
        return std::unexpected(refused(std::format("the step needs \"{}\", a text", key)));
    return step[key].get<std::string>();
}

Result<bool> truth_of(const json &step, const char *key) {
    if (!step.contains(key) || !step[key].is_boolean())
        return std::unexpected(refused(std::format("the step needs \"{}\", true or false", key)));
    return step[key].get<bool>();
}

Result<size_t> row_of(const json &step, size_t rows, const char *table) {
    if (!step.contains("row") || !step["row"].is_number_unsigned())
        return std::unexpected(refused("the step needs \"row\", a row's number from 0"));
    const size_t row = step["row"].get<size_t>();
    if (row >= rows)
        return std::unexpected(refused(std::format("the {} table has no row {} (it has {})", table, row, rows)));
    return row;
}

Result<PlainList> list_of(const json &step) {
    const auto name = text_of(step, "list");
    if (!name) return std::unexpected(name.error());
    if (*name == "user") return PlainList::User;
    if (*name == "names") return PlainList::Names;
    return std::unexpected(refused(std::format("a word list is \"user\" or \"names\"; not {}", *name)));
}

bool is_filter(std::string_view filter) {
    return filter == "user" || filter == "se" || filter == "all";
}

} // namespace

// ---- replacements.json ----
bool save_replacements(const std::string &config_dir, const std::vector<ReplacementRule> &rules) {
    return save_once(rules_path(config_dir), rules_text(rules));
}

EditAnswer add_replacement(const std::string &config_dir, const ReplacementRule &rule) {
    std::vector<ReplacementRule> rules = load_replacements(config_dir);
    if (has_rule(rules, rule)) return {false, std::format("Rule for pattern '{}' already exists", rule.pattern)};
    rules.push_back(rule);
    if (save_replacements(config_dir, rules)) return {true, "Rule added successfully"};
    return {false, "Failed to save rules"};
}

EditAnswer remove_replacement(const std::string &config_dir, const std::string &pattern, const std::string &rule_type) {
    std::vector<ReplacementRule> rules = load_replacements(config_dir);
    const size_t before = rules.size();
    std::erase_if(rules, [&](const ReplacementRule &rule) {
        return rule.pattern == pattern && (rule_type.empty() || rule.rule_type == rule_type);
    });
    if (rules.size() == before) return {false, std::format("Pattern '{}' not found", pattern)};
    if (save_replacements(config_dir, rules)) return {true, "Rule removed successfully"};
    return {false, "Failed to save rules"};
}

EditAnswer update_replacement(const std::string &config_dir, const std::string &old_pattern,
                              const ReplacementRule &rule) {
    std::vector<ReplacementRule> rules = load_replacements(config_dir);
    for (ReplacementRule &existing : rules) {
        if (existing.pattern != old_pattern) continue;
        existing = rule;
        if (save_replacements(config_dir, rules)) return {true, "Rule updated successfully"};
        return {false, "Failed to save rules"};
    }
    return {false, std::format("Pattern '{}' not found", old_pattern)};
}

ImportAnswer import_replacements(const std::string &config_dir, const std::string &file) {
    ImportAnswer out;
    std::string why;
    const auto lines = lines_of(file, &why);
    if (!lines) {
        out.errors.push_back("Error reading file: " + why);
        return out;
    }
    std::vector<ReplacementRule> rules = load_replacements(config_dir);
    Saves saves;
    int64_t number = 0;
    for (const std::string &whole : *lines) {
        ++number;
        const std::string line = py::strip(whole);
        if (line.empty() || line.starts_with('#')) continue;
        const std::vector<std::string> parts = split_on(line, '|');
        if (parts.size() < 2) {
            out.errors.push_back(std::format("Line {}: Invalid format (need at least pattern|replacement)", number));
            continue;
        }
        ReplacementRule rule;
        rule.pattern = parts[0];
        rule.replacement = parts[1];
        rule.rule_type = parts.size() > 2 ? parts[2] : "literal";
        rule.confidence_gated = parts.size() > 3 && py::lower(parts[3]) == "true";
        if (!is_rule_type(rule.rule_type)) {
            out.errors.push_back(
                std::format("Line {}: Invalid type '{}' (use: literal, word, word_start, word_end, word_middle, regex)",
                            number, rule.rule_type));
            continue;
        }
        if (has_rule(rules, rule)) {
            ++out.skipped;
            continue;
        }
        rules.push_back(std::move(rule));
        saves.push(rules_text(rules));
        ++out.added;
    }
    if (!commit(rules_path(config_dir), saves)) {
        // (Python counts a rule it could not save among the skipped)
        out.skipped += out.added;
        out.added = 0;
    }
    return out;
}

bool export_replacements(const std::string &config_dir, const std::string &file) {
    std::vector<std::string> lines = {"# OCR Replacement Rules", "# Format: pattern|replacement|type|confidence_gated",
                                      ""};
    for (const ReplacementRule &rule : load_replacements(config_dir)) {
        if (!rule.enabled) continue;
        lines.push_back(std::format("{}|{}|{}|{}", rule.pattern, rule.replacement, rule.rule_type,
                                    rule.confidence_gated ? "true" : "false"));
    }
    return write_whole(file, joined(lines));
}

// ---- the two word lists ----
std::vector<std::string> plain_words(const std::string &config_dir, PlainList list) {
    return sorted_words(load_plain_wordlist(list_path(config_dir, list)));
}

bool save_plain_words(const std::string &config_dir, PlainList list, const std::set<std::string> &words) {
    return save_once(list_path(config_dir, list), words_text(list, words));
}

EditAnswer add_plain_word(const std::string &config_dir, PlainList list, const std::string &typed) {
    const ListWords &say = words_of(list);
    const std::string word = py::strip(typed);
    if (word.empty()) return {false, say.empty};
    std::set<std::string> words = load_plain_wordlist(list_path(config_dir, list));
    if (has_word(words, py::lower(word))) return {false, std::format("{} '{}' already exists", say.exists, word)};
    words.insert(word);
    if (save_plain_words(config_dir, list, words)) return {true, std::format("Added '{}'", word)};
    return {false, say.not_saved};
}

EditAnswer remove_plain_word(const std::string &config_dir, PlainList list, const std::string &word) {
    const ListWords &say = words_of(list);
    std::set<std::string> words = load_plain_wordlist(list_path(config_dir, list));
    const std::string lowered = py::lower(word);
    const auto found =
        std::find_if(words.begin(), words.end(), [&](const std::string &w) { return py::lower(w) == lowered; });
    if (found == words.end()) return {false, std::format("{} '{}' not found", say.not_found, word)};
    const std::string removed = *found;
    words.erase(found);
    if (save_plain_words(config_dir, list, words)) return {true, std::format("Removed '{}'", removed)};
    return {false, say.not_saved};
}

ImportAnswer import_plain_words(const std::string &config_dir, PlainList list, const std::string &file) {
    ImportAnswer out;
    const auto lines = lines_of(file);
    if (!lines) return out; // (the Python code only logs it: nothing is brought in)
    std::set<std::string> words = load_plain_wordlist(list_path(config_dir, list));
    Saves saves;
    for (const std::string &line : *lines) {
        const std::string word = py::strip(line);
        if (word.empty() || word.starts_with('#')) continue;
        if (has_word(words, py::lower(word))) {
            ++out.skipped;
            continue;
        }
        words.insert(word);
        saves.push(words_text(list, words));
        ++out.added;
    }
    if (!commit(list_path(config_dir, list), saves)) {
        out.skipped += out.added;
        out.added = 0;
    }
    return out;
}

bool export_plain_words(const std::string &config_dir, PlainList list, const std::string &file) {
    std::vector<std::string> lines = {words_of(list).export_header, ""};
    for (std::string &word : plain_words(config_dir, list)) lines.push_back(std::move(word));
    return write_whole(file, joined(lines));
}

// ---- the two settings files ----
bool save_se_config(const std::string &config_dir, const SeConfig &config) {
    // json.dumps(data, indent=2), in the order the Python code names them
    py::JsonWriter w(/*ensure_ascii=*/true);
    w.open('{');
    w.key("ocr_fix_enabled");
    w.truth(config.ocr_fix_enabled);
    w.key("names_enabled");
    w.truth(config.names_enabled);
    w.key("no_break_enabled");
    w.truth(config.no_break_enabled);
    w.key("spell_words_enabled");
    w.truth(config.spell_words_enabled);
    w.key("word_split_enabled");
    w.truth(config.word_split_enabled);
    w.key("interjections_enabled");
    w.truth(config.interjections_enabled);
    w.close('}');
    return write_whole(py::path_join(config_dir, "subtitle_edit_config.json"), w.out);
}

bool save_word_lists(const std::string &config_dir, const std::vector<WordListConfig> &lists) {
    std::error_code error;
    std::filesystem::create_directories(config_dir, error);
    // json.dump({"word_lists": [...]}, indent=2)
    py::JsonWriter w(/*ensure_ascii=*/true);
    w.open('{');
    w.key("word_lists");
    w.open('[');
    for (const WordListConfig &list : lists) {
        w.item();
        w.open('{');
        w.key("name");
        w.text(list.name);
        w.key("source");
        w.text(list.source);
        w.key("enabled");
        w.truth(list.enabled);
        w.key("validates_known");
        w.truth(list.validates_known);
        w.key("protects_from_fix");
        w.truth(list.protects_from_fix);
        w.key("accepts_as_fix_result");
        w.truth(list.accepts_as_fix_result);
        w.key("order");
        w.whole(list.order);
        w.key("file_path");
        if (list.file_path)
            w.text(*list.file_path);
        else
            w.null();
        w.close('}');
    }
    w.close(']');
    w.close('}');
    return write_whole(lists_path(config_dir), w.out);
}

// ---- what the tabs show ----
RulesView rules_view(const std::string &config_dir, const std::string &filter) {
    RulesView view;
    view.filter = is_filter(filter) ? filter : "user";
    size_t user = 0, se = 0;
    if (view.filter != "se") {
        for (const ReplacementRule &rule : load_replacements(config_dir)) {
            RuleRow row;
            row.source = "User";
            row.pattern = rule.pattern;
            row.replacement = rule.replacement;
            row.type = rule.rule_type;
            row.gated = rule.confidence_gated ? "Yes" : "No";
            row.description = rule.description;
            row.form = {rule.pattern, rule.replacement,
                        is_rule_type(rule.rule_type) ? std::optional<std::string>(rule.rule_type) : std::nullopt,
                        rule.confidence_gated, rule.description};
            view.rows.push_back(std::move(row));
            ++user;
        }
    }
    if (view.filter != "user") {
        const std::string folder = se_folder(config_dir);
        std::error_code error;
        if (std::filesystem::is_directory(folder, error)) {
            const std::map<std::string, std::vector<std::string>> available = se_available_files(folder);
            for (const std::string &path : available.at("ocr_fix")) {
                const SeDictionaries lists = parse_se_ocr_fix_list(path);
                // (the order the window lists a file's rules in)
                for (const std::vector<SeRule> *rules :
                     {&lists.whole_lines, &lists.partial_lines_always, &lists.partial_lines, &lists.begin_lines,
                      &lists.end_lines, &lists.whole_words, &lists.partial_words_always, &lists.partial_words,
                      &lists.regex_rules}) {
                    for (const SeRule &rule : *rules) {
                        RuleRow row;
                        row.user = false;
                        row.source = "SE";
                        row.pattern = rule.from_text;
                        row.replacement = rule.to_text;
                        row.type = rule.rule_type;
                        row.gated = "No";
                        row.form = {rule.from_text, rule.to_text, form_type_of_se(rule.rule_type), false,
                                    std::format("(SE: {})", rule.rule_type)};
                        view.rows.push_back(std::move(row));
                        ++se;
                    }
                }
            }
        }
    }
    view.count = view.filter == "user" ? std::format("{} user rules", user)
                 : view.filter == "se" ? std::format("{} SE rules (read-only)", se)
                                       : std::format("{} user + {} SE rules", user, se);
    return view;
}

WordsView words_view(const std::string &config_dir, PlainList list, const std::string &filter) {
    WordsView view;
    view.words = plain_words(config_dir, list);
    const std::string wanted = py::lower(filter);
    size_t visible = 0;
    for (const std::string &word : view.words) {
        const bool shown = wanted.empty() || py::lower(word).find(wanted) != std::string::npos;
        view.shown.push_back(shown);
        visible += shown;
    }
    view.stats = visible == view.words.size() ? std::format("{} words", view.words.size())
                                              : std::format("Showing {} of {} words", visible, view.words.size());
    return view;
}

SeView se_view(const std::string &config_dir) {
    SeView view;
    view.folder = se_folder(config_dir);
    view.types = load_se_config(config_dir);
    const std::map<std::string, std::vector<std::string>> available = se_available_files(view.folder);
    size_t enabled = 0;
    for (const SeKind &kind : kSeKinds) {
        const bool on = view.types.*kind.enabled;
        for (const std::string &path : available.at(kind.key)) {
            view.files.push_back({py::path_name(path), kind.shown, on ? "Enabled" : "Disabled"});
            enabled += on;
        }
    }
    view.stats = view.files.empty() ? "No Subtitle Edit dictionary files found. Add files to the folder above."
                                    : std::format("{} of {} files enabled", enabled, view.files.size());
    return view;
}

ListsView lists_view(const std::string &config_dir) {
    ListsView view;
    const std::vector<WordListConfig> lists = ValidationManager(config_dir).load_config();
    size_t total = 0;
    for (const size_t place : asked_order(lists)) {
        const WordListConfig &list = lists[place];
        const size_t count = load_list_words(config_dir, list).size();
        total += count;
        view.rows.push_back({std::to_string(list.order), list.name, list.source, with_commas(count),
                             list.validates_known, list.protects_from_fix, list.accepts_as_fix_result});
    }
    view.status = std::format("{} word lists configured, {} total words", lists.size(), with_commas(total));
    return view;
}

void open_dict_folder(const std::string &config_dir) {
    ensure_default_files(config_dir);
    std::error_code error;
    std::filesystem::create_directories(se_folder(config_dir), error);
}

DictView dict_view(const std::string &config_dir, const DictShow &show) {
    open_dict_folder(config_dir);
    DictView view;
    view.rules = rules_view(config_dir, show.rules);
    view.user = words_view(config_dir, PlainList::User, show.user_filter);
    view.names = words_view(config_dir, PlainList::Names, show.names_filter);
    view.se = se_view(config_dir);
    view.romaji = romaji_status(config_dir);
    view.lists = lists_view(config_dir);
    return view;
}

// ---- one thing done in the window ----
Result<std::vector<DictMessage>> apply_dict_step(const std::string &config_dir, std::string_view step_json) {
    const json step = json::parse(step_json, nullptr, /*allow_exceptions=*/false);
    if (step.is_discarded() || !step.is_object() || !step.contains("do") || !step["do"].is_string())
        return std::unexpected(refused("a step is a JSON object with \"do\", the name of what is done"));
    const std::string what = step["do"];
    std::vector<DictMessage> said;
    const auto warning = [&](std::string title, std::string text) {
        said.push_back({"warning", std::move(title), std::move(text)});
    };
    const auto information = [&](std::string title, std::string text) {
        said.push_back({"information", std::move(title), std::move(text)});
    };

    // --- the rules ---
    if (what == "add_rule") {
        RuleForm form;
        form.type = "literal";
        if (auto filled = fill_form(form, step); !filled) return std::unexpected(filled.error());
        const std::optional<ReplacementRule> rule = rule_of_form(form);
        if (!rule) {
            warning("Invalid Rule", "Pattern cannot be empty.");
            return said;
        }
        if (const EditAnswer done = add_replacement(config_dir, *rule); !done.ok) warning("Error", done.message);
        return said;
    }
    if (what == "update_rule" || what == "delete_rule") {
        std::string filter = "user";
        if (step.contains("filter")) {
            const auto given = text_of(step, "filter");
            if (!given) return std::unexpected(given.error());
            if (!is_filter(*given))
                return std::unexpected(refused(std::format("the rules shown are user, se or all; not {}", *given)));
            filter = *given;
        }
        const RulesView view = rules_view(config_dir, filter);
        const auto at = row_of(step, view.rows.size(), "rules");
        if (!at) return std::unexpected(at.error());
        const RuleRow &row = view.rows[*at];
        if (what == "delete_rule") {
            if (!row.user) {
                warning("Cannot Delete", "SE rules are read-only.");
                return said;
            }
            if (const EditAnswer done = remove_replacement(config_dir, row.pattern, row.type); !done.ok)
                warning("Error", done.message);
            return said;
        }
        // the picked row fills the form, then what was typed goes over it
        RuleForm form = row.form;
        if (auto filled = fill_form(form, step); !filled) return std::unexpected(filled.error());
        if (!row.user) {
            warning("Cannot Edit", "SE rules are read-only.");
            return said;
        }
        const std::optional<ReplacementRule> rule = rule_of_form(form);
        if (!rule) {
            warning("Invalid Rule", "Pattern cannot be empty.");
            return said;
        }
        if (const EditAnswer done = update_replacement(config_dir, row.pattern, *rule); !done.ok)
            warning("Error", done.message);
        return said;
    }
    if (what == "import_rules") {
        const auto file = text_of(step, "file");
        if (!file) return std::unexpected(file.error());
        const ImportAnswer done = import_replacements(config_dir, *file);
        std::string text = std::format("Imported {} rules, skipped {} duplicates.", done.added, done.skipped);
        if (!done.errors.empty()) {
            // (the first ten, and how many more there are)
            text += "\n\nErrors:";
            for (size_t i = 0; i < done.errors.size() && i < 10; ++i) text += "\n" + done.errors[i];
            if (done.errors.size() > 10) text += std::format("\n...and {} more errors", done.errors.size() - 10);
        }
        information("Import Complete", std::move(text));
        return said;
    }
    if (what == "export_rules") {
        const auto file = text_of(step, "file");
        if (!file) return std::unexpected(file.error());
        if (export_replacements(config_dir, *file))
            information("Export Complete", std::format("Rules exported to {}", *file));
        else
            warning("Export Failed", "Failed to export rules.");
        return said;
    }
    if (what == "reset_rules") {
        save_replacements(config_dir, {});
        return said;
    }

    // --- the two word lists ---
    if (what == "add_word" || what == "delete_words" || what == "import_words" || what == "export_words" ||
        what == "clear_words") {
        const auto list = list_of(step);
        if (!list) return std::unexpected(list.error());
        if (what == "add_word") {
            const auto typed = text_of(step, "word");
            if (!typed) return std::unexpected(typed.error());
            // (nothing typed: the button does nothing)
            if (py::strip(*typed).empty()) return said;
            if (const EditAnswer done = add_plain_word(config_dir, *list, *typed); !done.ok)
                warning("Error", done.message);
        } else if (what == "delete_words") {
            if (!step.contains("words") || !step["words"].is_array())
                return std::unexpected(refused("the step needs \"words\", the words picked"));
            std::set<std::string> words = load_plain_wordlist(list_path(config_dir, *list));
            Saves saves;
            for (const json &one : step["words"]) {
                if (!one.is_string()) return std::unexpected(refused("\"words\" is a list of texts"));
                const std::string lowered = py::lower(one.get<std::string>());
                const auto found = std::find_if(words.begin(), words.end(),
                                                [&](const std::string &w) { return py::lower(w) == lowered; });
                if (found == words.end()) continue;
                words.erase(found);
                saves.push(words_text(*list, words));
            }
            commit(list_path(config_dir, *list), saves);
        } else if (what == "import_words") {
            const auto file = text_of(step, "file");
            if (!file) return std::unexpected(file.error());
            const ImportAnswer done = import_plain_words(config_dir, *list, *file);
            information("Import Complete",
                        std::format("Imported {} words, skipped {} duplicates.", done.added, done.skipped));
        } else if (what == "export_words") {
            const auto file = text_of(step, "file");
            if (!file) return std::unexpected(file.error());
            if (export_plain_words(config_dir, *list, *file))
                information("Export Complete", std::format("Words exported to {}", *file));
            else
                warning("Export Failed", "Failed to export words.");
        } else {
            save_plain_words(config_dir, *list, {});
        }
        return said;
    }

    // --- Subtitle Edit ---
    if (what == "se_type") {
        const auto kind = text_of(step, "kind");
        if (!kind) return std::unexpected(kind.error());
        const auto on = truth_of(step, "on");
        if (!on) return std::unexpected(on.error());
        const auto found =
            std::find_if(kSeKinds.begin(), kSeKinds.end(), [&](const SeKind &k) { return *kind == k.key; });
        if (found == kSeKinds.end())
            return std::unexpected(refused(std::format("Subtitle Edit has no kind of file {}", *kind)));
        SeConfig config = load_se_config(config_dir);
        // (a box that already stands so changes nothing: nothing is written)
        if (config.*(found->enabled) == *on) return said;
        config.*(found->enabled) = *on;
        save_se_config(config_dir, config);
        return said;
    }

    // --- the word lists' settings ---
    if (what == "list_flag" || what == "move_list") {
        std::vector<WordListConfig> lists = ValidationManager(config_dir).load_config();
        const std::vector<size_t> asked = asked_order(lists);
        const auto at = row_of(step, asked.size(), "word lists");
        if (!at) return std::unexpected(at.error());
        if (what == "list_flag") {
            const auto flag = text_of(step, "flag");
            if (!flag) return std::unexpected(flag.error());
            const auto on = truth_of(step, "on");
            if (!on) return std::unexpected(on.error());
            bool WordListConfig::*member = *flag == "validates"  ? &WordListConfig::validates_known
                                           : *flag == "protects" ? &WordListConfig::protects_from_fix
                                           : *flag == "accept"   ? &WordListConfig::accepts_as_fix_result
                                                                 : nullptr;
            if (!member)
                return std::unexpected(
                    refused(std::format("a word list's ticks are validates, protects and accept; not {}", *flag)));
            // the row's own box says whether anything changes; the change goes to the first list of its name
            if (lists[asked[*at]].*member == *on) return said;
            first_named(lists, lists[asked[*at]].name)->*member = *on;
            save_word_lists(config_dir, lists);
            return said;
        }
        const auto up = truth_of(step, "up");
        if (!up) return std::unexpected(up.error());
        if (*up ? *at == 0 : *at + 1 == asked.size()) return said;
        // the two rows' orders change places, each given to the first list of the row's name
        const size_t other = *up ? *at - 1 : *at + 1;
        const std::string name = lists[asked[*at]].name, other_name = lists[asked[other]].name;
        const int64_t order = lists[asked[*at]].order, other_order = lists[asked[other]].order;
        first_named(lists, name)->order = other_order;
        first_named(lists, other_name)->order = order;
        save_word_lists(config_dir, lists);
        return said;
    }
    if (what == "reset_lists") {
        std::error_code error;
        std::filesystem::remove(lists_path(config_dir), error);
        return said;
    }
    return std::unexpected(refused(std::format("the dictionary editor has no step {}", what)));
}

Result<DictRequest> dict_request(std::string_view steps_json) {
    const json all = json::parse(steps_json, nullptr, /*allow_exceptions=*/false);
    if (all.is_discarded() || !all.is_object())
        return std::unexpected(
            refused("a steps file is a JSON object with a list \"steps\", what to \"show\", or both"));
    DictRequest request;
    if (all.contains("steps")) {
        if (!all["steps"].is_array()) return std::unexpected(refused("\"steps\" is a list"));
        for (const json &step : all["steps"]) request.steps.push_back(step.dump());
    }
    if (all.contains("show")) {
        const json &show = all["show"];
        if (!show.is_object()) return std::unexpected(refused("\"show\" is a JSON object"));
        const auto text = [&](const char *key, std::string &into) {
            if (!show.contains(key)) return true;
            if (!show[key].is_string()) return false;
            into = show[key].get<std::string>();
            return true;
        };
        if (!text("rules", request.show.rules) || !text("user_filter", request.show.user_filter) ||
            !text("names_filter", request.show.names_filter))
            return std::unexpected(refused("\"show\" holds texts: rules, user_filter, names_filter"));
        if (!is_filter(request.show.rules))
            return std::unexpected(
                refused(std::format("the rules shown are user, se or all; not {}", request.show.rules)));
    }
    return request;
}

} // namespace vsg::ocr
