// See pyregex.h. The pattern is read as Python reads it:
//   "re":    /usr/lib/python3.13/re/_parser.py (_parse, _escape,
//            _class_escape, _parse_flags, getwidth, parse_template) and the
//            look-behind check of re/_compiler.py
//   "regex": regex/_regex_core.py (parse_sequence, parse_paren,
//            parse_escape, parse_set, parse_quantifier,
//            _compile_replacement), of the release named in
//            pyregex_tables.inc
// and written out for PCRE2 with nothing left for PCRE2 to interpret but
// groups, repeats, look-arounds and lists of characters.

#include "ocr/pyregex.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <utility>

#include <pcre2.h>

#include "base/pytext.h"

namespace vsg::ocr {
namespace {

#include "ocr/pyregex_tables.inc"

// ---- what the two modules take a character for ----

template <size_t N> bool in_ranges(const char32_t (&table)[N][2], char32_t c) {
    size_t low = 0, high = N;
    while (low < high) {
        const size_t mid = (low + high) / 2;
        if (table[mid][1] < c)
            low = mid + 1;
        else
            high = mid;
    }
    return low < N && table[low][0] <= c;
}

bool is_word(RegexDialect dialect, char32_t c) {
    return dialect == RegexDialect::Re ? (c == U'_' || py::is_alnum(c)) : in_ranges(kRegexWordRanges, c);
}
bool is_digit(RegexDialect dialect, char32_t c) {
    return dialect == RegexDialect::Re ? py::decimal_digit(c) >= 0 : in_ranges(kRegexDigitRanges, c);
}
bool is_space(RegexDialect dialect, char32_t c) {
    return dialect == RegexDialect::Re ? py::is_space(c) : in_ranges(kRegexSpaceRanges, c);
}

using Range = std::pair<char32_t, char32_t>;

// The characters that, with case ignored, match as well when one of
// `low`..`high` is written in a pattern.
template <size_t N>
void add_partners(const char32_t (&table)[N][2], char32_t low, char32_t high, std::vector<Range> &out) {
    size_t first = 0, last = N;
    while (first < last) {
        const size_t mid = (first + last) / 2;
        if (table[mid][0] < low)
            first = mid + 1;
        else
            last = mid;
    }
    for (; first < N && table[first][0] <= high; ++first) out.emplace_back(table[first][1], table[first][1]);
}

// The numbers of the questions PCRE2 asks back while matching (callouts):
// each is true or false of the place the match has reached.
enum Question : int {
    AtBoundary = 1, // \b
    NotAtBoundary,  // \B
    NextIsWord,     // \w: the next character is there and is a word's
    NextIsNotWord,  // \W: the next character is there and is not
    NextIsDigit,
    NextIsNotDigit,
    NextIsSpace,
    NextIsNotSpace,
};

std::string ask(int question) {
    return "(?C" + std::to_string(question) + ")";
}
const char *const kAnyCharacter = "(?s:.)";

std::string hex(char32_t c) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    do {
        out.insert(out.begin(), digits[c & 0xF]);
        c >>= 4;
    } while (c != 0);
    return "\\x{" + out + "}";
}

std::string ranges_text(const std::vector<Range> &ranges) {
    std::string out;
    for (const Range &r : ranges) {
        out += hex(r.first);
        if (r.second != r.first) out += "-" + hex(r.second);
    }
    return out;
}

// ---- reading the pattern ----

// A pattern's width in characters can be asked of a look-behind; Python
// counts it up to 2^64.
using Wide = unsigned __int128;
const Wide kMaxWidth = Wide(1) << 64;
const uint64_t kMaxRepeat = 0xFFFFFFFFull; // Python's MAXREPEAT: "no upper end"
const char32_t kEnd = 0xFFFFFFFF;

Wide capped(Wide w) {
    return std::min(w, kMaxWidth);
}

struct Flags {
    bool ignore_case = false;
    bool multiline = false;
    bool dotall = false;
    bool verbose = false;
};

// One thing a repeat can follow.
struct Item {
    enum Kind { Plain, Anchor, Repeat };
    std::string out;
    Wide low = 0, high = 0; // how many characters it matches
    Kind kind = Plain;
};

// A run of items, or several runs with "|" between.
struct Part {
    std::string out;
    Wide low = 0, high = 0;
};

// One member of a [...] list.
struct Member {
    enum Kind { Character, Category, Property };
    Kind kind = Character;
    char32_t c = 0;       // Character
    int question = 0;     // Category: NextIsWord, ...
    std::string property; // Property: as PCRE2 writes it
};

bool ascii_digit(char32_t c) {
    return c >= U'0' && c <= U'9';
}
bool octal_digit(char32_t c) {
    return c >= U'0' && c <= U'7';
}
bool ascii_letter(char32_t c) {
    return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z');
}
int hex_value(char32_t c) {
    if (ascii_digit(c)) return static_cast<int>(c - U'0');
    if (c >= U'a' && c <= U'f') return static_cast<int>(c - U'a') + 10;
    if (c >= U'A' && c <= U'F') return static_cast<int>(c - U'A') + 10;
    return -1;
}
bool identifier(std::u32string_view name) {
    if (name.empty() || ascii_digit(name[0])) return false;
    return std::ranges::all_of(name, [](char32_t c) { return c == U'_' || ascii_digit(c) || ascii_letter(c); });
}
bool all_ascii(std::u32string_view name) {
    return std::ranges::all_of(name, [](char32_t c) { return c < 0x80; });
}
bool all_digits(std::u32string_view name) {
    return !name.empty() && std::ranges::all_of(name, ascii_digit);
}

// The general categories \p{..} is carried over for; the regex package and
// PCRE2 10.49 both hold Unicode 17's (tests/test_pyregex.py compares them
// for every character).
bool known_category(std::u32string_view name) {
    static const std::u32string_view names[] = {U"L",  U"Lu", U"Ll", U"Lt", U"Lm", U"Lo", U"M",  U"Mn", U"Mc",
                                                U"Me", U"N",  U"Nd", U"Nl", U"No", U"P",  U"Pc", U"Pd", U"Ps",
                                                U"Pe", U"Pi", U"Pf", U"Po", U"S",  U"Sm", U"Sc", U"Sk", U"So",
                                                U"Z",  U"Zs", U"Zl", U"Zp", U"C",  U"Cc", U"Cf", U"Co", U"Cn"};
    return std::ranges::find(names, name) != std::end(names);
}

class Translator {
  public:
    Translator(std::u32string pattern, RegexDialect dialect) : text_(std::move(pattern)), dialect_(dialect) {}

