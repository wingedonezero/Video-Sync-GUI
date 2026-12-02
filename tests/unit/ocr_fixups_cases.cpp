// `vsg-unit pyregex <cases.json>`: regular expressions written for Python
// run through src/ocr/pyregex.h. A JSON object per case:
//   "match"    a pattern on texts: whether it is taken, and for each text
//              where it matches, whether it is found at all, where a match
//              at the start ends, and the text with a replacement put in
//   "members"  every character there is that a pattern matches, as ranges
//   "fold"     for each of a list of characters, which of the others it
//              matches when case is ignored
//   "pytext"   src/base/pytext.h's letters, capitals and spaces, as ranges
//
// `vsg-unit ocr-fixups <request.json>`: lines of text through the fix-ups
// (src/ocr/postprocess.h) with the files of OCR folders. A JSON object per
// run: what each line became, the fixes counted, the unknown words.
//
// tests/test_pyregex.py and tests/test_ocr_fixups.py compare both with what
// Python's "re", the package "regex" and the Python app's postprocess.py gave.

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "base/pytext.h"
#include "ocr/postprocess.h"
#include "ocr/pyregex.h"

namespace {

using nlohmann::json;
using namespace vsg::ocr;
using vsg::Msg;
using vsg::Result;

const char *refusal(Msg code) {
    switch (code) {
    case Msg::OcrPatternInvalid: return "invalid";
    case Msg::OcrPatternNotCarried: return "not_carried";
    case Msg::OcrReplacementInvalid: return "bad_replacement";
    default: return "failed";
    }
}

RegexDialect dialect_of(const json &c) {
    return c["dialect"] == "re" ? RegexDialect::Re : RegexDialect::Regex;
}

// Where each byte of a text is, counted in characters (Python's positions).
std::vector<size_t> character_positions(const std::string &text) {
    std::vector<size_t> at(text.size() + 1);
    size_t count = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        at[i] = count;
        if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) ++count;
    }
    at[text.size()] = count;
    return at;
}

json match_case(const json &c, const json &all_texts) {
    const Result<PyRegex> regex = PyRegex::compile(c["pattern"].get<std::string>(), dialect_of(c));
    if (!regex) return {{"status", refusal(regex.error().code)}, {"why", regex.error().text}};
    json texts = json::array();
    for (const json &entry : c.contains("texts") ? c["texts"] : all_texts) {
        const std::string text = entry;
        const std::vector<size_t> at = character_positions(text);
        json one = json::object();
        if (const auto spans = regex->find_all(text)) {
            one["spans"] = json::array();
            for (const RegexSpan &span : *spans) one["spans"].push_back({at[span.start], at[span.end]});
        } else {
            one["spans"] = refusal(spans.error().code);
        }
        if (const auto found = regex->search(text)) one["search"] = *found;
        if (const auto end = regex->match_end(text)) one["match"] = *end ? json(at[**end]) : json(nullptr);
        if (c.contains("replacement") && !c["replacement"].is_null()) {
            size_t count = 0;
            if (const auto replaced = regex->sub(c["replacement"].get<std::string>(), text, &count))
                one["sub"] = {*replaced, count};
            else
                one["sub"] = refusal(replaced.error().code);
        }
        texts.push_back(std::move(one));
    }
    return {{"status", "ok"}, {"groups", regex->groups()}, {"texts", texts}};
}

// Characters in rising order as runs: first and last of each.
using Runs = std::vector<std::pair<uint32_t, uint32_t>>;
void add_to_ranges(Runs &ranges, char32_t c) {
    if (!ranges.empty() && ranges.back().second + 1 == c)
        ranges.back().second = c;
    else
        ranges.emplace_back(c, c);
}
json runs_json(const Runs &ranges) {
    json out = json::array();
    for (const auto &[first, last] : ranges) out.push_back({first, last});
    return out;
}

std::u32string every_character() {
    std::u32string all;
    for (char32_t c = 0; c < 0x110000; ++c)
        if (c < 0xD800 || c > 0xDFFF) all += c;
    return all;
}

