#include "ocr/postprocess.h"

#include <algorithm>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <utility>

#include "base/pytext.h"
#include "ocr/subtitle_edit.h"
#include "ocr/text_files.h"

namespace vsg::ocr {
namespace {

void count_fix(TextFix &result, const std::string &name, int64_t times) {
    for (auto &[known, count] : result.fixes_applied) {
        if (known == name) {
            count += times;
            return;
        }
    }
    result.fixes_applied.emplace_back(name, times);
}

bool blank(const std::string &text) {
    return py::strip(text).empty();
}

bool ascii_letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

// text.split("\\N"): the lines of a subtitle
std::vector<std::string> subtitle_lines(const std::string &text) {
    std::vector<std::string> lines;
    size_t at = 0;
    for (size_t next; (next = text.find("\\N", at)) != std::string::npos; at = next + 2)
        lines.push_back(text.substr(at, next - at));
    lines.push_back(text.substr(at));
    return lines;
}

// A pattern the app itself writes; it cannot fail.
PyRegex own_pattern(const std::string &pattern) {
    Result<PyRegex> regex = PyRegex::compile(pattern, RegexDialect::Re);
    if (!regex) throw std::logic_error("the fix-ups' own pattern does not compile: " + regex.error().text);
    return std::move(*regex);
}

const char *const kWordMiddleBefore = "(?<=[a-zA-Z])";
const char *const kWordMiddleAfter = "(?=[a-zA-Z])";

} // namespace

void PostProcessor::put(std::vector<Compiled> &into, Compiled rule) {
    // the Python app keeps these by pattern: a second rule with the same
    // pattern takes the first one's place in the order
    for (Compiled &known : into) {
        if (known.name == rule.name) {
            known = std::move(rule);
            return;
        }
    }
    into.push_back(std::move(rule));
}

PostProcessor::~PostProcessor() = default;

PostProcessor::PostProcessor(const std::string &config_dir, PostProcessConfig config, Notes *notes) : config_(config) {
    // ---- the user's files ----
    ensure_default_files(config_dir, notes);
    const std::vector<ReplacementRule> rules = load_replacements(config_dir, notes);
    std::set<std::string> custom_words = load_plain_wordlist(py::path_join(config_dir, "user_dictionary.txt"), notes);
    custom_words.merge(load_plain_wordlist(py::path_join(config_dir, "names.txt"), notes));

    // ---- the spell checker, and the word lists around it ----
    if (config_.enable_dictionary_validation && config_.use_spell_checker) {
        spell_checker_ = SpellChecker::open("en_US");
        if (spell_checker_) {
            for (const std::string &word : custom_words) spell_checker_->add_to_session(word);
        } else if (notes) {
            notes->push_back({LogLevel::Warning, Msg::OcrSpellUnavailable,
                              "[OCR] Enchant dictionary not found, spell checking disabled"});
        }
    }
    validation_ = std::make_unique<ValidationManager>(config_dir);
    const std::vector<std::pair<std::string, std::string>> no_languages;
    validation_->initialize(spell_checker_.get(), notes, config_.use_spell_checker ? nullptr : &no_languages);

    // ---- the rules, by kind ----
    for (const ReplacementRule &rule : rules) {
        if (!rule.enabled) continue;
        if (rule.confidence_gated) {
            confidence_rules_.push_back(rule);
            continue;
        }
        const std::string escaped = re_escape(rule.pattern);
        if (rule.rule_type == "literal") {
            literal_rules_.push_back(rule);
        } else if (rule.rule_type == "word") {
            put(word_rules_, {rule.pattern, own_pattern("\\b" + escaped + "\\b"), rule.replacement});
        } else if (rule.rule_type == "word_start") {
            put(word_start_rules_, {rule.pattern, own_pattern("\\b" + escaped), rule.replacement});
        } else if (rule.rule_type == "word_end") {
            put(word_end_rules_, {rule.pattern, own_pattern(escaped + "\\b"), rule.replacement});
        } else if (rule.rule_type == "regex") {
            Result<PyRegex> regex = PyRegex::compile(rule.pattern, RegexDialect::Re);
            if (!regex) {
                if (notes)
                    notes->push_back(
                        {LogLevel::Warning, regex.error().code, "replacement rule left out: " + regex.error().text});
                continue;
            }
            put(regex_rules_, {rule.pattern, std::move(*regex), dollar_groups(rule.replacement, RegexDialect::Re)});
        }
        // "word_middle": the Python app makes the pattern and then never
        // applies it here; such a rule only does something when it is
        // confidence-gated
    }
    short_word_sequence_ = own_pattern("(?:\\b[A-Z]{1,2}\\b\\s*){3,}");

    // ---- Subtitle Edit's files ----
    if (!config_.enable_subtitle_edit) return;
    const std::string se_dir = py::path_join(config_dir, "subtitleedit");
    std::error_code error;
    if (!std::filesystem::exists(se_dir, error)) {
        // made for the user to put Subtitle Edit's files in
        std::filesystem::create_directories(se_dir, error);
        if (notes)
            notes->push_back({LogLevel::Info, Msg::None, "Created Subtitle Edit dictionaries directory: " + se_dir});
        return;
    }
    const SeConfig se_config = load_se_config(config_dir, notes);
    const auto available = se_available_files(se_dir);
    if (std::ranges::all_of(available, [](const auto &kind) { return kind.second.empty(); })) return;
    SeDictionaries dictionaries = load_se_dictionaries(se_dir, se_config, notes);
    if (spell_checker_) {
        for (const std::string &word : dictionaries.all_valid_words()) spell_checker_->add_to_session(word);
    }
    const size_t replacements = dictionaries.replacement_count(), names = dictionaries.names.size(),
                 split_words = dictionaries.word_split_list.size();
    se_corrector_ =
        std::make_unique<SeCorrector>(std::move(dictionaries), spell_checker_.get(), validation_.get(), notes);
    if (notes)
        notes->push_back({LogLevel::Info, Msg::None,
                          "Loaded Subtitle Edit dictionaries: " + std::to_string(replacements) + " rules, " +
                              std::to_string(names) + " names, " + std::to_string(split_words) + " split words"});
}

TextProcessor PostProcessor::as_text_processor() {
    return
        [this](const std::string &text, double confidence, const std::string &) { return process(text, confidence); };
}

Result<TextFix> PostProcessor::process(const std::string &text, double confidence) {
    TextFix result;
    result.text = text;
    if (blank(text)) return result;
    std::string current = text;

    if (!config_.cleanup_enabled) { // nothing is fixed; the unknown words are still listed
        if (config_.enable_dictionary_validation) result.unknown_words = find_unknown_words(current);
        return result;
    }

    if (config_.enable_garbage_detection) {
        current = clean_garbage(current, result);
        if (blank(current)) { // all of it was garbage
            result.text = "";
            result.was_modified = true;
            return result;
        }
    }
    if (config_.enable_unambiguous_fixes) {
        Result<std::string> fixed = apply_replacement_rules(std::move(current), result);
        if (!fixed) return std::unexpected(fixed.error());
        current = std::move(*fixed);
    }
    if (config_.enable_subtitle_edit && se_corrector_) {
        // a failure inside leaves the line as it came in, with none of Subtitle Edit's fixes counted
        if (Result<SeCorrector::Fixed> fixed = se_corrector_->apply(current)) {
            for (const std::string &fix : fixed->fixes) count_fix(result, "SE:" + fix, 1);
            current = std::move(fixed->text);
        }
    }
    if (config_.enable_confidence_fixes) {
        Result<std::string> fixed = apply_confidence_rules(std::move(current), confidence, result);
        if (!fixed) return std::unexpected(fixed.error());
        current = std::move(*fixed);
    }
    if (config_.enable_dictionary_validation) result.unknown_words = find_unknown_words(current);

    result.text = current;
    result.was_modified = current != text;
    return result;
}

// ---- garbage ----

bool PostProcessor::is_garbage_line(const std::string &raw, double confidence) const {
    const std::string text = py::strip(raw);
    const std::u32string characters = py::code_points(text);
    if (characters.size() < 3) return false;
    const std::vector<std::string> words = py::split(text);
    auto characters_of = [](const std::string &word) { return py::code_points(word).size(); };

    // read with very little confidence, and mostly one- and two-letter "words"
    if (confidence < config_.garbage_confidence_threshold && words.size() >= 3) {
        const auto short_words =
            std::ranges::count_if(words, [&](const std::string &w) { return characters_of(w) <= 2; });
        if (static_cast<double>(short_words) / static_cast<double>(words.size()) > 0.6) return true;
    }
    // a run of short "words" in capitals, and they are most of the line
    const Result<bool> run = short_word_sequence_->search(text);
    if (run && *run) {
        const auto capitals = std::ranges::count_if(
            words, [&](const std::string &w) { return characters_of(w) <= 2 && py::is_upper(w); });
        if (capitals >= 3 && static_cast<double>(capitals) / static_cast<double>(words.size()) > 0.5) return true;
    }
    // mostly capitals, with many spaces
    int64_t letters = 0, capital_letters = 0;
    for (char32_t c : characters) {
        if (!py::is_alpha(c)) continue;
        ++letters;
        if (py::is_upper(py::utf8(std::u32string_view(&c, 1)))) ++capital_letters;
    }
    if (letters > 0 && static_cast<double>(capital_letters) / static_cast<double>(letters) > 0.8) {
        const auto spaces = std::ranges::count(text, ' ');
        if (static_cast<double>(spaces) / static_cast<double>(characters.size()) > 0.3) return true;
    }
    return false;
}

std::string PostProcessor::clean_garbage(const std::string &text, TextFix &result) const {
    const std::vector<std::string> lines = subtitle_lines(text);
    if (lines.size() == 1) {
        if (is_garbage_line(text)) {
            count_fix(result, "garbage line removed", 1);
            return "";
        }
        return text;
    }
    std::string clean;
    bool first = true;
    for (const std::string &line : lines) {
        if (is_garbage_line(line)) {
            count_fix(result, "garbage line removed", 1);
            continue;
        }
        const std::string kept = remove_garbage_fragments(line, result);
        if (blank(kept)) continue;
        clean += (first ? "" : "\\N") + kept;
        first = false;
    }
    return clean;
}

std::string PostProcessor::remove_garbage_fragments(const std::string &text, TextFix &result) const {
    // garbage at the line's start with real text after it: "U B D N TR S A All units, report"
    const Result<std::optional<size_t>> end = short_word_sequence_->match_end(text);
    if (end && *end) {
        const std::string rest = py::strip(text.substr(**end));
        if (!rest.empty() && !is_garbage_line(rest)) {
            count_fix(result, "garbage prefix removed", 1);
            return rest;
        }
    }
    return text;
}

// ---- the user's rules ----

Result<std::string> PostProcessor::apply_replacement_rules(std::string text, TextFix &result) const {
    for (const ReplacementRule &rule : literal_rules_) {
        if (!rule.pattern.empty() && text.find(rule.pattern) == std::string::npos) continue;
        size_t count = 0;
        text = py_replace(text, rule.pattern, rule.replacement, &count);
        count_fix(result, rule.pattern + "→" + rule.replacement, static_cast<int64_t>(count));
    }
    auto apply = [&](const std::vector<Compiled> &rules, auto name) -> Result<bool> {
        for (const Compiled &rule : rules) {
            const Result<bool> found = rule.regex.search(text);
            if (!found) return std::unexpected(found.error());
            if (!*found) continue;
            size_t count = 0;
            Result<std::string> replaced = rule.regex.sub(rule.replacement, text, &count);
            if (!replaced) return std::unexpected(replaced.error());
            text = std::move(*replaced);
            count_fix(result, name(rule), static_cast<int64_t>(count));
        }
        return true;
    };
    if (const Result<bool> ok = apply(word_rules_, [](const Compiled &r) { return r.name + "→" + r.replacement; }); !ok)
        return std::unexpected(ok.error());
    if (const Result<bool> ok =
            apply(word_start_rules_, [](const Compiled &r) { return r.name + "→" + r.replacement + " (word start)"; });
        !ok)
        return std::unexpected(ok.error());
    if (const Result<bool> ok =
            apply(word_end_rules_, [](const Compiled &r) { return r.name + "→" + r.replacement + " (word end)"; });
        !ok)
        return std::unexpected(ok.error());
    if (const Result<bool> ok = apply(regex_rules_, [](const Compiled &r) { return "regex:" + r.name; }); !ok)
        return std::unexpected(ok.error());
    return text;
}

Result<std::string> PostProcessor::apply_confidence_rules(std::string text, double confidence, TextFix &result) const {
    if (confidence >= config_.low_confidence_threshold) return text; // read well enough: the reading is trusted
    for (const ReplacementRule &rule : confidence_rules_) {
        std::string changed;
        if (rule.rule_type == "literal") {
            changed = py_replace(text, rule.pattern, rule.replacement);
        } else if (rule.rule_type == "word_middle" || rule.rule_type == "word") {
            const std::string escaped = re_escape(rule.pattern);
            const PyRegex regex = own_pattern(
                rule.rule_type == "word" ? "\\b" + escaped + "\\b" : kWordMiddleBefore + escaped + kWordMiddleAfter);
            Result<std::string> replaced = regex.sub(rule.replacement, text);
            if (!replaced) return std::unexpected(replaced.error());
            changed = std::move(*replaced);
        } else {
            continue;
        }
        if (changed != text) {
            count_fix(result, rule.pattern + "→" + rule.replacement + " (low conf)", 1);
            text = std::move(changed);
        }
    }
    return text;
}

// ---- unknown words ----

bool PostProcessor::is_valid_word(const std::string &word) {
    if (validation_->is_known_word(word).is_known) return true;
    if (!spell_checker_) return false;
    return spell_checker_->check(word) || spell_checker_->check(py::lower_ascii(word)) ||
           spell_checker_->check(py::capitalize_ascii(word));
}

std::vector<std::string> PostProcessor::find_unknown_words(const std::string &text) {
    std::set<std::string> unknown;
    // words: [A-Za-z][A-Za-z']*[A-Za-z]|[A-Za-z] -- a run of letters and
    // apostrophes that starts and ends with a letter
    for (size_t i = 0; i < text.size();) {
        if (!ascii_letter(text[i])) {
            ++i;
            continue;
        }
        size_t end = i + 1;
        while (end < text.size() && (ascii_letter(text[end]) || text[end] == '\'')) ++end;
        while (text[end - 1] == '\'') --end;
        const std::string word = text.substr(i, end - i);
        i = end;
        if (word.find('\'') != std::string::npos) continue; // contractions may not be in a dictionary
        if (word.size() <= 2) continue;
        if (validation_->is_known_word(word, /*track_stats=*/true).is_known) continue;
        if (!is_valid_word(word)) {
            unknown.insert(word);
            validation_->stats().add_unknown(word);
        }
    }
    // each word once; the Python app's order is whatever its set gives, which differs from run to run
    return {unknown.begin(), unknown.end()};
}

} // namespace vsg::ocr