    // The pattern for PCRE2, or nothing when it is refused (why() and carried() say more).
    std::optional<std::string> run() {
        const Part whole = alternation(true);
        if (!refused_ && pos_ < text_.size()) refuse(true, "unbalanced parenthesis");
        // "re": a condition may name a group further on, but it has to be there in the end
        if (!refused_ && furthest_condition_ >= groups())
            refuse(true, "invalid group reference " + std::to_string(furthest_condition_));
        if (refused_) return std::nullopt;
        least_width_ = whole.low;
        return whole.out;
    }
    // The fewest characters a match can have.
    uint64_t least_width() const { return static_cast<uint64_t>(std::min(least_width_, kMaxWidth - 1)); }

    const std::string &why() const { return why_; }
    bool python_refuses_too() const { return invalid_; }
    size_t group_count() const { return groups() - 1; }
    const std::map<std::string, size_t> &names() const { return names_; }

  private:
    bool re() const { return dialect_ == RegexDialect::Re; }

    // ---- the text ----
    char32_t peek() const { return pos_ < text_.size() ? text_[pos_] : kEnd; }
    char32_t get() { return pos_ < text_.size() ? text_[pos_++] : kEnd; }
    bool match(char32_t c) {
        if (peek() != c) return false;
        ++pos_;
        return true;
    }
    // After a refusal the text counts as read to its end, so every loop stops.
    void refuse(bool python_too, std::string why) {
        if (!refused_) {
            refused_ = true;
            invalid_ = python_too;
            why_ = std::move(why);
        }
        pos_ = text_.size();
    }
    void invalid(std::string why) { refuse(true, std::move(why)); }
    void not_carried(std::string what) { refuse(false, std::move(what)); }

    std::u32string digits() {
        std::u32string out;
        while (ascii_digit(peek())) out += get();
        return out;
    }
    // A count as written; anything Python would call too large comes back as kMaxRepeat.
    static uint64_t number(std::u32string_view text) {
        if (text.size() > 10) return kMaxRepeat;
        uint64_t value = 0;
        for (char32_t c : text) value = value * 10 + (c - U'0');
        return std::min(value, kMaxRepeat);
    }
    // Everything up to `terminator`, which is read too.
    std::optional<std::u32string> until(char32_t terminator, const char *what) {
        std::u32string out;
        for (;;) {
            const char32_t c = get();
            if (c == kEnd) {
                invalid(std::string("missing ") + what);
                return std::nullopt;
            }
            if (c == terminator) break;
            out += c;
        }
        if (out.empty()) {
            invalid(std::string("missing ") + what);
            return std::nullopt;
        }
        return out;
    }

    // ---- groups ----
    size_t groups() const { return group_widths_.size(); } // one more than there are groups, as in Python
    bool closed(size_t group) const { return group < groups() && group_widths_[group].has_value(); }
    size_t open_group(const std::u32string *name) {
        const size_t group = groups();
        group_widths_.emplace_back();
        if (name) {
            const std::string key = py::utf8(*name);
            if (names_.contains(key)) {
                if (re())
                    invalid("redefinition of group name " + key);
                else
                    not_carried("a group name used twice");
            }
            names_[key] = group;
        }
        return group;
    }
    // "re": inside a look-behind a group can be referred to only when it was closed before the look-behind began.
    void check_lookbehind_group(size_t group) {
        if (!lookbehind_groups_) return;
        if (!closed(group))
            invalid("cannot refer to an open group");
        else if (group >= *lookbehind_groups_)
            invalid("cannot refer to group defined in the same lookbehind subpattern");
    }
    Item reference(size_t group) {
        Item item;
        if (!closed(group)) {
            invalid("cannot refer to an open group");
            return item;
        }
        if (re()) check_lookbehind_group(group);
        // Python compares the two texts letter by letter in lower case; PCRE2 is never told to ignore case
        if (flags_.ignore_case) not_carried("a group referred to where case is ignored");
        item.out = "\\g{" + std::to_string(group) + "}";
        item.low = group_widths_[group]->first;
        item.high = group_widths_[group]->second;
        return item;
    }

    // ---- single characters ----
    bool usable(char32_t c) {
        if (c > 0x10FFFF) {
            invalid("a character number past the last one");
            return false;
        }
        if (c >= 0xD800 && c <= 0xDFFF) {
            not_carried("a character that cannot be in UTF-8 text");
            return false;
        }
        return true;
    }
    void add_case_partners(char32_t low, char32_t high, std::vector<Range> &out) const {
        if (re())
            add_partners(kReFoldPairs, low, high, out);
        else
            add_partners(kRegexFoldPairs, low, high, out);
    }
    Item literal(char32_t c) {
        Item item;
        if (!usable(c)) return item;
        item.low = item.high = 1;
        std::vector<Range> all{{c, c}};
        if (flags_.ignore_case) add_case_partners(c, c, all);
        item.out = all.size() == 1 ? hex(c) : "[" + ranges_text(all) + "]";
        return item;
    }
    static Item anchor(std::string out) {
        Item item;
        item.out = std::move(out);
        item.kind = Item::Anchor;
        return item;
    }
    static Item category(int question) {
        Item item;
        item.out = ask(question) + kAnyCharacter;
        item.low = item.high = 1;
        return item;
    }
    static int category_question(char32_t letter) {
        switch (letter) {
        case U'w': return NextIsWord;
        case U'W': return NextIsNotWord;
        case U'd': return NextIsDigit;
        case U'D': return NextIsNotDigit;
        case U's': return NextIsSpace;
        case U'S': return NextIsNotSpace;
        default: return 0;
        }
    }
    static std::optional<char32_t> control_escape(char32_t letter) {
        switch (letter) {
        case U'a': return U'\a';
        case U'b': return U'\b';
        case U'f': return U'\f';
        case U'n': return U'\n';
        case U'r': return U'\r';
        case U't': return U'\t';
        case U'v': return U'\v';
        default: return std::nullopt;
        }
    }
    // \xHH, \uHHHH, \UHHHHHHHH: exactly that many digits.
    std::optional<char32_t> hex_escape(char32_t letter) {
        const int wanted = letter == U'x' ? 2 : letter == U'u' ? 4 : 8;
        uint64_t value = 0;
        for (int i = 0; i < wanted; ++i) {
            const int digit = hex_value(peek());
            if (digit < 0) {
                invalid("incomplete escape");
                return std::nullopt;
            }
            get();
            value = value * 16 + static_cast<uint64_t>(digit);
        }
        if (value > 0x10FFFF) {
            invalid("bad escape");
            return std::nullopt;
        }
        return static_cast<char32_t>(value);
    }
    // "regex": \p{Lu}, \P{Lu}, \p{^Lu}, \pL
    std::optional<std::string> property(bool positive) {
        std::u32string name;
        const char32_t c = get();
        if (c == U'{') {
            if (match(U'^')) positive = !positive;
            while (peek() != kEnd && peek() != U'}') name += get();
            if (!match(U'}')) {
                not_carried("\\p without a closing brace");
                return std::nullopt;
            }
        } else if (c != kEnd && std::u32string_view(U"CLMNPSZ").find(c) != std::u32string_view::npos) {
            name = c;
        } else {
            not_carried("\\p that names no property");
            return std::nullopt;
        }
        if (!known_category(name)) {
            not_carried("\\p{" + py::utf8(name) +
                        "}: only the general categories by their short names are carried over");
            return std::nullopt;
        }
        // with case ignored the regex package takes a capital, a small and a title letter for one another
        if (flags_.ignore_case && (name == U"Lu" || name == U"Ll" || name == U"Lt")) {
            not_carried("\\p{" + py::utf8(name) + "} where case is ignored");
            return std::nullopt;
        }
        return std::string(positive ? "\\p{" : "\\P{") + py::utf8(name) + "}";
    }