// The characters of `text` a pattern matches one at a time.
Result<std::vector<char32_t>> matched_characters(const PyRegex &regex, const std::string &text) {
    const auto spans = regex.find_all(text);
    if (!spans) return std::unexpected(spans.error());
    std::vector<char32_t> out;
    out.reserve(spans->size());
    for (const RegexSpan &span : *spans) {
        // one character of UTF-8, read by its first byte
        const auto byte = [&](size_t i) { return static_cast<unsigned char>(text[span.start + i]); };
        const size_t length = span.end - span.start;
        const size_t expected = span.start == text.size() ? 0
                                : byte(0) < 0x80          ? 1
                                : byte(0) >= 0xF0         ? 4
                                : byte(0) >= 0xE0         ? 3
                                                          : 2;
        if (length != expected || length == 0)
            return vsg::fail(Msg::OcrPatternRunFailed, "a match that is not one character");
        char32_t c = length == 1 ? byte(0) : byte(0) & (0x3Fu >> (length - 1));
        for (size_t i = 1; i < length; ++i) c = (c << 6) | (byte(i) & 0x3Fu);
        out.push_back(c);
    }
    return out;
}

// Every character a pattern one character wide matches. The pattern is
// run as "(?:pattern)+" over a text of every character in rising order, so
// each match is a run of characters (one match per character would be a
// million calls a pattern); flags at the pattern's start stay in front.
json members_case(const json &c, const std::string &everything) {
    const std::string pattern = c["pattern"];
    size_t flags_end = 0;
    if (pattern.starts_with("(?") && pattern.find(')') != std::string::npos && pattern.find(')') <= 5 &&
        pattern.find_first_of(":<=!#") > pattern.find(')'))
        flags_end = pattern.find(')') + 1;
    const Result<PyRegex> regex =
        PyRegex::compile(pattern.substr(0, flags_end) + "(?:" + pattern.substr(flags_end) + ")+", dialect_of(c));
    if (!regex) return {{"status", refusal(regex.error().code)}, {"why", regex.error().text}};
    const auto spans = regex->find_all(everything);
    if (!spans) return {{"status", "failed"}, {"why", spans.error().text}};
    const auto character_at = [&](size_t at) {
        const auto byte = [&](size_t i) { return static_cast<unsigned char>(everything[at + i]); };
        const size_t length = byte(0) < 0x80 ? 1 : byte(0) >= 0xF0 ? 4 : byte(0) >= 0xE0 ? 3 : 2;
        char32_t ch = length == 1 ? byte(0) : byte(0) & (0x3Fu >> (length - 1));
        for (size_t i = 1; i < length; ++i) ch = (ch << 6) | (byte(i) & 0x3Fu);
        return ch;
    };
    Runs ranges;
    for (const RegexSpan &span : *spans) {
        size_t last = span.end - 1;
        while ((static_cast<unsigned char>(everything[last]) & 0xC0) == 0x80) --last;
        const char32_t from = character_at(span.start), to = character_at(last);
        if (from < 0xD800 && to > 0xDFFF) { // the text has no surrogates: a run across their place is two
            ranges.emplace_back(from, 0xD7FF);
            ranges.emplace_back(0xE000, to);
        } else {
            ranges.emplace_back(from, to);
        }
    }
    return {{"status", "ok"}, {"ranges", runs_json(ranges)}};
}

json fold_case(const json &c) {
    std::u32string candidates;
    for (const json &entry : c["candidates"]) candidates += static_cast<char32_t>(entry.get<uint32_t>());
    const std::string text = vsg::py::utf8(candidates);
    json pairs = json::array();
    for (char32_t ch : candidates) {
        const Result<PyRegex> regex =
            PyRegex::compile("(?i)" + re_escape(vsg::py::utf8(std::u32string(1, ch))), dialect_of(c));
        if (!regex) return {{"status", refusal(regex.error().code)}, {"why", regex.error().text}};
        const auto matched = matched_characters(*regex, text);
        if (!matched) return {{"status", "failed"}, {"why", matched.error().text}};
        for (char32_t other : *matched)
            if (other != ch) pairs.push_back({static_cast<uint32_t>(ch), static_cast<uint32_t>(other)});
    }
    return {{"status", "ok"}, {"pairs", pairs}};
}

