// Text and number rules as Python has them. The app is a port of a Python
// program and has to give the same output, and Python's built-ins differ from
// the obvious C++ ones in the edge cases: round() sends a half to the even
// neighbour, strip() and split() know the Unicode spaces, splitlines() breaks
// on more than "\n", decoding with errors="replace" has exact rules for what
// one bad sequence is. Each function here is the Python operation named in
// its comment and nothing else. All text is UTF-8.

#ifndef VSG_BASE_PYTEXT_H
#define VSG_BASE_PYTEXT_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vsg::py {

// round(x) for a float: the nearest whole number, an exact half to the even one.
int64_t round_half_even(double x);

// round(x, ndigits) for a float and ndigits of 0 or more: x written with
// that many decimals (correctly rounded, an exact half to the even digit) and
// read back as a float.
double round_digits(double x, int ndigits);

// a / b for two whole numbers (Python's true division of ints): the exact
// quotient rounded once to the nearest double, a half to the even one. Not
// the same as dividing two doubles when a does not fit one exactly (above
// 2^53): that rounds twice. b must not be 0.
double int_true_divide(__int128 a, int64_t b);

// sum() of floats, as Python 3.12 and later add them up: with a running
// correction for what each addition loses (Neumaier's method), so the result
// is not the plain left-to-right sum.
double sum(std::span<const double> values);

// repr() and str() of a float: the fewest digits that give the same value
// back, always with a fraction ("10.0"), or with an exponent below 0.0001 and
// from 1e16 up ("1e-05", "1e+16"); "inf", "-inf", "nan".
std::string repr_float(double x);

// repr() of a str: in single quotes, or double quotes when it holds a single
// quote and no double one; a backslash, the quote in use, newline, carriage
// return and tab escaped, other characters below space as \xNN.
// Not covered: characters outside ASCII that Python does not call printable.
std::string repr_str(std::string_view text);

// str.isspace() for one character.
bool is_space(char32_t c);

// `not text.strip()`: nothing is left once whitespace is removed.
bool is_blank(std::string_view text);

// text.strip(), text.rstrip() and text.rstrip("\n").
std::string strip(std::string_view text);
std::string rstrip(std::string_view text);
std::string rstrip_newlines(std::string_view text);

// text.split(): the pieces between runs of whitespace, none of them empty.
std::vector<std::string> split(std::string_view text);

// text.splitlines(keepends=True): lines end at \n, \r, \r\n, \v, \f, \x1c,
// \x1d, \x1e, \x85, U+2028 and U+2029, and keep their ending.
std::vector<std::string> splitlines_keepends(std::string_view text);

// bytes.decode("utf-8", errors="replace"), given back as UTF-8: every
// ill-formed sequence becomes one U+FFFD.
std::string decode_utf8_replace(std::string_view bytes);

// What a text-mode pipe does to line endings (newline=None): \r\n and a lone
// \r both become \n.
std::string universal_newlines(std::string_view text);

// int(text) for the plain cases: whitespace around it ignored, an optional
// sign, ASCII digits with single underscores allowed between digits. Empty
// when Python would raise.
// Not covered: non-ASCII digits and numbers beyond 64 bits (both absent here).
std::optional<int64_t> to_int(std::string_view text);

// shlex.quote(text): the text as one shell word.
std::string shell_quote(std::string_view text);

// text.upper() / text.lower() for the ASCII letters only (enough wherever the
// result is compared with ASCII text).
std::string upper_ascii(std::string_view text);
std::string lower_ascii(std::string_view text);

// text.capitalize() for ASCII: first letter upper, the rest lower.
std::string capitalize_ascii(std::string_view text);

// pathlib: Path(path).name and Path(path).stem.
std::string path_name(std::string_view path);
std::string path_stem(std::string_view path);

// pathlib: str(Path(path)). Repeated slashes become one, "." parts and a
// trailing slash go; ".." parts stay. An empty path is ".".
std::string path_str(std::string_view path);

// pathlib: str(Path(dir) / name). A name that is an absolute path replaces dir.
std::string path_join(std::string_view dir, std::string_view name);

// pathlib: str(Path(path).with_suffix(suffix)): the last suffix of the name is
// replaced, or the suffix added when the name has none.
std::string path_with_suffix(std::string_view path, std::string_view suffix);

} // namespace vsg::py

#endif