    // ---- a backslash outside a list ----
    Item escape() {
        const char32_t c = get();
        if (c == kEnd) {
            invalid("bad escape (end of pattern)");
            return {};
        }
        if (c == U'A') return anchor("\\A");
        if (c == U'Z') return anchor("\\z");
        if (c == U'b') return anchor(ask(AtBoundary));
        if (c == U'B') return anchor(ask(NotAtBoundary));
        if (const int question = category_question(c)) return category(question);
        if (c == U'x' || c == U'u' || c == U'U') {
            const std::optional<char32_t> value = hex_escape(c);
            return value ? literal(*value) : Item{};
        }
        if (c == U'N') {
            not_carried("\\N{name}");
            return {};
        }
        if (const std::optional<char32_t> control = control_escape(c)) return literal(*control);
        return re() ? escape_re(c) : escape_regex(c);
    }
    Item escape_re(char32_t c) {
        if (c == U'0') { // \0, \0d, \0dd: a character by its octal number
            uint32_t value = 0;
            for (int i = 0; i < 2 && octal_digit(peek()); ++i) value = value * 8 + (get() - U'0');
            return literal(value);
        }
        if (ascii_digit(c)) { // three octal digits are a character, anything else a group
            std::u32string number_text{c};
            if (ascii_digit(peek())) {
                number_text += get();
                if (octal_digit(number_text[0]) && octal_digit(number_text[1]) && octal_digit(peek())) {
                    number_text += get();
                    const uint32_t value =
                        (number_text[0] - U'0') * 64 + (number_text[1] - U'0') * 8 + (number_text[2] - U'0');
                    if (value > 0377) {
                        invalid("octal escape value outside of range 0-0o377");
                        return {};
                    }
                    return literal(value);
                }
            }
            const size_t group = number(number_text);
            if (group >= groups()) {
                invalid("invalid group reference " + std::to_string(group));
                return {};
            }
            return reference(group);
        }
        if (ascii_letter(c)) {
            invalid("bad escape \\" + py::utf8(std::u32string(1, c)));
            return {};
        }
        return literal(c);
    }
    Item escape_regex(char32_t c) {
        if (c == U'p' || c == U'P') {
            const std::optional<std::string> written = property(c == U'p');
            Item item;
            if (written) {
                item.out = *written;
                item.low = item.high = 1;
            }
            return item;
        }
        if (c == U'g') { // \g<name> or \g<number>
            if (!match(U'<')) {
                not_carried("\\g without a group");
                return {};
            }
            const std::optional<std::u32string> name = until(U'>', "group name");
            return name ? named_reference(*name) : Item{};
        }
        if (c == U'0') {
            uint32_t value = 0;
            for (int i = 0; i < 2 && octal_digit(peek()); ++i) value = value * 8 + (get() - U'0');
            return literal(value);
        }
        if (ascii_digit(c)) {
            std::u32string number_text{c};
            if (ascii_digit(peek())) {
                number_text += get();
                if (octal_digit(number_text[0]) && octal_digit(number_text[1]) && octal_digit(peek())) {
                    const uint32_t value =
                        ((number_text[0] - U'0') * 64 + (number_text[1] - U'0') * 8 + (get() - U'0')) & 0x1FF;
                    return literal(value);
                }
            }
            return numbered_reference(number(number_text));
        }
        if (ascii_letter(c)) { // \K, \G, \X, \R, \h, \m, \M, \L: the package's own; any other letter it refuses itself
            if (std::u32string_view(U"KGXRhmML").find(c) != std::u32string_view::npos)
                not_carried("\\" + py::utf8(std::u32string(1, c)));
            else
                invalid("bad escape \\" + py::utf8(std::u32string(1, c)));
            return {};
        }
        return literal(c);
    }
    // "regex": a group by number that may not be there yet
    Item numbered_reference(size_t group) {
        if (group == 0 || group >= groups()) {
            not_carried("a reference to a group further on");
            return {};
        }
        return reference(group);
    }
    Item named_reference(const std::u32string &name) {
        if (all_digits(name)) return numbered_reference(number(name));
        if (!all_ascii(name)) {
            not_carried("a group name that is not ASCII");
            return {};
        }
        const auto found = names_.find(py::utf8(name));
        if (found == names_.end()) {
            invalid("unknown group name " + py::utf8(name));
            return {};
        }
        return reference(found->second);
    }

    // ---- a [...] list ----
    Member character_member(char32_t c) {
        Member member;
        member.c = c;
        usable(c);
        return member;
    }
    Member class_escape() {
        Member member;
        const char32_t c = get();
        if (c == kEnd) {
            invalid("bad escape (end of pattern)");
            return member;
        }
        if (const int question = category_question(c)) {
            member.kind = Member::Category;
            member.question = question;
            return member;
        }
        if (const std::optional<char32_t> control = control_escape(c)) return character_member(*control);
        if (c == U'x' || c == U'u' || c == U'U') {
            const std::optional<char32_t> value = hex_escape(c);
            return value ? character_member(*value) : member;
        }
        if (c == U'N') {
            not_carried("\\N{name}");
            return member;
        }
        if (!re() && (c == U'p' || c == U'P')) {
            if (const std::optional<std::string> written = property(c == U'p')) {
                member.kind = Member::Property;
                member.property = *written;
            }
            return member;
        }
        if (octal_digit(c)) { // in a list a number is always a character
            uint32_t value = c - U'0';
            for (int i = 0; i < 2 && octal_digit(peek()); ++i) value = value * 8 + (get() - U'0');
            if (re() && value > 0377) {
                invalid("octal escape value outside of range 0-0o377");
                return member;
            }
            return character_member(value);
        }
        if (ascii_digit(c) || ascii_letter(c)) {
            invalid("bad escape \\" + py::utf8(std::u32string(1, c)));
            return member;
        }
        return character_member(c);
    }
    // "regex": one item of a list
    Member set_item() {
        if (match(U'\\')) return class_escape();
        if (peek() == U'[' && pos_ + 1 < text_.size() && text_[pos_ + 1] == U':') {
            not_carried("[:name:] in a list");
            return {};
        }
        const char32_t c = get();
        if (c == kEnd) {
            invalid("unterminated character set");
            return {};
        }
        return character_member(c);
    }

