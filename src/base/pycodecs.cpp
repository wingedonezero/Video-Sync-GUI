#include "base/pycodecs.h"

#include <cstddef>
#include <cstdint>
#include <unordered_map>

#include "base/pytext.h"

namespace vsg::py {

namespace {

#define VSG_PYTABLES_CODECS
#include "base/pytables.inc"
#undef VSG_PYTABLES_CODECS

// A codec of single bytes and pairs of bytes, from the generated tables.
struct Legacy {
    const int32_t *single;
    const PairTable *pairs;
    const EncodeAs *odd;
    size_t odd_count;
};

const Legacy *legacy(Codec codec) {
    static const Legacy shift_jis{kShiftjisSingle, &kShiftjisPairs, kShiftjisEncode, kShiftjisEncodeCount};
    static const Legacy gbk{kGbkSingle, &kGbkPairs, kGbkEncode, kGbkEncodeCount};
    static const Legacy gb2312{kGb2312Single, &kGb2312Pairs, kGb2312Encode, kGb2312EncodeCount};
    static const Legacy big5{kBig5Single, &kBig5Pairs, kBig5Encode, kBig5EncodeCount};
    static const Legacy cp1252{kCp1252Single, &kCp1252Pairs, kCp1252Encode, kCp1252EncodeCount};
    switch (codec) {
    case Codec::ShiftJis: return &shift_jis;
    case Codec::Gbk: return &gbk;
    case Codec::Gb2312: return &gb2312;
    case Codec::Big5: return &big5;
    case Codec::Cp1252: return &cp1252;
    default: return nullptr;
    }
}

char32_t pair_at(const PairTable &t, uint8_t lead, uint8_t trail) {
    if (lead < t.first_lead || lead > t.last_lead || trail < t.first_trail || trail > t.last_trail) return 0;
    const size_t width = static_cast<size_t>(t.last_trail - t.first_trail) + 1;
    return t.cells[static_cast<size_t>(lead - t.first_lead) * width + static_cast<size_t>(trail - t.first_trail)];
}

// A character's bytes in a legacy codec: its single byte if it has one, else
// the lowest pair that decodes to it, but for the few the generated list
// names. Packed as (length << 16) | (first << 8) | second.
using Encoder = std::unordered_map<char32_t, uint32_t>;

Encoder build_encoder(const Legacy &l) {
    Encoder map;
    const PairTable &t = *l.pairs;
    // highest pair first, so that the lowest is what stays; then the single bytes over them
    if (t.cells)
        for (int lead = t.last_lead; lead >= t.first_lead; lead--)
            for (int trail = t.last_trail; trail >= t.first_trail; trail--)
                if (const char32_t c = pair_at(t, static_cast<uint8_t>(lead), static_cast<uint8_t>(trail)))
                    map[c] = (2u << 16) | (static_cast<uint32_t>(lead) << 8) | static_cast<uint32_t>(trail);
    for (int b = 255; b >= 0; b--)
        if (l.single[b] >= 0) map[static_cast<char32_t>(l.single[b])] = (1u << 16) | (static_cast<uint32_t>(b) << 8);
    for (size_t i = 0; i < l.odd_count; i++)
        map[l.odd[i].character] = (static_cast<uint32_t>(l.odd[i].length) << 16) | (static_cast<uint32_t>(l.odd[i].bytes[0]) << 8) |
                                  static_cast<uint32_t>(l.odd[i].bytes[1]);
    return map;
}

// (each built when first asked for; a static of a function is made once, whichever thread comes first)
const Encoder &encoder(Codec codec) {
    switch (codec) {
    case Codec::ShiftJis: {
        static const Encoder map = build_encoder(*legacy(codec));
        return map;
    }
    case Codec::Gbk: {
        static const Encoder map = build_encoder(*legacy(codec));
        return map;
    }
    case Codec::Gb2312: {
        static const Encoder map = build_encoder(*legacy(codec));
        return map;
    }
    case Codec::Big5: {
        static const Encoder map = build_encoder(*legacy(codec));
        return map;
    }
    default: {
        static const Encoder map = build_encoder(*legacy(Codec::Cp1252));
        return map;
    }
    }
}

// UTF-16 code units to UTF-8; false for a surrogate without its partner.
bool utf16_to_utf8(std::string_view bytes, bool big_endian, std::string &out) {
    if (bytes.size() % 2 != 0) return false;
    const auto unit = [&](size_t i) {
        const auto a = static_cast<unsigned char>(bytes[i]), b = static_cast<unsigned char>(bytes[i + 1]);
        return static_cast<char32_t>(big_endian ? (a << 8) | b : (b << 8) | a);
    };
    for (size_t i = 0; i < bytes.size(); i += 2) {
        char32_t c = unit(i);
        if (c >= 0xDC00 && c <= 0xDFFF) return false;
        if (c >= 0xD800 && c <= 0xDBFF) {
            if (i + 4 > bytes.size()) return false;
            const char32_t low = unit(i + 2);
            if (low < 0xDC00 || low > 0xDFFF) return false;
            c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
            i += 2;
        }
        append_utf8(out, c);
    }
    return true;
}

void append_utf16(std::string &out, char32_t c, bool big_endian) {
    const auto unit = [&](char32_t u) {
        const char high = static_cast<char>(u >> 8), low = static_cast<char>(u & 0xFF);
        out += big_endian ? high : low;
        out += big_endian ? low : high;
    };
    if (c < 0x10000) {
        unit(c);
    } else {
        unit(0xD800 + ((c - 0x10000) >> 10));
        unit(0xDC00 + ((c - 0x10000) & 0x3FF));
    }
}

} // namespace

std::optional<Codec> codec_by_name(std::string_view name) {
    static const std::pair<std::string_view, Codec> names[] = {
        {"utf-8", Codec::Utf8},         {"utf-8-sig", Codec::Utf8Sig}, {"utf-16", Codec::Utf16},   {"utf-16-le", Codec::Utf16Le},
        {"utf-16-be", Codec::Utf16Be}, {"shift_jis", Codec::ShiftJis}, {"gbk", Codec::Gbk},        {"gb2312", Codec::Gb2312},
        {"big5", Codec::Big5},         {"cp1252", Codec::Cp1252},      {"latin1", Codec::Latin1},
    };
    for (const auto &[text, codec] : names)
        if (text == name) return codec;
    return std::nullopt;
}

std::string_view codec_name(Codec codec) {
    switch (codec) {
    case Codec::Utf8: return "utf-8";
    case Codec::Utf8Sig: return "utf-8-sig";
    case Codec::Utf16: return "utf-16";
    case Codec::Utf16Le: return "utf-16-le";
    case Codec::Utf16Be: return "utf-16-be";
    case Codec::ShiftJis: return "shift_jis";
    case Codec::Gbk: return "gbk";
    case Codec::Gb2312: return "gb2312";
    case Codec::Big5: return "big5";
    case Codec::Cp1252: return "cp1252";
    case Codec::Latin1: return "latin1";
    }
    return "";
}

bool is_utf8(std::string_view bytes) {
    const auto at = [&](size_t i) { return static_cast<unsigned char>(bytes[i]); };
    const auto follows = [&](size_t i, unsigned char low, unsigned char high) { return i < bytes.size() && at(i) >= low && at(i) <= high; };
    for (size_t i = 0; i < bytes.size();) {
        const unsigned char b = at(i);
        if (b < 0x80) {
            i += 1;
        } else if (b >= 0xC2 && b <= 0xDF) {
            if (!follows(i + 1, 0x80, 0xBF)) return false;
            i += 2;
        } else if (b >= 0xE0 && b <= 0xEF) {
            // E0: no overlong forms; ED: no surrogates
            const unsigned char low = b == 0xE0 ? 0xA0 : 0x80, high = b == 0xED ? 0x9F : 0xBF;
            if (!follows(i + 1, low, high) || !follows(i + 2, 0x80, 0xBF)) return false;
            i += 3;
        } else if (b >= 0xF0 && b <= 0xF4) {
            // F0: no overlong forms; F4: nothing above U+10FFFF
            const unsigned char low = b == 0xF0 ? 0x90 : 0x80, high = b == 0xF4 ? 0x8F : 0xBF;
            if (!follows(i + 1, low, high) || !follows(i + 2, 0x80, 0xBF) || !follows(i + 3, 0x80, 0xBF)) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

std::optional<std::string> decode(std::string_view bytes, Codec codec) {
    std::string out;
    switch (codec) {
    case Codec::Utf8Sig:
        // (Python's decoder waits for a third byte before it decides whether
        // a text begins with the mark; a text that is only the mark's first
        // byte or two is never decided, and reads as nothing)
        if (bytes.size() < 3 && std::string_view("\xEF\xBB\xBF").starts_with(bytes)) return out;
        if (bytes.starts_with("\xEF\xBB\xBF")) bytes.remove_prefix(3);
        [[fallthrough]];
    case Codec::Utf8:
        if (!is_utf8(bytes)) return std::nullopt;
        return std::string(bytes);
    case Codec::Utf16: {
        // codecs.utf_16's incremental decoder: the mark decides the order, and
        // text of two bytes or more without one is refused
        if (bytes.empty()) return out;
        if (bytes.size() < 2) return std::nullopt;
        const bool little = bytes.starts_with("\xFF\xFE"), big = bytes.starts_with("\xFE\xFF");
        if (!little && !big) return std::nullopt;
        if (!utf16_to_utf8(bytes.substr(2), big, out)) return std::nullopt;
        return out;
    }
    case Codec::Utf16Le:
    case Codec::Utf16Be:
        if (!utf16_to_utf8(bytes, codec == Codec::Utf16Be, out)) return std::nullopt;
        return out;
    case Codec::Latin1:
        for (char c : bytes) append_utf8(out, static_cast<unsigned char>(c));
        return out;
    default: break;
    }
    const Legacy &l = *legacy(codec);
    for (size_t i = 0; i < bytes.size();) {
        const auto b = static_cast<unsigned char>(bytes[i]);
        if (l.single[b] >= 0) {
            append_utf8(out, static_cast<char32_t>(l.single[b]));
            i += 1;
            continue;
        }
        if (i + 1 >= bytes.size()) return std::nullopt;
        const char32_t c = pair_at(*l.pairs, b, static_cast<unsigned char>(bytes[i + 1]));
        if (c == 0) return std::nullopt;
        append_utf8(out, c);
        i += 2;
    }
    return out;
}

std::optional<std::string> encode(std::string_view text, Codec codec) {
    if (!is_utf8(text)) return std::nullopt;
    std::string out;
    switch (codec) {
    case Codec::Utf8Sig:
        out = "\xEF\xBB\xBF";
        [[fallthrough]];
    case Codec::Utf8:
        out += text;
        return out;
    case Codec::Utf16:
        out = "\xFF\xFE";
        [[fallthrough]];
    case Codec::Utf16Le:
    case Codec::Utf16Be:
        for (char32_t c : code_points(text)) append_utf16(out, c, codec == Codec::Utf16Be);
        return out;
    case Codec::Latin1:
        for (char32_t c : code_points(text)) {
            if (c > 0xFF) return std::nullopt;
            out += static_cast<char>(c);
        }
        return out;
    default: break;
    }
    const Encoder &map = encoder(codec);
    for (char32_t c : code_points(text)) {
        const auto found = map.find(c);
        if (found == map.end()) return std::nullopt;
        out += static_cast<char>((found->second >> 8) & 0xFF);
        if ((found->second >> 16) == 2) out += static_cast<char>(found->second & 0xFF);
    }
    return out;
}

} // namespace vsg::py
