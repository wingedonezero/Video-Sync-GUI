#include "subtitles/font_file.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <set>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

#include "base/encoding.h"
#include "base/file_map.h"
#include "base/pytext.h"

namespace vsg::subtitles {

namespace {

using Bytes = std::span<const uint8_t>;

// Big-endian numbers out of a block of bytes. A read outside the block gives
// 0 and marks the reading as failed; the mark stays, and whoever is reading
// looks at it before trusting what was read.
struct Block {
    Bytes data;
    bool *ok;

    size_t size() const { return data.size(); }
    uint8_t u8(size_t at) const {
        if (at >= data.size()) return *ok = false, uint8_t{0};
        return data[at];
    }
    uint16_t u16(size_t at) const {
        if (at + 2 > data.size()) return *ok = false, uint16_t{0};
        return static_cast<uint16_t>(data[at] << 8 | data[at + 1]);
    }
    int16_t i16(size_t at) const { return static_cast<int16_t>(u16(at)); }
    uint32_t u32(size_t at) const {
        if (at + 4 > data.size()) return *ok = false, uint32_t{0};
        return static_cast<uint32_t>(data[at]) << 24 | static_cast<uint32_t>(data[at + 1]) << 16 |
               static_cast<uint32_t>(data[at + 2]) << 8 | data[at + 3];
    }
    // The bytes from `from`, `count` of them or as many as there are.
    Bytes slice(size_t from, size_t count = static_cast<size_t>(-1)) const {
        if (from >= data.size()) return {};
        return data.subspan(from, std::min(count, data.size() - from));
    }
};

// One font of a file: where each of its tables lies.
struct Font {
    Bytes file;
    std::map<std::string, std::pair<uint32_t, uint32_t>> tables; // tag -> offset, length