    Item char_class() {
        const bool negate = match(U'^');
        std::vector<Range> ranges;
        std::vector<int> questions;
        std::vector<std::string> property_list;
        auto add = [&](const Member &member) {
            if (member.kind == Member::Character)
                ranges.emplace_back(member.c, member.c);
            else if (member.kind == Member::Category)
                questions.push_back(member.question);
            else
                property_list.push_back(member.property);
        };
        auto add_range = [&](const Member &from, const Member &to) {
            if (to.c < from.c)
                invalid("bad character range");
            else
                ranges.emplace_back(from.c, to.c);
        };
        if (re()) {
            for (bool any = false;; any = true) {
                const char32_t c = get();
                if (c == kEnd) {
                    invalid("unterminated character set");
                    break;
                }
                if (c == U']' && any) break;
                const Member first = c == U'\\' ? class_escape() : character_member(c);
                if (!match(U'-')) {
                    add(first);
                    continue;
                }
                const char32_t that = get();
                if (that == kEnd) {
                    invalid("unterminated character set");
                    break;
                }
                if (that == U']') { // a "-" at the end is itself
                    add(first);
                    add(character_member(U'-'));
                    break;
                }
                const Member last = that == U'\\' ? class_escape() : character_member(that);
                if (first.kind != Member::Character || last.kind != Member::Character)
                    invalid("bad character range");
                else
                    add_range(first, last);
            }
        } else {
            for (bool any = false;; any = true) {
                if (any && match(U']')) break;
                const Member first = set_item();
                if (refused_) break;
                if (first.kind != Member::Character || !match(U'-')) {
                    add(first);
                    continue;
                }
                if (peek() == U']') {
                    add(first);
                    add(character_member(U'-'));
                    continue;
                }
                const Member last = set_item();
                if (refused_) break;
                if (last.kind != Member::Character) { // [a-\d]: an "a", a "-" and the digits
                    add(first);
                    add(character_member(U'-'));
                    add(last);
                } else {
                    add_range(first, last);
                }
            }
        }
        Item item;
        if (refused_) return item;
        std::string properties;
        for (const std::string &one : property_list) properties += one;
        if (!re() && negate) {
            // "[^\S\s]" matches nothing by its meaning; the regex package matches every character with it
            auto opposite_question = [&](int q) {
                return std::ranges::find(questions, q % 2 ? q + 1 : q - 1) != questions.end();
            };
            auto opposite_property = [&](const std::string &p) {
                std::string other = p;
                other[1] = p[1] == 'p' ? 'P' : 'p';
                return std::ranges::find(property_list, other) != property_list.end();
            };
            if (std::ranges::any_of(questions, opposite_question) ||
                std::ranges::any_of(property_list, opposite_property)) {
                not_carried("a negated list that holds a kind of character and its opposite");
                return item;
            }
        }
        item.low = item.high = 1;
        if (flags_.ignore_case) {
            const size_t written = ranges.size();
            for (size_t i = 0; i < written; ++i) add_case_partners(ranges[i].first, ranges[i].second, ranges);
        }
        const std::string listed = ranges_text(ranges) + properties;
        if (questions.empty()) {
            item.out = (negate ? "[^" : "[") + listed + "]";
        } else if (!negate) { // one of the kinds of character, or one of the listed
            item.out = "(?>";
            for (size_t i = 0; i < questions.size(); ++i)
                item.out += (i ? "|" : "") + ask(questions[i]) + kAnyCharacter;
            if (!listed.empty()) item.out += "|[" + listed + "]";
            item.out += ")";
        } else { // none of the kinds (each one's opposite holds), and none of the listed
            for (int question : questions) item.out += ask(question % 2 ? question + 1 : question - 1);
            item.out += listed.empty() ? std::string(kAnyCharacter) : "[^" + listed + "]";
        }
        return item;
    }

    // ---- repeats ----
    void repeat(char32_t c, std::vector<Item> &items) {
        uint64_t low = 0, high = kMaxRepeat;
        if (c == U'?') {
            high = 1;
        } else if (c == U'+') {
            low = 1;
        } else if (c == U'{') {
            const size_t here = pos_;
            bool is_count = true;
            std::u32string low_text, high_text;
            if (re()) {
                if (peek() == U'}') {
                    items.push_back(literal(c));
                    return;
                }
                low_text = digits();
                if (match(U','))
                    high_text = digits();
                else
                    high_text = low_text;
                is_count = match(U'}');
            } else {
                low_text = digits();
                if (match(U','))
                    high_text = digits();
                else if (low_text.empty())
                    is_count = false;
                else
                    high_text = low_text;
                if (is_count) is_count = match(U'}');
            }
            if (!is_count) {
                if (!re()) { // the package tries it as a fuzzy match before taking the brace as itself
                    not_carried("a { that is no repeat count");
                    return;
                }
                pos_ = here;
                items.push_back(literal(c));
                return;
            }
            if (!low_text.empty()) low = number(low_text);
            if (!high_text.empty()) high = number(high_text);
            if (low >= kMaxRepeat || (!high_text.empty() && high >= kMaxRepeat)) {
                invalid("the repetition number is too large");
                return;
            }
            if (high < low) {
                invalid("min repeat greater than max repeat");
                return;
            }
        }
        if (items.empty() || (re() && items.back().kind == Item::Anchor)) {
            invalid("nothing to repeat");
            return;
        }
        if (items.back().kind == Item::Repeat) {
            invalid("multiple repeat");
            return;
        }
        if (items.back().kind == Item::Anchor) {
            not_carried("a repeated position (^, $, \\b)");
            return;
        }
        Item &item = items.back();
        const char *suffix = match(U'?') ? "?" : match(U'+') ? "+" : "";
        item.out = "(?:" + item.out + "){" + std::to_string(low) + "," +
                   (high == kMaxRepeat ? "" : std::to_string(high)) + "}" + suffix;
        const Wide one_high = item.high;
        item.low = capped(item.low * low);
        item.high = high == kMaxRepeat && one_high != 0 ? kMaxWidth : capped(one_high * high);
        item.kind = Item::Repeat;
    }

