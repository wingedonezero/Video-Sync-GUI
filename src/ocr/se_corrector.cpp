#include "ocr/se_corrector.h"

#include <utility>

#include "base/pytext.h"

namespace vsg::ocr {
namespace {

// str.strip(".,!?;:\"'()-")
std::string strip_punctuation(const std::string &word) {
    static const std::string_view marks = ".,!?;:\"'()-";
    const size_t first = word.find_first_not_of(marks);
    if (first == std::string::npos) return "";
    return word.substr(first, word.find_last_not_of(marks) - first + 1);
}

bool ends_with(const std::string &text, const std::string &end) {
    return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
}

// The regex package's \s, which splits a line into words here; it is not
// str.isspace() (U+001C to U+001F are spaces only to the latter).
bool regex_space(char32_t c) {
    return (c >= 0x9 && c <= 0xD) || c == 0x20 || c == 0x85 || c == 0xA0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

// re.findall(r"\S+|\s+", text): the line in pieces, words and the spaces between.
std::vector<std::string> words_and_spaces(const std::string &text) {
    std::vector<std::string> pieces;
    const std::u32string all = py::code_points(text);
    for (size_t i = 0; i < all.size();) {
        const bool space = regex_space(all[i]);
        size_t end = i;
        while (end < all.size() && regex_space(all[end]) == space) ++end;
        pieces.push_back(py::utf8(std::u32string_view(all).substr(i, end - i)));
        i = end;
    }
    return pieces;
}

} // namespace

std::string py_replace(const std::string &text, const std::string &from, const std::string &to, size_t *count) {
    std::string out;
    size_t found = 0;
    if (from.empty()) {
        for (char32_t c : py::code_points(text)) {
            out += to;
            py::append_utf8(out, c);
            ++found;
        }
        out += to;
        ++found;
    } else {
        size_t at = 0;
        for (size_t next; (next = text.find(from, at)) != std::string::npos; at = next + from.size()) {
            out.append(text, at, next - at);
            out += to;
            ++found;
        }
        out.append(text, at, std::string::npos);
    }
    if (count) *count = found;
    return out;
}

std::string dollar_groups(const std::string &replacement, RegexDialect dialect) {
    // re.sub(r'\$(\d+)', r'\\\1', replacement), in the module the pattern is for
    static const PyRegex for_re = *PyRegex::compile("\\$(\\d+)", RegexDialect::Re);
    static const PyRegex for_regex = *PyRegex::compile("\\$(\\d+)", RegexDialect::Regex);
    const Result<std::string> out = (dialect == RegexDialect::Re ? for_re : for_regex).sub("\\\\\\1", replacement);
    return out ? *out : replacement;
}

SeCorrector::SeCorrector(SeDictionaries dictionaries, const SpellChecker *spell_checker,
                         const ValidationManager *manager, Notes *notes)
    : dictionaries_(std::move(dictionaries)), spell_checker_(spell_checker), manager_(manager) {
    for (const SeRule &rule : dictionaries_.regex_rules) {
        Result<PyRegex> regex = PyRegex::compile(rule.from_text, RegexDialect::Regex);
        if (!regex) {
            if (notes)
                notes->push_back(
                    {LogLevel::Warning, regex.error().code, "Subtitle Edit rule left out: " + regex.error().text});
            continue;
        }
        regexes_.push_back({rule.from_text, std::move(*regex), dollar_groups(rule.to_text, RegexDialect::Regex)});
    }
    for (const SeRule &rule : dictionaries_.whole_words)
        whole_words_[rule.from_text] = rule.to_text; // of two rules for one word the later counts
}

bool SeCorrector::is_protected(const std::string &word) const {
    if (py::code_points(word).size() <= 1) return true; // very short words are left alone
    const std::string clean = strip_punctuation(word);
    return clean.empty() || manager_->is_protected_word(clean);
}

bool SeCorrector::is_valid_fix_result(const std::string &word) const {
    const std::string clean = strip_punctuation(word);
    return !clean.empty() && manager_->is_valid_fix_result(clean);
}

bool SeCorrector::try_fix_word(const std::string &word, std::string &fixed, std::string &description) const {
    // the word as it stands first, marks and all: rules like "/'m" -> "I'm" have the marks in them
    if (const auto whole = whole_words_.find(word); whole != whole_words_.end() && is_valid_fix_result(whole->second)) {
        fixed = whole->second;
        description = "whole_word: " + word + " -> " + whole->second;
        return true;
    }
    // then without what is around it that is neither letter nor number
    const std::u32string all = py::code_points(word);
    size_t first = 0, last = all.size();
    while (first < last && !py::is_alnum(all[first])) ++first;
    while (last > first && !py::is_alnum(all[last - 1])) --last;
    if (first == last) return false;
    const std::u32string_view view(all);
    const std::string prefix = py::utf8(view.substr(0, first)), suffix = py::utf8(view.substr(last));
    const std::string clean = py::utf8(view.substr(first, last - first));
    if (is_protected(clean)) return false; // a word some list knows is not touched
    if (const auto whole = whole_words_.find(clean);
        whole != whole_words_.end() && is_valid_fix_result(whole->second)) {
        fixed = prefix + whole->second + suffix;
        description = "whole_word: " + clean + " -> " + whole->second;
        return true;
    }
    for (const SeRule &rule : dictionaries_.partial_words) {
        if (clean.find(rule.from_text) == std::string::npos) continue;
        const std::string changed = py_replace(clean, rule.from_text, rule.to_text);
        if (is_valid_fix_result(changed)) {
            fixed = prefix + changed + suffix;
            description = "partial_word: " + rule.from_text + " -> " + rule.to_text;
            return true;
        }
    }
    return false;
}

Result<SeCorrector::Fixed> SeCorrector::apply(const std::string &original) const {
    Fixed result;
    std::string text = original;
    std::vector<std::string> &fixes = result.fixes;

    // ---- the whole line: always applied ----
    for (const SeRule &rule : dictionaries_.whole_lines) {
        if (py::strip(text) == rule.from_text) {
            text = rule.to_text;
            fixes.push_back("whole_line: " + rule.from_text + " -> " + rule.to_text);
            break;
        }
    }
    for (const SeRule &rule : dictionaries_.begin_lines) {
        if (text.starts_with(rule.from_text)) {
            text = rule.to_text + text.substr(rule.from_text.size());
            fixes.push_back("begin_line: " + rule.from_text + " -> " + rule.to_text);
        }
    }
    for (const SeRule &rule : dictionaries_.end_lines) {
        if (ends_with(text, rule.from_text)) {
            text = text.substr(0, text.size() - rule.from_text.size()) + rule.to_text;
            fixes.push_back("end_line: " + rule.from_text + " -> " + rule.to_text);
        }
    }
    for (const SeRule &rule : dictionaries_.partial_lines_always) {
        if (text.find(rule.from_text) != std::string::npos) {
            text = py_replace(text, rule.from_text, rule.to_text);
            fixes.push_back("partial_always: " + rule.from_text + " -> " + rule.to_text);
        }
    }
    for (const SeRule &rule : dictionaries_.partial_words_always) {
        if (text.find(rule.from_text) != std::string::npos) {
            text = py_replace(text, rule.from_text, rule.to_text);
            fixes.push_back("partial_word_always: " + rule.from_text + " -> " + rule.to_text);
        }
    }
    for (const RegexRule &rule : regexes_) {
        const Result<bool> found = rule.regex.search(text);
        if (!found) return std::unexpected(found.error());
        if (!*found) continue;
        Result<std::string> replaced = rule.regex.sub(rule.replacement, text);
        if (!replaced) return std::unexpected(replaced.error());
        text = std::move(*replaced);
        fixes.push_back("regex: " + rule.pattern);
    }

    // ---- word by word: only with a spell checker to judge the results ----
    if (spell_checker_) {
        std::string rebuilt;
        for (const std::string &piece : words_and_spaces(text)) {
            std::string fixed, description;
            if (!py::is_space_text(piece) && try_fix_word(piece, fixed, description)) {
                fixes.push_back(description);
                rebuilt += fixed;
            } else {
                rebuilt += piece;
            }
            // (the Python code also lists here the words it could not fix
            // and does not know; the list is thrown away by its caller)
        }
        text = std::move(rebuilt);

        // Splitting run-together words ("thisis" -> "this is"). As the
        // Python app has it, no word is ever split: the question "does a
        // word list know this word?" is asked in a way that is always
        // answered yes (the answer object is taken for true, not its
        // is_known), so every word is kept as it is. What the step does do
        // is put the words of each line back together with single spaces,
        // and that is counted as a fix when it changed the line.
        if (!dictionaries_.word_split_list.empty()) {
            std::string spaced;
            size_t line_start = 0;
            for (bool more = true; more;) {
                const size_t line_end = text.find('\n', line_start);
                more = line_end != std::string::npos;
                const std::vector<std::string> words = py::split(
                    std::string_view(text).substr(line_start, more ? line_end - line_start : std::string::npos));
                for (size_t i = 0; i < words.size(); ++i) spaced += (i ? " " : "") + words[i];
                if (more) spaced += '\n';
                line_start = line_end + 1;
            }
            if (spaced != text) {
                fixes.emplace_back("word_split");
                text = std::move(spaced);
            }
        }
    }
    result.text = std::move(text);
    return result;
}

} // namespace vsg::ocr