    bool has(const std::string &tag) const { return tables.contains(tag); }
    // The table's bytes. Fails the reading when the font has no such table or the file ends inside it.
    Block table(const std::string &tag, bool *ok) const {
        const auto found = tables.find(tag);
        if (found == tables.end() || static_cast<uint64_t>(found->second.first) + found->second.second > file.size())
            return *ok = false, Block{{}, ok};
        return {file.subspan(found->second.first, found->second.second), ok};
    }
};

// The table directory at a place of the file: 12 bytes (the kind of font,
// how many tables) and 16 for each table.
std::optional<Font> directory(Bytes file, uint64_t offset) {
    bool ok = true;
    if (offset + 12 > file.size()) return std::nullopt;
    const Block head{file.subspan(static_cast<size_t>(offset)), &ok};
    const uint32_t kind = head.u32(0);
    if (kind != 0x00010000 && kind != 0x4F54544F /* OTTO */ && kind != 0x74727565 /* true */) return std::nullopt;
    Font font{file, {}};
    const size_t count = head.u16(4);
    for (size_t i = 0; i < count; i++) {
        const size_t at = 12 + 16 * i;
        const Bytes tag = head.slice(at, 4);
        const uint32_t table_offset = head.u32(at + 8), length = head.u32(at + 12);
        if (!ok) return std::nullopt;
        font.tables[std::string(tag.begin(), tag.end())] = {table_offset, length};
    }
    return font;
}

// A collection's header: where each of its fonts' directories is.
std::optional<std::vector<uint32_t>> collection_offsets(Bytes file) {
    bool ok = true;
    const Block head{file, &ok};
    if (file.size() < 12 || head.u32(0) != 0x74746366 /* ttcf */) return std::nullopt;
    const uint32_t version = head.u32(4), count = head.u32(8);
    if ((version != 0x00010000 && version != 0x00020000) || static_cast<uint64_t>(count) * 4 > file.size() - 12)
        return std::nullopt;
    std::vector<uint32_t> offsets;
    for (uint32_t i = 0; i < count; i++) offsets.push_back(head.u32(12 + 4 * static_cast<size_t>(i)));
    return offsets;
}

bool is_collection(Bytes file) {
    return file.size() >= 4 && file[0] == 't' && file[1] == 't' && file[2] == 'c' && file[3] == 'f';
}

// TTFont(path, fontNumber=n): a single font, or font n of a collection.
// With n below 0 a collection is refused, as fontTools refuses one it is not
// told which font of to take.
std::optional<Font> open_font(Bytes file, int64_t number) {
    if (!is_collection(file)) return directory(file, 0);
    const auto offsets = collection_offsets(file);
    if (!offsets || number < 0 || static_cast<uint64_t>(number) >= offsets->size()) return std::nullopt;
    return directory(file, (*offsets)[static_cast<size_t>(number)]);
}

// TTCollection(path).fonts[0]: every font's directory must read, the first is taken.
std::optional<Font> open_collection(Bytes file) {
    const auto offsets = collection_offsets(file);
    if (!offsets) return std::nullopt;
    std::optional<Font> first;
    for (size_t i = 0; i < offsets->size(); i++) {
        std::optional<Font> font = directory(file, (*offsets)[i]);
        if (!font) return std::nullopt;
        if (i == 0) first = std::move(font);
    }
    return first;
}

// ---- "cmap": which glyph a character is ----

using Mapping = std::vector<std::pair<uint32_t, uint64_t>>; // character, glyph number, in the table's order

constexpr size_t kMostCharacters = 4'000'000; // no font maps more; a table that claims to is broken

std::optional<Mapping> map_format_0(const Block &sub) {
    if (sub.size() != 262) return std::nullopt;
    Mapping out;
    for (uint32_t code = 0; code < 256; code++) out.emplace_back(code, sub.u8(6 + code));
    return out;
}

// Format 4: the 16-bit characters in runs; a run's glyphs are either the
// characters plus a number, or looked up in a list at the table's end.
std::optional<Mapping> map_format_4(const Block &sub) {
    if (sub.size() < 14 || (sub.size() - 14) % 2 != 0) return std::nullopt;
    const size_t runs = sub.u16(6) / 2;
    const size_t words = (sub.size() - 14) / 2;
    const auto word = [&](size_t i) { return sub.u16(14 + 2 * i); };
    // the lists, one after the other: ends, a spare word, starts, deltas, range offsets, glyph list
    // (each takes what is there, as a slice of a list does)
    const size_t starts_from = std::min(runs + 1, words), starts = std::min(runs, words - starts_from);
    const size_t deltas_from = starts_from + starts, deltas = std::min(runs, words - deltas_from);
    const size_t offsets_from = deltas_from + deltas, offsets = std::min(runs, words - offsets_from);
    const size_t glyphs_from = offsets_from + offsets;
    const auto glyph_count = static_cast<int64_t>(words - glyphs_from);
    Mapping out;
    for (size_t i = 0; i + 1 < starts; i++) { // the last run only ends the list
        if (i >= deltas || i >= offsets) return std::nullopt;
        const uint32_t start = word(starts_from + i), end = word(i);
        const uint32_t delta = word(deltas_from + i), range_offset = word(offsets_from + i);
        const int64_t partial =
            static_cast<int64_t>(range_offset / 2) - start + static_cast<int64_t>(i) - static_cast<int64_t>(offsets);
        for (uint32_t code = start; code <= end; code++) {
            if (range_offset == 0) {
                out.emplace_back(code, (code + delta) & 0xFFFF);
                continue;
            }
            int64_t index = static_cast<int64_t>(code) + partial;
            if (index >= glyph_count) return std::nullopt;
            if (index < 0) index += glyph_count; // (a Python list counts a negative place from its end)
            if (index < 0) return std::nullopt;
            const uint32_t listed = word(glyphs_from + static_cast<size_t>(index));
            out.emplace_back(code, listed ? (listed + delta) & 0xFFFF : 0);
        }
    }
    return out;
}

std::optional<Mapping> map_format_6(const Block &sub) {
    if (sub.size() < 10) return std::nullopt;
    const uint32_t first = sub.u16(6);
    const Bytes glyphs = sub.slice(10, 2 * static_cast<size_t>(sub.u16(8)));
    if (glyphs.size() % 2 != 0) return std::nullopt;
    Mapping out;
    for (size_t i = 0; i < glyphs.size() / 2; i++)
        out.emplace_back(first + static_cast<uint32_t>(i), sub.u16(10 + 2 * i));
    return out;
}

// Formats 12 and 13: groups of characters; in 12 a group's glyphs count up, in 13 they are all one.
std::optional<Mapping> map_format_12_13(const Block &sub, bool counting) {
    const size_t groups = sub.u32(12);
    Mapping out;
    for (size_t g = 0; g < groups; g++) {
        const uint64_t start = sub.u32(16 + 12 * g), end = sub.u32(20 + 12 * g), glyph = sub.u32(24 + 12 * g);
        if (end < start) continue;
        if (out.size() + (end - start + 1) > kMostCharacters) return std::nullopt;
        for (uint64_t code = start; code <= end; code++)
            out.emplace_back(static_cast<uint32_t>(code), counting ? glyph + (code - start) : glyph);
    }
    return out;
}

// The character map fontTools calls the best one (its getBestCmap), as
// characters with glyph numbers. Nothing when the table is damaged or holds
// no map for Unicode.
std::optional<Mapping> best_map(const Font &font) {
    bool ok = true;
    const Block cmap = font.table("cmap", &ok);
    if (!ok || cmap.size() < 4) return std::nullopt;
    struct Sub {
        uint16_t platform, encoding, format;
        Bytes data;
    };
    std::vector<Sub> subs;
    const size_t count = cmap.u16(2);
    for (size_t i = 0; i < count; i++) {
        const size_t record = 4 + 8 * i;
        const uint16_t platform = cmap.u16(record), encoding = cmap.u16(record + 2);
        const auto offset = static_cast<int32_t>(cmap.u32(record + 4));
        if (!ok || offset < 0) return std::nullopt;
        const auto at = static_cast<size_t>(offset);
        const uint16_t format = cmap.u16(at);
        uint64_t length = cmap.u16(at + 2);
        if (format == 8 || format == 10 || format == 12 || format == 13)
            length = cmap.u32(at + 4);
        else if (format == 14)
            length = cmap.u32(at + 2);
        if (!ok) return std::nullopt;
        if (length == 0) continue; // fontTools passes such a subtable over
        const Bytes data = cmap.slice(at, static_cast<size_t>(std::min<uint64_t>(length, cmap.size())));
        // every subtable's header is checked as the table is read, whichever one is used in the end
        const Block sub{data, &ok};
        if (format == 0 || format == 2 || format == 4 || format == 6) {
            if (data.size() < 6 || data.size() != sub.u16(2)) return std::nullopt;
        } else if (format == 12 || format == 13) {
            if (data.size() < 16 || data.size() != sub.u32(4) ||
                data.size() != 16 + static_cast<uint64_t>(sub.u32(12)) * 12)
                return std::nullopt;
        } else if (format == 14) {
            if (data.size() < 10) return std::nullopt;
        }
        subs.push_back({platform, encoding, format, data});
    }
    // Windows full Unicode first, then the Unicode platform's, then the 16-bit ones
    static constexpr std::pair<uint16_t, uint16_t> preferences[] = {{3, 10}, {0, 6}, {0, 4}, {3, 1},
                                                                    {0, 3},  {0, 2}, {0, 1}, {0, 0}};
    for (const auto &[platform, encoding] : preferences)
        for (const Sub &chosen : subs) {
            if (chosen.platform != platform || chosen.encoding != encoding) continue;
            const Block sub{chosen.data, &ok};
            std::optional<Mapping> mapping;
            switch (chosen.format) {
            case 0: mapping = map_format_0(sub); break;
            case 4: mapping = map_format_4(sub); break;
            case 6: mapping = map_format_6(sub); break;
            case 12: mapping = map_format_12_13(sub, true); break;
            case 13: mapping = map_format_12_13(sub, false); break;
            default: break; // formats 2 and 14 are not read here; any other fontTools cannot read either
            }
            return ok ? mapping : std::nullopt;
        }
    return std::nullopt;
}

// ---- the font's height as libass takes it ----

std::optional<int64_t> height_units(const Font &font) {
    bool ok = true;
    if (font.has("OS/2")) {
        const Block os2 = font.table("OS/2", &ok);
        const uint16_t version = os2.u16(0);
        // the table grew with its versions; one shorter than its version says cannot be read
        const size_t more = version == 0   ? 0
                            : version == 1 ? 8
                            : version <= 4 ? 18
                            : version == 5 ? 22
                                           : static_cast<size_t>(-1);
        if (!ok || more == static_cast<size_t>(-1) || os2.size() < 78 + more) return std::nullopt;
        // (read as signed, as libass reads them: some fonts store a negative descent)
        const int64_t ascent = os2.i16(74), descent = os2.i16(76);
        if (ascent + descent != 0) return ascent + descent;
    }
    const Block hhea = font.table("hhea", &ok);
    if (!ok || hhea.size() != 36) return std::nullopt;
    return static_cast<int64_t>(hhea.i16(4)) - hhea.i16(6);
}

// fontTools names every glyph before it gives any widths, from the "CFF "
// table of a font with PostScript outlines and else from "post"; a font
// whose glyph names it cannot read gives no widths. The names themselves
// are not needed here, only whether they can be read. (What lies inside a
// "CFF " table is not looked at: only that the file holds all of it.)
bool glyph_names_read(const Font &font, int64_t glyphs) {
    bool ok = true;
    if (font.has("CFF ")) {
        font.table("CFF ", &ok);
        return ok;
    }
    if (!font.has("post")) return true; // the names are then made from the character map
    const Block post = font.table("post", &ok);
    if (!ok || post.size() < 32) return false;
    switch (post.u32(0)) {
    case 0x00010000: // the standard 258 names
    case 0x00030000: // no names
        return true;
    case 0x00020000: { // a name number for every glyph, then the names
        if (post.size() < 34) return false;
        const int64_t named = std::min<int64_t>(post.u16(32), glyphs);
        return named >= 1 && static_cast<int64_t>(post.size()) >= 34 + 2 * named;
    }
    case 0x00040000: // a character code for every glyph
        return (post.size() - 32) % 2 == 0;
    default: return false;
    }
}

std::optional<FontWidths> widths_of(const Font &font) {
    bool ok = true;
    const Block maxp = font.table("maxp", &ok);
    const uint32_t maxp_version = maxp.u32(0);
    const int64_t glyphs = maxp.u16(4);
    if (!ok || maxp.size() != (maxp_version == 0x00005000 ? 6U : 32U)) return std::nullopt;

    // the first `metrics` glyphs have a width of their own, the rest share the last one's
    int64_t metrics = glyphs;
    if (font.has("hhea")) {
        const Block hhea = font.table("hhea", &ok);
        if (!ok || hhea.size() != 36) return std::nullopt;
        metrics = std::min<int64_t>(hhea.u16(34), glyphs);
    }
    const Block hmtx = font.table("hmtx", &ok);
    if (!ok || metrics == 0 || static_cast<int64_t>(hmtx.size()) < 4 * metrics + 2 * (glyphs - metrics))
        return std::nullopt;
    if (!glyph_names_read(font, glyphs)) return std::nullopt;

    const std::optional<Mapping> mapping = best_map(font);
    if (!mapping) return std::nullopt;
    // a later entry for a character replaces an earlier one; glyph 0 is "no glyph" and sets nothing
    std::map<char32_t, uint64_t> glyph_of;
    for (const auto &[code, glyph] : *mapping)
        if (glyph != 0) glyph_of[code] = glyph;

    FontWidths out;
    for (const auto &[code, glyph] : glyph_of)
        if (glyph < static_cast<uint64_t>(glyphs))
            out.advances[code] =
                hmtx.u16(4 * static_cast<size_t>(std::min<int64_t>(static_cast<int64_t>(glyph), metrics - 1)));
    const std::optional<int64_t> height = height_units(font);
    if (!ok || !height || *height <= 0) return std::nullopt;
    out.height_units = *height;
    return out;
}

// ---- "name": what the font is called ----

bool plain(uint32_t c) {
    return (c >= 0x20 && c <= 0x7E) || c == 0x09 || c == 0x0A || c == 0x0D;
}

// Strict UTF-16, big end first: no half of a surrogate pair on its own.
std::optional<std::u32string> utf16_be(Bytes bytes) {
    if (bytes.size() % 2 != 0) return std::nullopt;
    std::u32string out;
    for (size_t i = 0; i < bytes.size(); i += 2) {
        const uint32_t unit = static_cast<uint32_t>(bytes[i]) << 8 | bytes[i + 1];
        if (unit >= 0xD800 && unit <= 0xDBFF) {
            if (i + 4 > bytes.size()) return std::nullopt;
            const uint32_t low = static_cast<uint32_t>(bytes[i + 2]) << 8 | bytes[i + 3];
            if (low < 0xDC00 || low > 0xDFFF) return std::nullopt;
            out += static_cast<char32_t>(0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00));
            i += 2;
        } else if (unit >= 0xDC00 && unit <= 0xDFFF) {
            return std::nullopt;
        } else {
            out += static_cast<char32_t>(unit);
        }
    }
    return out;
}

enum class NameEncoding { Utf16, MacRoman, Ascii, Latin1, NotRead };

// fontTools' table of what a name record's bytes are in, by platform,
// encoding and (for the Mac) language; "ascii" for anything it does not list.
NameEncoding name_encoding(uint16_t platform, uint16_t encoding, uint16_t language) {
    switch (platform) {
    case 0: return encoding <= 6 ? NameEncoding::Utf16 : NameEncoding::Ascii;
    case 1:
        if (encoding == 0) {
            // Icelandic, Turkish, Croatian, Romanian and the Central European languages have Mac tables of their own
            static constexpr uint16_t other[] = {15, 17, 18, 24, 25, 26, 27, 28, 36, 37, 38, 39, 40};
            return std::find(std::begin(other), std::end(other), language) != std::end(other) ? NameEncoding::NotRead
                                                                                              : NameEncoding::MacRoman;
        }
        // Japanese, Chinese, Korean, Greek, Cyrillic and three more tables of their own
        for (const int listed : {1, 2, 3, 6, 7, 25, 29, 35, 37})
            if (encoding == listed) return NameEncoding::NotRead;
        return NameEncoding::Ascii;
    case 2: return encoding == 1 ? NameEncoding::Utf16 : encoding == 2 ? NameEncoding::Latin1 : NameEncoding::Ascii;
    case 3:
        if (encoding == 0 || encoding == 1 || encoding == 10) return NameEncoding::Utf16;
        return encoding >= 2 && encoding <= 6 ? NameEncoding::NotRead : NameEncoding::Ascii;
    default: return NameEncoding::Ascii;
    }
}

// NameRecord.toUnicode(): a name record's bytes as text, with fontTools'
// repairs for names that were stored wrongly. Nothing when the bytes are no
// text in the record's encoding (the scanner then passes the record over).
std::optional<std::string> name_text(uint16_t platform, uint16_t encoding, uint16_t language, Bytes bytes) {
    const NameEncoding kind = name_encoding(platform, encoding, language);
    std::vector<uint8_t> repaired;
    if (kind == NameEncoding::Utf16 && bytes.size() % 2 == 1) {
        // UTF-16 of an odd length, three kinds seen in real fonts: a stray
        // zero at the end; the leading zero missing; one zero, then plain bytes.
        const auto all = [&](auto &&fits) {
            for (size_t i = 0; i < bytes.size(); i++)
                if (!fits(i, bytes[i])) return false;
            return true;
        };
        if (bytes.back() == 0) {
            repaired.assign(bytes.begin(), bytes.end() - 1);
        } else if (all([](size_t i, uint8_t b) { return i % 2 ? b == 0 : plain(b); })) {
            repaired.push_back(0);
            repaired.insert(repaired.end(), bytes.begin(), bytes.end());
        } else if (bytes[0] == 0 && all([](size_t i, uint8_t b) { return i == 0 || plain(b); })) {
            for (size_t i = 1; i < bytes.size(); i++) repaired.push_back(0), repaired.push_back(bytes[i]);
        } else {
            return std::nullopt;
        }
        bytes = repaired;
    }
    std::u32string text;
    switch (kind) {
    case NameEncoding::Utf16: {
        const auto decoded = utf16_be(bytes);
        if (!decoded) return std::nullopt;
        text = *decoded;
        break;
    }
    case NameEncoding::MacRoman: {
        const auto decoded =
            enc::decode(std::string_view(reinterpret_cast<const char *>(bytes.data()), bytes.size()), "macintosh");
        if (!decoded) return std::nullopt;
        text = py::code_points(decoded->text);
        break;
    }
    case NameEncoding::Ascii:
    case NameEncoding::Latin1:
        for (const uint8_t b : bytes) {
            if (kind == NameEncoding::Ascii && b >= 0x80) return std::nullopt;
            text += static_cast<char32_t>(b);
        }
        break;
    case NameEncoding::NotRead: return std::nullopt;
    }
    // text that still looks like UTF-16 (a zero before every plain character) was encoded twice
    bool doubled = true;
    for (size_t i = 0; i < text.size() && doubled; i++) doubled = i % 2 == 0 ? text[i] == 0 : plain(text[i]);
    if (doubled) {
        std::u32string narrowed;
        for (size_t i = 1; i < text.size(); i += 2) narrowed += text[i];
        text = narrowed;
    }
    return py::utf8(text);
}

// The names of an opened font; nothing when its name table cannot be read.
std::optional<FontNames> names_of(const Font &font) {
    FontNames names;
    if (!font.has("name")) return names;
    bool ok = true;
    const Block table = font.table("name", &ok);
    if (!ok || table.size() < 6) return std::nullopt;
    const size_t count = table.u16(2);
    const Block strings{table.slice(table.u16(4)), &ok};
    for (size_t i = 0; i < count; i++) {
        const size_t record = 6 + 12 * i;
        if (record + 12 > table.size()) break; // the records run out
        const uint16_t platform = table.u16(record), encoding = table.u16(record + 2), language = table.u16(record + 4),
                       id = table.u16(record + 6);
        const size_t length = table.u16(record + 8), offset = table.u16(record + 10);
        if (offset + length > strings.size()) continue; // points outside the table
        std::string *into = id == 1   ? &names.family_name
                            : id == 2 ? &names.subfamily
                            : id == 4 ? &names.full_name
                            : id == 6 ? &names.postscript_name
                                      : nullptr;
        // the first record of each kind that reads as text and is not empty
        const std::optional<std::string> text = name_text(platform, encoding, language, strings.slice(offset, length));
        if (text && into && into->empty()) *into = *text;
    }
    return names;
}

// A name of the font for the library: the Windows record in US English,
// then the Mac record in English, then the first that reads.
std::string english_name(const Font &font, uint16_t wanted) {
    if (!font.has("name")) return {};
    bool ok = true;
    const Block table = font.table("name", &ok);
    if (!ok || table.size() < 6) return {};
    const size_t count = table.u16(2);
    const Block strings{table.slice(table.u16(4)), &ok};
    std::string best;
    int best_rank = 3;
    for (size_t i = 0; i < count; i++) {
        const size_t record = 6 + 12 * i;
        if (record + 12 > table.size()) break;
        const uint16_t platform = table.u16(record), encoding = table.u16(record + 2), language = table.u16(record + 4),
                       id = table.u16(record + 6);
        const size_t length = table.u16(record + 8), offset = table.u16(record + 10);
        if (id != wanted || offset + length > strings.size()) continue;
        const int rank = platform == 3 && language == 0x409 ? 0 : platform == 1 && language == 0 ? 1 : 2;
        if (rank >= best_rank) continue;
        const std::optional<std::string> text = name_text(platform, encoding, language, strings.slice(offset, length));
        if (!text || py::strip(*text).empty()) continue;
        best = py::strip(*text), best_rank = rank;
    }
    return best;
}

// Seconds since the start of 1904 as a day, "2020-10-18"; empty outside 1985 to 2099.
std::string font_date(int64_t seconds) {
    constexpr int64_t kDay = 86400, k1904To1970 = 24107; // days
    if (seconds < 0) return {};
    const std::chrono::sys_days day{std::chrono::days(seconds / kDay - k1904To1970)};
    const std::chrono::year_month_day date{day};
    const int year = static_cast<int>(date.year());
    if (year < 1985 || year > 2099) return {};
    return std::format("{:04}-{:02}-{:02}", year, static_cast<unsigned>(date.month()),
                       static_cast<unsigned>(date.day()));
}

} // namespace