    // ---- groups ----
    // The inside of a group up to its ")"; flags switched inside end with it.
    Part body() {
        const Flags saved = flags_;
        Part inside = alternation(false);
        if (!match(U')')) invalid("missing ), unterminated subpattern");
        flags_ = saved;
        return inside;
    }
    static Item wrapped(const char *open, const Part &inside) {
        Item item;
        item.out = open + inside.out + ")";
        item.low = inside.low;
        item.high = inside.high;
        return item;
    }
    Item capturing(const std::u32string *name) {
        const size_t group = open_group(name);
        const Part inside = body();
        if (!refused_) group_widths_[group] = {inside.low, inside.high};
        return wrapped("(", inside);
    }
    Item look_around(bool behind, bool positive) {
        const std::optional<size_t> outer = lookbehind_groups_;
        if (behind && re() && !lookbehind_groups_) lookbehind_groups_ = groups();
        const Part inside = body();
        if (behind && re()) {
            lookbehind_groups_ = outer;
            if (!refused_ && inside.low != inside.high) invalid("look-behind requires fixed-width pattern");
        }
        Item item;
        item.out = std::string("(?") + (behind ? "<" : "") + (positive ? "=" : "!") + inside.out + ")";
        return item; // matches no characters itself
    }
    static bool flag_letter(char32_t c) {
        return c != kEnd && std::u32string_view(U"iLmsxau").find(c) != std::u32string_view::npos;
    }
    static bool set_flag(Flags &flags, char32_t letter) {
        switch (letter) {
        case U'i': flags.ignore_case = true; return true;
        case U'm': flags.multiline = true; return true;
        case U's': flags.dotall = true; return true;
        case U'x': flags.verbose = true; return true;
        default: return false;
        }
    }
    // (?flags), (?flags:...), (?flags-flags:...), starting at the first letter.
    // "re": only i, m, s, x and u; "regex": only i, m and s.
    std::optional<Item> flags_group(char32_t c, bool at_start) {
        Flags on, off;
        auto take = [&](Flags &into, char32_t letter) {
            if (re() && letter == U'L')
                invalid("bad inline flags: cannot use 'L' flag with a str pattern");
            else if (re() && letter == U'u')
                return;
            else if ((!re() && letter == U'x') || !set_flag(into, letter))
                not_carried("the flag " + py::utf8(std::u32string(1, letter)));
        };
        auto known = [&](char32_t letter) { return re() ? flag_letter(letter) : ascii_letter(letter); };
        if (c != U'-') {
            for (;;) {
                take(on, c);
                c = get();
                if (c == kEnd) invalid("missing -, : or )");
                if (c == kEnd || c == U')' || c == U'-' || c == U':') break;
                if (!known(c)) {
                    invalid("unknown flag");
                    break;
                }
            }
        }
        if (refused_) return std::nullopt;
        if (c == U')') { // from here on
            if (re()) {
                if (!at_start) {
                    invalid("global flags not at the start of the expression");
                    return std::nullopt;
                }
            }
            flags_.ignore_case |= on.ignore_case;
            flags_.multiline |= on.multiline;
            flags_.dotall |= on.dotall;
            flags_.verbose |= on.verbose;
            return std::nullopt;
        }
        if (c == U'-') {
            c = get();
            if (c == kEnd || !known(c)) {
                invalid("missing flag");
                return std::nullopt;
            }
            for (;;) {
                if (re() && (c == U'a' || c == U'u' || c == U'L'))
                    invalid("bad inline flags: cannot turn off flags 'a', 'u' and 'L'");
                else
                    take(off, c);
                c = get();
                if (c == kEnd) invalid("missing :");
                if (c == kEnd || c == U':' || (!re() && c == U')')) break;
                if (!known(c)) {
                    invalid("unknown flag");
                    break;
                }
            }
            if (refused_) return std::nullopt;
        }
        if ((on.ignore_case && off.ignore_case) || (on.multiline && off.multiline) || (on.dotall && off.dotall) ||
            (on.verbose && off.verbose)) {
            invalid("bad inline flags: flag turned on and off");
            return std::nullopt;
        }
        const Flags saved = flags_;
        flags_.ignore_case = (flags_.ignore_case || on.ignore_case) && !off.ignore_case;
        flags_.multiline = (flags_.multiline || on.multiline) && !off.multiline;
        flags_.dotall = (flags_.dotall || on.dotall) && !off.dotall;
        flags_.verbose = (flags_.verbose || on.verbose) && !off.verbose;
        if (c == U')') return std::nullopt; // "regex": (?i-s) switches from here to the end of the group it is in
        Part inside = alternation(false);
        if (!match(U')')) invalid("missing ), unterminated subpattern");
        flags_ = saved;
        return wrapped("(?:", inside);
    }
    // "re": (?(1)yes|no), (?(name)yes|no)
    Item condition() {
        Item item;
        const std::optional<std::u32string> name = until(U')', "group name");
        if (!name) return item;
        size_t group = 0;
        if (all_digits(*name)) {
            group = number(*name);
            if (group == 0) {
                invalid("bad group number");
                return item;
            }
            if (group >= groups()) furthest_condition_ = std::max(furthest_condition_, group);
        } else {
            if (!all_ascii(*name)) {
                not_carried("a group name that is not ASCII");
                return item;
            }
            const auto found = names_.find(py::utf8(*name));
            if (found == names_.end()) {
                invalid("unknown group name " + py::utf8(*name));
                return item;
            }
            group = found->second;
        }
        check_lookbehind_group(group);
        const Flags saved = flags_;
        const Part yes = sequence(false);
        std::optional<Part> no;
        if (match(U'|')) {
            no = sequence(false);
            if (peek() == U'|') invalid("conditional backref with more than two branches");
        }
        if (!match(U')')) invalid("missing ), unterminated subpattern");
        flags_ = saved;
        item.out = "(?(" + std::to_string(group) + ")" + yes.out + (no ? "|" + no->out : "") + ")";
        item.low = no ? std::min(yes.low, no->low) : 0;
        item.high = no ? std::max(yes.high, no->high) : yes.high;
        return item;
    }
    // After a "(". Nothing comes back for a comment and for flags that only switch.
    std::optional<Item> group(bool at_start) {
        if (!match(U'?')) {
            if (!re() && peek() == U'*' && pos_ + 1 < text_.size() && ascii_letter(text_[pos_ + 1])) {
                not_carried("(*VERB)");
                return std::nullopt;
            }
            return capturing(nullptr);
        }
        const char32_t c = get();
        if (c == kEnd) {
            invalid("unexpected end of pattern");
            return std::nullopt;
        }
        if (c == U'P') {
            if (match(U'<')) {
                const std::optional<std::u32string> name = group_name(U'>');
                return name ? std::optional<Item>(capturing(&*name)) : std::nullopt;
            }
            if (match(U'=')) {
                const std::optional<std::u32string> name = group_name(U')');
                if (!name) return std::nullopt;
                if (!re()) return named_reference(*name);
                const auto found = names_.find(py::utf8(*name));
                if (found == names_.end()) {
                    invalid("unknown group name " + py::utf8(*name));
                    return std::nullopt;
                }
                return reference(found->second);
            }
            if (!re() && (peek() == U'>' || peek() == U'&'))
                not_carried("a call of a group");
            else
                invalid("unknown extension ?P");
            return std::nullopt;
        }
        if (c == U':') return wrapped("(?:", body());
        if (c == U'#') {
            for (;;) {
                const char32_t inside = get();
                if (inside == kEnd) {
                    invalid("missing ), unterminated comment");
                    break;
                }
                if (inside == U')') break;
                if (inside == U'\\') get(); // "\)" does not end it
            }
            return std::nullopt;
        }
        if (c == U'=' || c == U'!') return look_around(false, c == U'=');
        if (c == U'<') {
            if (peek() == U'=' || peek() == U'!') return look_around(true, get() == U'=');
            if (re()) {
                invalid("unknown extension ?<");
                return std::nullopt;
            }
            const std::optional<std::u32string> name = group_name(U'>');
            return name ? std::optional<Item>(capturing(&*name)) : std::nullopt;
        }
        if (c == U'(') {
            if (!re()) {
                not_carried("a condition");
                return std::nullopt;
            }
            return condition();
        }
        if (c == U'>') return wrapped("(?>", body());
        if (!re() && (c == U'|' || c == U'R' || c == U'&' || ascii_digit(c) ||
                      ((c == U'+' || c == U'-') && ascii_digit(peek())))) {
            not_carried("(?|...), or a call of a group");
            return std::nullopt;
        }
        if (c == U'-' || (re() ? flag_letter(c) : ascii_letter(c))) return flags_group(c, at_start);
        invalid("unknown extension ?" + py::utf8(std::u32string(1, c)));
        return std::nullopt;
    }
    std::optional<std::u32string> group_name(char32_t terminator) {
        std::optional<std::u32string> name = until(terminator, "group name");
        if (!name) return name;
        if (!all_ascii(*name)) {
            not_carried("a group name that is not ASCII");
            return std::nullopt;
        }
        if (!identifier(*name) && !(terminator == U')' && !re() && all_digits(*name))) {
            invalid("bad character in group name");
            return std::nullopt;
        }
        return name;
    }

