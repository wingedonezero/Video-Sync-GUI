#include "base/encoding.h"

#include <cstddef>

#include "base/pytext.h"
#include "encoding_tables.inc"

namespace vsg::enc {

namespace {

// The bytes still to read, with the standard's "restore": a byte put back is read again next.
class Queue {
  public:
    explicit Queue(std::string_view bytes) : bytes_(bytes) {}
    // The next byte; -1 at the end.
    int next() {
        if (!back_.empty()) {
            const int byte = back_.back();
            back_.pop_back();
            return byte;
        }
        return at_ < bytes_.size() ? static_cast<unsigned char>(bytes_[at_++]) : -1;
    }
    void restore(int byte) {
        if (byte >= 0) back_.push_back(byte);
    }
    // Several, to be read in the order given.
    void restore(int first, int second) {
        restore(second);
        restore(first);
    }
    void restore(int first, int second, int third) {
        restore(third);
        restore(second);
        restore(first);
    }

  private:
    std::string_view bytes_;
    size_t at_ = 0;
    std::vector<int> back_;
};

struct Out {
    Text result;
    void put(char32_t c) { py::append_utf8(result.text, c); }
    void error() {
        put(0xFFFD);
        result.replaced++;
    }
};

bool in(int byte, int low, int high) {
    return byte >= low && byte <= high;
}
bool ascii(int byte) {
    return byte >= 0 && byte <= 0x7F;
}

template <class Table> char32_t cell(const Table &table, size_t size, int64_t pointer) {
    return pointer >= 0 && static_cast<size_t>(pointer) < size ? static_cast<char32_t>(table[pointer]) : 0;
}

void single_byte(Queue &q, Out &out, const uint16_t *table) {
    for (int byte; (byte = q.next()) >= 0;) {
        if (ascii(byte))
            out.put(static_cast<char32_t>(byte));
        else if (const char32_t c = table[byte - 0x80])
            out.put(c);
        else
            out.error();
    }
}

// "index gb18030 ranges code point"
char32_t gb18030_range(int64_t pointer) {
    if ((pointer > 39419 && pointer < 189000) || pointer > 1237575) return 0;
    if (pointer == 7457) return 0xE7C7;
    uint32_t offset = 0, code_point_offset = 0;
    for (const auto &range : kGb18030Ranges) {
        if (range[0] > pointer) break;
        offset = range[0];
        code_point_offset = range[1];
    }
    return code_point_offset + static_cast<uint32_t>(pointer) - offset;
}

// gb18030's decoder, which is GBK's too.
void gb18030(Queue &q, Out &out) {
    int first = 0, second = 0, third = 0;
    while (true) {
        const int byte = q.next();
        if (byte < 0) {
            if (first || second || third) out.error();
            return;
        }
        if (third) {
            if (!in(byte, 0x30, 0x39)) {
                q.restore(second, third, byte);
                first = second = third = 0;
                out.error();
                continue;
            }
            const int64_t pointer =
                (first - 0x81) * (10 * 126 * 10) + (second - 0x30) * (10 * 126) + (third - 0x81) * 10 + byte - 0x30;
            const char32_t c = gb18030_range(pointer);
            first = second = third = 0;
            // (pointer 0 is U+0080, which the range gives; nothing gives U+0000)
            if (c == 0)
                out.error();
            else
                out.put(c);
            continue;
        }
        if (second) {
            if (in(byte, 0x81, 0xFE)) {
                third = byte;
                continue;
            }
            q.restore(second, byte);
            first = second = 0;
            out.error();
            continue;
        }
        if (first) {
            if (in(byte, 0x30, 0x39)) {
                second = byte;
                continue;
            }
            const int lead = first;
            first = 0;
            const int offset = byte < 0x7F ? 0x40 : 0x41;
            char32_t c = 0;
            if (in(byte, 0x40, 0x7E) || in(byte, 0x80, 0xFE))
                c = cell(kGb18030, kGb18030Size, (lead - 0x81) * 190 + (byte - offset));
            if (c) {
                out.put(c);
                continue;
            }
            if (ascii(byte)) q.restore(byte);
            out.error();
            continue;
        }
        if (ascii(byte))
            out.put(static_cast<char32_t>(byte));
        else if (byte == 0x80)
            out.put(0x20AC);
        else if (in(byte, 0x81, 0xFE))
            first = byte;
        else
            out.error();
    }
}

void big5(Queue &q, Out &out) {
    int lead = 0;
    while (true) {
        const int byte = q.next();
        if (byte < 0) {
            if (lead) out.error();
            return;
        }
        if (lead) {
            const int first = lead;
            lead = 0;
            const int offset = byte < 0x7F ? 0x40 : 0x62;
            if (in(byte, 0x40, 0x7E) || in(byte, 0xA1, 0xFE)) {
                const int64_t pointer = (first - 0x81) * 157 + (byte - offset);
                // four pointers stand for a letter with a combining mark: two characters each
                if (pointer == 1133 || pointer == 1135 || pointer == 1164 || pointer == 1166) {
                    out.put(pointer < 1164 ? 0xCA : 0xEA);
                    out.put(pointer == 1133 || pointer == 1164 ? 0x304 : 0x30C);
                    continue;
                }
                if (const char32_t c = cell(kBig5, kBig5Size, pointer)) {
                    out.put(c);
                    continue;
                }
            }
            if (ascii(byte)) q.restore(byte);
            out.error();
            continue;
        }
        if (ascii(byte))
            out.put(static_cast<char32_t>(byte));
        else if (in(byte, 0x81, 0xFE))
            lead = byte;
        else
            out.error();
    }
}

void euc_jp(Queue &q, Out &out) {
    bool jis0212 = false;
    int lead = 0;
    while (true) {
        const int byte = q.next();
        if (byte < 0) {
            if (lead) out.error();
            return;
        }
        if (lead == 0x8E && in(byte, 0xA1, 0xDF)) {
            lead = 0;
            out.put(static_cast<char32_t>(0xFF61 - 0xA1 + byte));
            continue;
        }
        if (lead == 0x8F && in(byte, 0xA1, 0xFE)) {
            jis0212 = true;
            lead = byte;
            continue;
        }
        if (lead) {
            const int first = lead;
            lead = 0;
            char32_t c = 0;
            if (in(first, 0xA1, 0xFE) && in(byte, 0xA1, 0xFE)) {
                const int64_t pointer = (first - 0xA1) * 94 + byte - 0xA1;
                c = jis0212 ? cell(kJis0212, kJis0212Size, pointer) : cell(kJis0208, kJis0208Size, pointer);
            }
            jis0212 = false;
            if (c) {
                out.put(c);
                continue;
            }
            if (ascii(byte)) q.restore(byte);
            out.error();
            continue;
        }
        if (ascii(byte))
            out.put(static_cast<char32_t>(byte));
        else if (byte == 0x8E || byte == 0x8F || in(byte, 0xA1, 0xFE))
            lead = byte;
        else
            out.error();
    }
}

void shift_jis(Queue &q, Out &out) {
    int lead = 0;
    while (true) {
        const int byte = q.next();
        if (byte < 0) {
            if (lead) out.error();
            return;
        }
        if (lead) {
            const int first = lead;
            lead = 0;
            const int offset = byte < 0x7F ? 0x40 : 0x41, lead_offset = first < 0xA0 ? 0x81 : 0xC1;
            if (in(byte, 0x40, 0x7E) || in(byte, 0x80, 0xFC)) {
                const int64_t pointer = (first - lead_offset) * 188 + byte - offset;
                // the user-defined rows are the private use area
                if (pointer >= 8836 && pointer <= 10715) {
                    out.put(static_cast<char32_t>(0xE000 - 8836 + pointer));
                    continue;
                }
                if (const char32_t c = cell(kJis0208, kJis0208Size, pointer)) {
                    out.put(c);
                    continue;
                }
            }
            if (ascii(byte)) q.restore(byte);
            out.error();
            continue;
        }
        if (ascii(byte) || byte == 0x80)
            out.put(static_cast<char32_t>(byte));
        else if (in(byte, 0xA1, 0xDF))
            out.put(static_cast<char32_t>(0xFF61 - 0xA1 + byte));
        else if (in(byte, 0x81, 0x9F) || in(byte, 0xE0, 0xFC))
            lead = byte;
        else
            out.error();
    }
}

void euc_kr(Queue &q, Out &out) {
    int lead = 0;
    while (true) {
        const int byte = q.next();
        if (byte < 0) {
            if (lead) out.error();
            return;
        }
        if (lead) {
            const int first = lead;
            lead = 0;
            char32_t c = 0;
            if (in(byte, 0x41, 0xFE)) c = cell(kEucKr, kEucKrSize, (first - 0x81) * 190 + (byte - 0x41));
            if (c) {
                out.put(c);
                continue;
            }
            if (ascii(byte)) q.restore(byte);
            out.error();
            continue;
        }
        if (ascii(byte))
            out.put(static_cast<char32_t>(byte));
        else if (in(byte, 0x81, 0xFE))
            lead = byte;
        else
            out.error();
    }
}

void iso_2022_jp(Queue &q, Out &out) {
    enum class State { Ascii, Roman, Katakana, LeadByte, TrailByte, EscapeStart, Escape };
    State state = State::Ascii, output_state = State::Ascii;
    int lead = 0;
    bool output = false;
    while (true) {
        const int byte = q.next();
        switch (state) {
        case State::Ascii:
        case State::Roman:
        case State::Katakana:
        case State::LeadByte:
            if (byte == 0x1B) {
                state = State::EscapeStart;
                break;
            }
            if (byte < 0) return;
            output = false;
            if (state == State::Katakana) {
                if (in(byte, 0x21, 0x5F))
                    out.put(static_cast<char32_t>(0xFF61 - 0x21 + byte));
                else
                    out.error();
            } else if (state == State::LeadByte) {
                if (in(byte, 0x21, 0x7E)) {
                    lead = byte;
                    state = State::TrailByte;
                } else {
                    out.error();
                }
            } else if (!ascii(byte) || byte == 0x0E || byte == 0x0F) {
                out.error();
            } else if (state == State::Roman && byte == 0x5C) {
                out.put(0xA5);
            } else if (state == State::Roman && byte == 0x7E) {
                out.put(0x203E);
            } else {
                out.put(static_cast<char32_t>(byte));
            }
            break;
        case State::TrailByte:
            if (byte == 0x1B) {
                state = State::EscapeStart;
                out.error();
            } else if (in(byte, 0x21, 0x7E)) {
                state = State::LeadByte;
                if (const char32_t c = cell(kJis0208, kJis0208Size, (lead - 0x21) * 94 + byte - 0x21))
                    out.put(c);
                else
                    out.error();
            } else {
                // (the end of the text here is an error too, and then the end)
                state = State::LeadByte;
                out.error();
                if (byte < 0) return;
            }
            break;
        case State::EscapeStart:
            if (byte == 0x24 || byte == 0x28) {
                lead = byte;
                state = State::Escape;
                break;
            }
            q.restore(byte);
            output = false;
            state = output_state;
            out.error();
            break;
        case State::Escape: {
            const int first = lead;
            lead = 0;
            std::optional<State> next;
            if (first == 0x28 && byte == 0x42) next = State::Ascii;
            if (first == 0x28 && byte == 0x4A) next = State::Roman;
            if (first == 0x28 && byte == 0x49) next = State::Katakana;
            if (first == 0x24 && (byte == 0x40 || byte == 0x42)) next = State::LeadByte;
            if (next) {
                state = output_state = *next;
                // two escapes with nothing between them: the second is an error
                const bool was = output;
                output = true;
                if (was) out.error();
                break;
            }
            q.restore(first, byte);
            output = false;
            state = output_state;
            out.error();
            break;
        }
        }
    }
}

void utf16(Queue &q, Out &out, bool big_endian) {
    int lead_byte = -1;
    char32_t lead_surrogate = 0;
    while (true) {
        const int byte = q.next();
        if (byte < 0) {
            if (lead_byte >= 0 || lead_surrogate) out.error();
            return;
        }
        if (lead_byte < 0) {
            lead_byte = byte;
            continue;
        }
        const char32_t unit = static_cast<char32_t>(big_endian ? (lead_byte << 8) + byte : (byte << 8) + lead_byte);
        const int first = lead_byte;
        lead_byte = -1;
        if (lead_surrogate) {
            const char32_t high = lead_surrogate;
            lead_surrogate = 0;
            if (unit >= 0xDC00 && unit <= 0xDFFF) {
                out.put(0x10000 + ((high - 0xD800) << 10) + (unit - 0xDC00));
                continue;
            }
            q.restore(first, byte);
            out.error();
            continue;
        }
        if (unit >= 0xD800 && unit <= 0xDBFF)
            lead_surrogate = unit;
        else if (unit >= 0xDC00 && unit <= 0xDFFF)
            out.error();
        else
            out.put(unit);
    }
}

std::string lower(std::string_view text) {
    std::string out(text);
    for (char &c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return out;
}

} // namespace

std::string_view name_for_label(std::string_view label) {
    // the standard's own whitespace: tab, line feed, form feed, carriage return, space
    const auto blank = [](char c) { return c == '\t' || c == '\n' || c == '\f' || c == '\r' || c == ' '; };
    while (!label.empty() && blank(label.front())) label.remove_prefix(1);
    while (!label.empty() && blank(label.back())) label.remove_suffix(1);
    const std::string wanted = lower(label);
    for (const Label &known : kLabels)
        if (wanted == known.label) return known.name;
    return {};
}

std::vector<std::string_view> names() {
    std::vector<std::string_view> all;
    for (const Label &known : kLabels)
        if (all.empty() || all.back() != known.name) all.emplace_back(known.name);
    return all;
}

std::optional<Text> decode(std::string_view bytes, std::string_view name) {
    Queue q(bytes);
    Out out;
    if (name == "UTF-8") {
        // (ill-formed sequences replaced the way the standard and Python both do it)
        out.result.text = py::decode_utf8_replace(bytes);
        if (out.result.text != bytes) {
            const std::u32string before = py::code_points(out.result.text);
            // every U+FFFD that was not in the bytes already is a replacement
            int64_t marks = 0, own = 0;
            for (char32_t c : before) marks += c == 0xFFFD;
            for (size_t i = 0; i + 2 < bytes.size(); i++) own += bytes.substr(i, 3) == "\xEF\xBF\xBD";
            out.result.replaced = marks - own;
        }
        return out.result;
    }
    if (name == "UTF-16LE" || name == "UTF-16BE") {
        utf16(q, out, name == "UTF-16BE");
    } else if (name == "GBK" || name == "gb18030") {
        gb18030(q, out);
    } else if (name == "Big5") {
        big5(q, out);
    } else if (name == "EUC-JP") {
        euc_jp(q, out);
    } else if (name == "ISO-2022-JP") {
        iso_2022_jp(q, out);
    } else if (name == "Shift_JIS") {
        shift_jis(q, out);
    } else if (name == "EUC-KR") {
        euc_kr(q, out);
    } else {
        const SingleByte *found = nullptr;
        for (const SingleByte &encoding : kSingleByte)
            if (name == encoding.name) found = &encoding;
        if (!found) return std::nullopt;
        single_byte(q, out, found->table);
    }
    return out.result;
}

Text decode_utf32(std::string_view bytes, bool big_endian) {
    Out out;
    size_t i = 0;
    for (; i + 4 <= bytes.size(); i += 4) {
        const auto b = [&](size_t k) { return static_cast<uint32_t>(static_cast<unsigned char>(bytes[i + k])); };
        const uint32_t c = big_endian ? (b(0) << 24) | (b(1) << 16) | (b(2) << 8) | b(3)
                                      : (b(3) << 24) | (b(2) << 16) | (b(1) << 8) | b(0);
        if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
            out.error();
        else
            out.put(c);
    }
    if (i < bytes.size()) out.error(); // a last character cut short
    return out.result;
}

} // namespace vsg::enc