std::string font_version(const std::string &version_text) {
    const std::string lower = py::lower_ascii(version_text);
    size_t at = 0;
    if (const size_t word = lower.find("version"); word != std::string::npos) {
        at = word + 7;
        while (at < lower.size() && lower[at] == ' ') at++;
    }
    std::string version;
    bool dot_open = false; // a dot is taken only with a digit after it
    for (; at < lower.size(); at++) {
        const char c = lower[at];
        if (c >= '0' && c <= '9') {
            if (dot_open) version += '.';
            dot_open = false;
            version += c;
        } else if (c == '.' && !version.empty() && !dot_open) {
            dot_open = true;
        } else {
            break;
        }
    }
    return version;
}

FontDetails read_font_details(const std::string &path) {
    FontDetails details;
    const Result<MappedFile> file = MappedFile::open(path);
    if (!file) return details;
    const std::optional<Font> font = open_font(file->bytes(), 0);
    if (!font) return details;
    details.family = english_name(*font, 1);
    details.subfamily = english_name(*font, 2);
    details.typographic_family = english_name(*font, 16);
    details.typographic_subfamily = english_name(*font, 17);
    details.postscript_name = english_name(*font, 6);
    details.version_text = english_name(*font, 5);
    bool ok = true;
    if (font->has("head")) {
        const Block head = font->table("head", &ok);
        const int64_t modified = static_cast<int64_t>(static_cast<uint64_t>(head.u32(28)) << 32 | head.u32(32));
        if (ok) details.date = font_date(modified);
    }
    ok = true;
    if (font->has("maxp")) {
        const Block maxp = font->table("maxp", &ok);
        const uint16_t glyphs = maxp.u16(4);
        if (ok) details.glyphs = glyphs;
    }
    details.is_valid = !details.family.empty();
    return details;
}