    // ---- runs and alternatives ----
    Part sequence(bool first) {
        std::vector<Item> items;
        for (;;) {
            const char32_t c = peek();
            if (c == kEnd || c == U'|' || c == U')') break;
            get();
            if (flags_.verbose) { // "re": spaces and comments in the pattern are not part of it
                if (c == U' ' || (c >= U'\t' && c <= U'\r')) continue;
                if (c == U'#') {
                    for (char32_t skipped = get(); skipped != kEnd && skipped != U'\n';) skipped = get();
                    continue;
                }
            }
            if (c == U'\\') {
                items.push_back(escape());
            } else if (c == U'[') {
                items.push_back(char_class());
            } else if (c == U'*' || c == U'+' || c == U'?' || c == U'{') {
                repeat(c, items);
            } else if (c == U'.') {
                Item item;
                item.out = flags_.dotall ? kAnyCharacter : "[^\\x{a}]";
                item.low = item.high = 1;
                items.push_back(std::move(item));
            } else if (c == U'(') {
                if (std::optional<Item> item = group(first && items.empty())) items.push_back(std::move(*item));
            } else if (c == U'^') {
                items.push_back(anchor(flags_.multiline ? "(?:\\A|(?<=\\x{a}))" : "\\A"));
            } else if (c == U'$') {
                items.push_back(anchor(flags_.multiline ? "(?=\\x{a}|\\z)" : "(?=\\x{a}?\\z)"));
            } else {
                items.push_back(literal(c));
            }
        }
        Part part;
        for (const Item &item : items) {
            part.out += item.out;
            part.low = capped(part.low + item.low);
            part.high = capped(part.high + item.high);
        }
        return part;
    }
    Part alternation(bool top) {
        Part all = sequence(top);
        while (match(U'|')) {
            const Part next = sequence(false);
            all.out += "|" + next.out;
            all.low = std::min(all.low, next.low);
            all.high = std::max(all.high, next.high);
        }
        return all;
    }

    std::u32string text_;
    size_t pos_ = 0;
    RegexDialect dialect_;
    Flags flags_;
    std::vector<std::optional<std::pair<Wide, Wide>>> group_widths_{std::nullopt}; // [0] is the whole pattern's place
    std::map<std::string, size_t> names_;
    std::optional<size_t> lookbehind_groups_;
    size_t furthest_condition_ = 0;
    Wide least_width_ = 0;
    bool refused_ = false;
    bool invalid_ = false;
    std::string why_;
};

// ---- the questions PCRE2 asks back ----

char32_t character_at(const unsigned char *text, size_t at, size_t length) {
    const unsigned char first = text[at];
    if (first < 0x80) return first;
    const int more = first >= 0xF0 ? 3 : first >= 0xE0 ? 2 : 1;
    char32_t c = static_cast<char32_t>(first & (0x3F >> more));
    for (int i = 1; i <= more && at + static_cast<size_t>(i) < length; ++i)
        c = (c << 6) | (text[at + static_cast<size_t>(i)] & 0x3F);
    return c;
}
size_t character_before(const unsigned char *text, size_t at) {
    do --at;
    while (at > 0 && (text[at] & 0xC0) == 0x80);
    return at;
}

int answer(pcre2_callout_block *block, void *data) {
    const RegexDialect dialect = *static_cast<const RegexDialect *>(data);
    const unsigned char *text = block->subject;
    const size_t length = block->subject_length, at = block->current_position;
    const bool has_next = at < length;
    const char32_t next = has_next ? character_at(text, at, length) : 0;
    bool yes = false;
    switch (block->callout_number) {
    case AtBoundary:
    case NotAtBoundary: {
        const bool word_before = at > 0 && is_word(dialect, character_at(text, character_before(text, at), length));
        const bool word_after = has_next && is_word(dialect, next);
        if (block->callout_number == AtBoundary) yes = word_before != word_after;
        // in empty text "re" (before Python 3.14) finds no place that is not a boundary; "regex" finds one
        else
            yes = word_before == word_after && (length != 0 || dialect == RegexDialect::Regex);
        break;
    }
    case NextIsWord: yes = has_next && is_word(dialect, next); break;
    case NextIsNotWord: yes = has_next && !is_word(dialect, next); break;
    case NextIsDigit: yes = has_next && is_digit(dialect, next); break;
    case NextIsNotDigit: yes = has_next && !is_digit(dialect, next); break;
    case NextIsSpace: yes = has_next && is_space(dialect, next); break;
    case NextIsNotSpace: yes = has_next && !is_space(dialect, next); break;
    default: break;
    }
    return yes ? 0 : 1; // 1: not here, try another way
}

std::string pcre2_message(int code) {
    unsigned char buffer[256];
    const int length = pcre2_get_error_message(code, buffer, sizeof buffer);
    return length > 0 ? std::string(reinterpret_cast<const char *>(buffer), static_cast<size_t>(length))
                      : "PCRE2 error " + std::to_string(code);
}

} // namespace