json pytext_case() {
    Runs alpha, upper, not_upper_after_capital, space;
    for (char32_t c : every_character()) {
        const std::string one = vsg::py::utf8(std::u32string(1, c));
        if (vsg::py::is_alpha(c)) add_to_ranges(alpha, c);
        if (vsg::py::is_upper(one)) add_to_ranges(upper, c);
        if (!vsg::py::is_upper("A" + one)) add_to_ranges(not_upper_after_capital, c);
        if (vsg::py::is_space_text(one)) add_to_ranges(space, c);
    }
    return {{"alpha", runs_json(alpha)},
            {"upper", runs_json(upper)},
            {"not_upper_after_capital", runs_json(not_upper_after_capital)},
            {"space", runs_json(space)},
            {"texts",
             {vsg::py::is_upper(""), vsg::py::is_upper("AB"), vsg::py::is_upper("A1 B"), vsg::py::is_upper("Ab"),
              vsg::py::is_upper("12"), vsg::py::is_space_text(""), vsg::py::is_space_text(" \t\x1c"),
              vsg::py::is_space_text(" a")}}};
}

json fixups_run(const json &run) {
    PostProcessConfig config;
    const json &set = run["config"];
    config.cleanup_enabled = set.value("cleanup_enabled", true);
    config.low_confidence_threshold = set.value("low_confidence_threshold", 60.0);
    config.garbage_confidence_threshold = set.value("garbage_confidence_threshold", 35.0);
    config.enable_unambiguous_fixes = set.value("enable_unambiguous_fixes", true);
    config.enable_confidence_fixes = set.value("enable_confidence_fixes", true);
    config.enable_dictionary_validation = set.value("enable_dictionary_validation", true);
    config.enable_garbage_detection = set.value("enable_garbage_detection", true);
    config.enable_subtitle_edit = set.value("enable_subtitle_edit", true);
    config.use_spell_checker = run.value("machine", false);
    Notes notes;
    PostProcessor processor(run["path"].get<std::string>(), config, &notes);
    json lines = json::array();
    for (const json &line : run["lines"]) {
        const Result<vsg::ocr::TextFix> fixed = processor.process(line[0].get<std::string>(), line[1].get<double>());
        if (!fixed) {
            lines.push_back({{"error", refusal(fixed.error().code)}});
            continue;
        }
        json fixes = json::array();
        for (const auto &[name, count] : fixed->fixes_applied) fixes.push_back({name, count});
        lines.push_back({{"text", fixed->text},
                         {"fixes", fixes},
                         {"unknown", fixed->unknown_words},
                         {"modified", fixed->was_modified}});
    }
    json left_out = json::array(); // the rules that could not be used, by message number
    for (const Note &note : notes)
        if (note.code == Msg::OcrPatternInvalid || note.code == Msg::OcrPatternNotCarried)
            left_out.push_back(static_cast<int>(note.code));
    const vsg::ocr::ValidationStats &stats = processor.validation().stats();
    return {{"lines", lines},
            {"left_out", left_out},
            {"spell_checker", processor.has_spell_checker()},
            {"se_corrector", processor.has_se_corrector()},
            {"unknown_seen", stats.unknown_words},
            {"validated", stats.total_validated}};
}

json parse_file(const char *path) {
    std::ifstream in(path);
    return json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
}

} // namespace

int run_pyregex_cases(const char *path) {
    const json request = parse_file(path);
    std::string everything;
    for (const json &c : request["cases"]) {
        json out;
        if (c["kind"] == "match") {
            out = match_case(c, request.value("texts", json::array()));
        } else if (c["kind"] == "members") {
            if (everything.empty()) everything = vsg::py::utf8(every_character());
            out = members_case(c, everything);
        } else if (c["kind"] == "fold") {
            out = fold_case(c);
        } else {
            out = pytext_case();
        }
        std::printf("%s\n", out.dump().c_str());
    }
    return 0;
}

int run_ocr_fixups_cases(const char *path) {
    const json request = parse_file(path);
    for (const json &run : request["runs"]) std::printf("%s\n", fixups_run(run).dump().c_str());
    return 0;
}
