// A JSON text laid out the way Python's json module lays it out with
// indent=2: an item to a line, two spaces deeper, "{}" and "[]" when empty,
// a decimal number as Python writes it (repr). Files the Python app writes
// with json.dump are written through this, so they come out byte for byte.
//
// `ensure_ascii`: Python's default (true there) writes every character
// outside plain ASCII as \uXXXX; json.dump(..., ensure_ascii=False) leaves
// them as they are.

#ifndef VSG_BASE_PYJSON_H
#define VSG_BASE_PYJSON_H

#include <cmath>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/pytext.h"

namespace vsg::py {

class JsonWriter {
  public:
    std::string out;

    explicit JsonWriter(bool ensure_ascii = false) : ensure_ascii_(ensure_ascii) {}

    void null() { out += "null"; }
    void truth(bool b) { out += b ? "true" : "false"; }
    void whole(int64_t n) { out += std::to_string(n); }
    void number(double x) {
        out += std::isnan(x) ? "NaN" : std::isinf(x) ? (x > 0 ? "Infinity" : "-Infinity") : repr_float(x);
    }
    void text(std::string_view s) {
        out += '"';
        if (ensure_ascii_) {
            for (const char32_t c : code_points(s)) escaped(c);
        } else {
            for (const char c : s) {
                if (static_cast<unsigned char>(c) < 0x80)
                    escaped(static_cast<unsigned char>(c));
                else
                    out += c;
            }
        }
        out += '"';
    }

    // { ... } and [ ... ]: an item to a line, two spaces deeper; nothing inside is "{}" or "[]"
    void open(char bracket) {
        out += bracket;
        levels_.push_back(0);
    }
    void close(char bracket) {
        const bool any = levels_.back() > 0;
        levels_.pop_back();
        if (any) {
            out += '\n';
            out.append(2 * levels_.size(), ' ');
        }
        out += bracket;
    }
    void item() {
        out += levels_.back()++ ? ",\n" : "\n";
        out.append(2 * levels_.size(), ' ');
    }
    void key(std::string_view name) {
        item();
        text(name);
        out += ": ";
    }

    // a list of whole numbers, a list of texts, and names with a count each
    void wholes(const std::vector<int64_t> &numbers) {
        open('[');
        for (const int64_t n : numbers) item(), whole(n);
        close(']');
    }
    void texts(const std::vector<std::string> &all) {
        open('[');
        for (const std::string &one : all) item(), text(one);
        close(']');
    }
    void counts(const std::vector<std::pair<std::string, int64_t>> &named) {
        open('{');
        for (const auto &[name, count] : named) key(name), whole(count);
        close('}');
    }

  private:
    // One character inside a text. Plain ASCII as it is but for the quote,
    // the backslash and the control characters; anything else (only reached
    // with ensure_ascii) as \uXXXX, in two halves above U+FFFF.
    void escaped(char32_t c) {
        switch (c) {
        case U'"': out += "\\\""; return;
        case U'\\': out += "\\\\"; return;
        case U'\n': out += "\\n"; return;
        case U'\r': out += "\\r"; return;
        case U'\t': out += "\\t"; return;
        case U'\b': out += "\\b"; return;
        case U'\f': out += "\\f"; return;
        default: break;
        }
        if (c >= 0x20 && c < 0x7F) {
            out += static_cast<char>(c);
        } else if (c < 0x20 || (c == 0x7F && ensure_ascii_) || (c > 0x7F && c < 0x10000)) {
            out += std::format("\\u{:04x}", static_cast<unsigned>(c));
        } else if (c == 0x7F) {
            out += static_cast<char>(c);
        } else {
            const unsigned v = static_cast<unsigned>(c) - 0x10000;
            out += std::format("\\u{:04x}\\u{:04x}", 0xD800 + (v >> 10), 0xDC00 + (v & 0x3FF));
        }
    }

    bool ensure_ascii_;
    std::vector<int> levels_; // how many items each open bracket holds so far
};

} // namespace vsg::py

#endif