std::optional<FontWidths> read_font_widths(const std::string &path) {
    const Result<MappedFile> file = MappedFile::open(path);
    if (!file) return std::nullopt;
    // by the file's name, as the Python app decides: a collection is opened as one only when it is named .ttc
    const std::string name = py::path_name(path);
    const bool named_collection = py::lower_ascii(name.substr(py::path_stem(path).size())) == ".ttc";
    const std::optional<Font> font = named_collection ? open_collection(file->bytes()) : open_font(file->bytes(), -1);
    return font ? widths_of(*font) : std::nullopt;
}

FontNames read_font_names(const std::string &path) {
    std::optional<FontNames> names;
    if (const Result<MappedFile> file = MappedFile::open(path))
        if (const std::optional<Font> font = open_font(file->bytes(), 0)) names = names_of(*font);
    const std::string stem = py::path_stem(path);
    if (!names) {
        FontNames unread;
        unread.family_name = stem;
        unread.full_name = stem;
        return unread;
    }
    if (names->family_name.empty()) names->family_name = stem;
    if (names->full_name.empty()) names->full_name = names->family_name;
    names->is_valid = true;
    return *names;
}

std::vector<FontFile> scan_fonts(const std::string &folder, bool include_subfolders) {
    namespace fs = std::filesystem;
    std::vector<std::string> found;
    std::error_code error;
    const auto take = [&](const fs::directory_entry &entry) {
        std::error_code failed;
        if (!entry.is_regular_file(failed) || failed) return;
        const std::string ending = py::lower_ascii(entry.path().extension().string());
        if (ending == ".ttf" || ending == ".otf" || ending == ".ttc" || ending == ".woff" || ending == ".woff2")
            found.push_back(entry.path().string());
    };
    if (include_subfolders) {
        for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, error), end;
             !error && it != end; it.increment(error))
            take(*it);
    } else {
        for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, error), end;
             !error && it != end; it.increment(error))
            take(*it);
    }
    // in path order; a file that several links lead to is taken once, by the first of them
    std::sort(found.begin(), found.end());
    std::vector<std::string> paths;
    std::set<std::string> seen;
    for (const std::string &path : found) {
        std::error_code failed;
        const fs::path real = fs::canonical(path, failed);
        if (seen.insert(failed ? path : real.string()).second) paths.push_back(path);
    }
    std::vector<FontFile> fonts;
    for (const std::string &path : paths) {
        FontFile font{path, read_font_names(path), {}, {}};
        if (const FontDetails details = read_font_details(path); details.is_valid) {
            const std::string version = font_version(details.version_text);
            font.version_label = version.empty() ? details.date : "v" + version;
            font.date = details.date;
        }
        fonts.push_back(std::move(font));
    }
    return fonts;
}

std::optional<std::string> find_font_file(const std::string &font_name, const std::string &fonts_folder) {
    // The first in path order, as the Python app; but of a font the folder keeps in several versions
    // (font_library.h) the newest, by the date inside the font.
    std::optional<FontFile> best;
    for (FontFile &font : scan_fonts(fonts_folder, true))
        if (font.names.libass_name() == font_name && (!best || font.date > best->date)) best = std::move(font);
    return best ? std::optional<std::string>(best->path) : std::nullopt;
}

} // namespace vsg::subtitles