struct RegexCode {
    pcre2_code *compiled = nullptr;
    RegexDialect dialect = RegexDialect::Re;
    size_t groups = 0;
    uint64_t least_width = 0;
    std::map<std::string, size_t> names;
    std::string pattern;
    std::string translated;

    ~RegexCode() { pcre2_code_free(compiled); }
};

namespace {

// One text being matched: where each match is, and what its groups took.
class Run {
  public:
    Run(const RegexCode &code, std::string_view text);
    ~Run() {
        pcre2_match_context_free(context_);
        pcre2_match_data_free(data_);
    }
    Run(const Run &) = delete;
    Run &operator=(const Run &) = delete;

    // The next match from `start` on: true, false (none), or why matching failed.
    Result<bool> next(size_t start, uint32_t options) {
        const int rc = pcre2_match(code_.compiled, subject_, text_.size(), start,
                                   options | (checked_ ? PCRE2_NO_UTF_CHECK : 0u), data_, context_);
        checked_ = true;
        if (rc == PCRE2_ERROR_NOMATCH) return false;
        if (rc < 0)
            return fail(Msg::OcrPatternRunFailed,
                        "the pattern " + code_.pattern + " could not be matched: " + pcre2_message(rc));
        return true;
    }
    RegexSpan span(size_t group = 0) const {
        const PCRE2_SIZE *found = pcre2_get_ovector_pointer(data_);
        return {found[2 * group], found[2 * group + 1]};
    }
    bool has(size_t group) const { return pcre2_get_ovector_pointer(data_)[2 * group] != PCRE2_UNSET; }
    std::string_view text() const { return text_; }

    // Every match, as finditer and sub go through a text: after a match of
    // no characters the next one may start at the same place, but not be
    // empty there again.
    template <class Each> Result<size_t> each(Each &&found) {
        size_t count = 0;
        bool last_was_empty = false;
        for (size_t from = 0;; ++count) {
            const Result<bool> more = next(from, last_was_empty ? PCRE2_NOTEMPTY_ATSTART : 0u);
            if (!more) return std::unexpected(more.error());
            if (!*more) break;
            const RegexSpan at = span();
            found(at);
            last_was_empty = at.end == at.start;
            from = at.end;
        }
        return count;
    }

  private:
    const RegexCode &code_;
    std::string_view text_;
    const unsigned char *subject_;
    pcre2_match_data *data_;
    pcre2_match_context *context_;
    bool checked_ = false;
};

Run::Run(const RegexCode &code, std::string_view text)
    : code_(code), text_(text), subject_(reinterpret_cast<const unsigned char *>(text.empty() ? "" : text.data())),
      data_(pcre2_match_data_create_from_pattern(code.compiled, nullptr)),
      context_(pcre2_match_context_create(nullptr)) {
    pcre2_set_callout(context_, &answer, const_cast<RegexDialect *>(&code.dialect));
}

// ---- the replacement ----

// A replacement, read: text to copy and groups to put in.
struct Piece {
    std::string text;
    std::optional<size_t> group;
};

class Template {
  public:
    Template(std::u32string text, const RegexCode &code) : text_(std::move(text)), code_(code) {}

    Result<std::vector<Piece>> read() {
        while (pos_ < text_.size() && problem_.empty()) {
            const char32_t c = text_[pos_++];
            if (c != U'\\') {
                py::append_utf8(literal_, c);
                continue;
            }
            if (pos_ >= text_.size()) {
                problem_ = "bad escape (end of pattern)";
                break;
            }
            const char32_t escaped = text_[pos_++];
            if (code_.dialect == RegexDialect::Re)
                escape_re(escaped);
            else
                escape_regex(escaped);
        }
        if (!problem_.empty())
            return fail(carried_ ? Msg::OcrReplacementInvalid : Msg::OcrPatternNotCarried,
                        "the replacement " + py::utf8(text_) + ": " + problem_);
        flush();
        return std::move(pieces_);
    }

  private:
    char32_t peek() const { return pos_ < text_.size() ? text_[pos_] : kEnd; }
    void flush() {
        if (!literal_.empty()) pieces_.push_back({std::move(literal_), std::nullopt});
        literal_.clear();
    }
    // `checked`: refused here when there is no such group. The regex package
    // lets "\2" through and fails only when a match is replaced.
    void group(uint64_t index, bool checked = true) {
        if (index > code_.groups && checked) {
            problem_ = "invalid group reference " + std::to_string(index);
            return;
        }
        flush();
        pieces_.push_back({"", static_cast<size_t>(index)});
    }
    void character(uint64_t value) {
        if (value > 0x10FFFF)
            problem_ = "a character number past the last one";
        else if (value >= 0xD800 && value <= 0xDFFF) {
            problem_ = "a character that cannot be in UTF-8 text";
            carried_ = false;
        } else
            py::append_utf8(literal_, static_cast<char32_t>(value));
    }
    static std::optional<char32_t> control(char32_t letter) {
        switch (letter) {
        case U'a': return U'\a';
        case U'b': return U'\b';
        case U'f': return U'\f';
        case U'n': return U'\n';
        case U'r': return U'\r';
        case U't': return U'\t';
        case U'v': return U'\v';
        default: return std::nullopt;
        }
    }
    // \g<name> or \g<number>, after the "g"
    void named_group() {
        if (peek() != U'<') {
            problem_ = "missing <";
            return;
        }
        ++pos_;
        const size_t end = text_.find(U'>', pos_);
        if (end == std::u32string::npos || end == pos_) {
            problem_ = "missing group name";
            return;
        }
        const std::u32string name = text_.substr(pos_, end - pos_);
        pos_ = end + 1;
        if (all_digits(name)) {
            group(name.size() > 10 ? kMaxRepeat : std::stoull(py::utf8(name)));
            return;
        }
        const auto found = code_.names.find(py::utf8(name));
        if (found == code_.names.end())
            problem_ = "unknown group name " + py::utf8(name);
        else
            group(found->second);
    }
    void escape_re(char32_t c) {
        if (c == U'g') {
            named_group();
        } else if (c == U'0') { // \0 and up to two more octal digits
            uint32_t value = 0;
            for (int i = 0; i < 2 && octal_digit(peek()); ++i) value = value * 8 + (text_[pos_++] - U'0');
            character(value & 0xFF);
        } else if (ascii_digit(c)) { // three octal digits are a character, one or two digits a group
            uint32_t number = c - U'0';
            if (ascii_digit(peek())) {
                const char32_t second = text_[pos_++];
                number = number * 10 + (second - U'0');
                if (octal_digit(c) && octal_digit(second) && octal_digit(peek())) {
                    const uint32_t value = (c - U'0') * 64 + (second - U'0') * 8 + (text_[pos_++] - U'0');
                    if (value > 0377)
                        problem_ = "octal escape value outside of range 0-0o377";
                    else
                        character(value);
                    return;
                }
            }
            group(number);
        } else if (const std::optional<char32_t> known = c == U'\\' ? std::optional<char32_t>(U'\\') : control(c)) {
            py::append_utf8(literal_, *known);
        } else if (ascii_letter(c)) {
            problem_ = "bad escape \\" + py::utf8(std::u32string(1, c));
        } else { // any other escaped character stays as written, backslash and all
            literal_ += '\\';
            py::append_utf8(literal_, c);
        }
    }
    void escape_regex(char32_t c) {
        if (ascii_letter(c)) {
            if (const std::optional<char32_t> known = control(c)) {
                py::append_utf8(literal_, *known);
            } else if (c == U'x' || c == U'u' || c == U'U') {
                const int wanted = c == U'x' ? 2 : c == U'u' ? 4 : 8;
                uint64_t value = 0;
                for (int i = 0; i < wanted; ++i) {
                    const int digit = hex_value(peek());
                    if (digit < 0) {
                        problem_ = "incomplete escape";
                        return;
                    }
                    ++pos_;
                    value = value * 16 + static_cast<uint64_t>(digit);
                }
                character(value);
            } else if (c == U'g') {
                named_group();
            } else if (c == U'N') {
                problem_ = "\\N{name}";
                carried_ = false;
            } else {
                problem_ = "bad escape \\" + py::utf8(std::u32string(1, c));
            }
        } else if (c == U'0') { // up to three octal digits in all
            uint32_t value = 0;
            for (int i = 0; i < 2 && octal_digit(peek()); ++i) value = value * 8 + (text_[pos_++] - U'0');
            character(value & 0x1FF);
        } else if (ascii_digit(c)) {
            uint32_t number = c - U'0';
            if (ascii_digit(peek())) {
                const char32_t second = text_[pos_++];
                number = number * 10 + (second - U'0');
                // a third character that is an octal digit, after two that are: a character
                if (octal_digit(c) && octal_digit(second) && octal_digit(peek())) {
                    character(((c - U'0') * 64 + (second - U'0') * 8 + (text_[pos_++] - U'0')) & 0x1FF);
                    return;
                }
            }
            group(number, /*checked=*/false);
        } else if (c == U'\\') {
            literal_ += '\\';
        } else {
            literal_ += '\\';
            py::append_utf8(literal_, c);
        }
    }

