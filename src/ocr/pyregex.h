// A regular expression written for Python, run here: the patterns of the
// OCR fix-up rules. The user's own rules (replacements.json) were written
// for Python's module "re", Subtitle Edit's for the package "regex" that the
// Python app hands them to; both kinds are files the user has and edits.
//
// PCRE2 does the matching, but it is not given the pattern as written. The
// pattern is read here by Python's rules (what is a repeat count, what a
// backslash means, which groups there are, what a pattern is refused for)
// and written out again in the few plain constructs whose meaning is the
// same in both. What Python and PCRE2 would decide differently is decided
// here, from Python's own tables:
//
//   * \w, \d, \s and \b: which characters are a word's, a digit, a space.
//     The two Python modules do not agree with each other on these, nor
//     with PCRE2. "re" goes by str.isalnum() and str.isspace()
//     (src/base/pytext.h), "regex" by its own tables
//     (pyregex_tables.inc).
//   * case ignored ((?i)): which characters are the same letter. Each
//     letter is written out as the list of characters it matches, from
//     tables made by matching in the two modules.
//   * ^, $ and the dot: written out by what they mean in Python.
//
// What is not carried over is refused with its own message number, so the
// rule is left out and the log says so, rather than run with another
// meaning. Not carried over:
//   both:   \N{name}; a group referred to where case is ignored; a
//           character that cannot be in UTF-8 text (\ud800)
//   re:     the flag "a" (ASCII only); group names that are not ASCII
//   regex:  everything that package has beyond "re" except \p{..} with a
//           general category (\p{L}, \p{Lu}, ...), (?<name>...), look-behind
//           of any width PCRE2 takes, and flags switched in the middle of
//           a pattern. So: fuzzy matching, sets inside sets, [[:alpha:]],
//           \K, \G, \X, \R, \h, \m, \M, \L<..>, recursion, (?|...),
//           conditions, the flags a b e f p r u w x and V1, a "{" that is
//           no repeat count, a repeated ^ or \b, \1 pointing forward, a
//           group name used twice, and a negated list holding a kind of
//           character and its opposite ([^\S\s]: the package matches every
//           character with it, where it should match none).
// Also refused there: a pattern PCRE2 itself cannot take (a repeat count
// over 65,535, a look-behind it cannot measure).
//
// Port of what the Python app uses of the two modules: compile, search,
// match, finditer, sub with a replacement template, and re.escape.

#ifndef VSG_OCR_PYREGEX_H
#define VSG_OCR_PYREGEX_H

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"

namespace vsg::ocr {

enum class RegexDialect {
    Re,    // Python's own module "re"
    Regex, // the package "regex", with no flags given
};

// Where a match is, in bytes of the UTF-8 text.
struct RegexSpan {
    size_t start = 0;
    size_t end = 0;

    bool operator==(const RegexSpan &) const = default;
};

struct RegexCode; // the compiled pattern (pyregex.cpp)

class PyRegex {
  public:
    // Msg::OcrPatternInvalid: Python refuses the pattern too.
    // Msg::OcrPatternNotCarried: the pattern uses something this does not
    // carry over (see above). Python takes most such patterns; whether it
    // takes this one is not looked into further.
    static Result<PyRegex> compile(std::string_view pattern, RegexDialect dialect);

    // pattern.search(text) is not None
    Result<bool> search(std::string_view text) const;
    // pattern.match(text): where the match at the text's start ends
    Result<std::optional<size_t>> match_end(std::string_view text) const;
    // [m.span() for m in pattern.finditer(text)]
    Result<std::vector<RegexSpan>> find_all(std::string_view text) const;
    // pattern.sub(replacement, text); `count`: how many matches were replaced.
    // Msg::OcrReplacementInvalid: the replacement is one Python refuses
    // (a group that is not there, \q); found before anything is matched.
    Result<std::string> sub(std::string_view replacement, std::string_view text, size_t *count = nullptr) const;

    size_t groups() const;
    // What PCRE2 was given, for the tests.
    const std::string &translated() const;

  private:
    std::shared_ptr<const RegexCode> code_;
};

// re.escape(text)
std::string re_escape(std::string_view text);

} // namespace vsg::ocr

#endif