    std::u32string text_;
    const RegexCode &code_;
    size_t pos_ = 0;
    std::string literal_;
    std::vector<Piece> pieces_;
    std::string problem_;
    bool carried_ = true;
};

} // namespace

Result<PyRegex> PyRegex::compile(std::string_view pattern, RegexDialect dialect) {
    Translator translator(py::code_points(pattern), dialect);
    const std::optional<std::string> translated = translator.run();
    const std::string shown(pattern);
    if (!translated) {
        if (translator.python_refuses_too())
            return fail(Msg::OcrPatternInvalid,
                        "the pattern " + shown + " is not a regular expression: " + translator.why());
        return fail(Msg::OcrPatternNotCarried,
                    "the pattern " + shown + " uses what is not carried over from Python: " + translator.why());
    }
    int error_code = 0;
    PCRE2_SIZE error_at = 0;
    pcre2_code *compiled = pcre2_compile(reinterpret_cast<const unsigned char *>(translated->data()),
                                         translated->size(), PCRE2_UTF, &error_code, &error_at, nullptr);
    if (!compiled)
        return fail(Msg::OcrPatternNotCarried,
                    "the pattern " + shown + " is more than PCRE2 takes: " + pcre2_message(error_code));
    auto code = std::make_shared<RegexCode>();
    code->compiled = compiled;
    code->dialect = dialect;
    code->groups = translator.group_count();
    code->least_width = translator.least_width();
    code->names = translator.names();
    code->pattern = shown;
    code->translated = *translated;
    PyRegex regex;
    regex.code_ = std::move(code);
    return regex;
}

size_t PyRegex::groups() const {
    return code_->groups;
}
const std::string &PyRegex::translated() const {
    return code_->translated;
}

Result<bool> PyRegex::search(std::string_view text) const {
    Run run(*code_, text);
    return run.next(0, 0);
}

Result<std::optional<size_t>> PyRegex::match_end(std::string_view text) const {
    Run run(*code_, text);
    const Result<bool> found = run.next(0, PCRE2_ANCHORED);
    if (!found) return std::unexpected(found.error());
    if (!*found) return std::optional<size_t>();
    return std::optional<size_t>(run.span().end);
}

Result<std::vector<RegexSpan>> PyRegex::find_all(std::string_view text) const {
    Run run(*code_, text);
    std::vector<RegexSpan> spans;
    const Result<size_t> count = run.each([&](const RegexSpan &at) { spans.push_back(at); });
    if (!count) return std::unexpected(count.error());
    return spans;
}

Result<std::string> PyRegex::sub(std::string_view replacement, std::string_view text, size_t *count) const {
    if (count) *count = 0;
    // the regex package gives a text too short to hold a match back before it looks at the replacement
    if (code_->dialect == RegexDialect::Regex && py::code_points(text).size() < code_->least_width)
        return std::string(text);
    Result<std::vector<Piece>> pieces = Template(py::code_points(replacement), *code_).read();
    if (!pieces) return std::unexpected(pieces.error());
    Run run(*code_, text);
    std::string out;
    size_t copied = 0;
    bool no_such_group = false;
    const Result<size_t> replaced = run.each([&](const RegexSpan &at) {
        out.append(text, copied, at.start - copied);
        for (const Piece &piece : *pieces) {
            if (!piece.group)
                out += piece.text;
            else if (*piece.group > code_->groups)
                no_such_group = true;
            else if (run.has(*piece.group))
                out.append(text, run.span(*piece.group).start,
                           run.span(*piece.group).end - run.span(*piece.group).start);
        }
        copied = at.end;
    });
    if (!replaced) return std::unexpected(replaced.error());
    if (no_such_group)
        return fail(Msg::OcrReplacementInvalid,
                    "the replacement " + std::string(replacement) + ": invalid group reference");
    out.append(text, copied, std::string_view::npos);
    if (count) *count = *replaced;
    return out;
}

std::string re_escape(std::string_view text) {
    static const std::string_view special = "()[]{}?*+-|^$\\.&~# \t\n\r\v\f";
    std::string out;
    for (char c : text) {
        if (special.find(c) != std::string_view::npos) out += '\\';
        out += c;
    }
    return out;
}

} // namespace vsg::ocr
