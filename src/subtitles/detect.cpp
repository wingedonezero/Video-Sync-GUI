#include "subtitles/detect.h"

#include <uchardet.h>

#include "base/encoding.h"
#include "base/pytext.h"

namespace vsg::subtitles {

namespace {

// Subtitle Edit's GetUtf16WithoutByteOrderMark: "LE", "BE" or nothing.
const char *utf16_by_zeros(std::string_view bytes) {
    if (bytes.size() < 64) return nullptr;
    size_t even_zeros = 0, odd_zeros = 0;
    const size_t pairs = bytes.size() / 2;
    for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
        even_zeros += bytes[i] == 0;
        odd_zeros += bytes[i + 1] == 0;
    }
    const double many = static_cast<double>(pairs) * 0.4, few = static_cast<double>(pairs) * 0.02;
    // a zero first in each pair: the high byte comes first
    if (static_cast<double>(even_zeros) > many && static_cast<double>(odd_zeros) < few) return "UTF-16BE";
    if (static_cast<double>(odd_zeros) > many && static_cast<double>(even_zeros) < few) return "UTF-16LE";
    return nullptr;
}

bool well_formed_utf8(std::string_view bytes) {
    // (decoding replaces what is ill-formed: text that comes back unchanged had nothing ill-formed)
    return py::decode_utf8_replace(bytes) == bytes;
}

std::string ask_uchardet(std::string_view bytes) {
    uchardet_t detector = uchardet_new();
    uchardet_handle_data(detector, bytes.data(), bytes.size());
    uchardet_data_end(detector);
    std::string answer = uchardet_get_charset(detector);
    uchardet_delete(detector);
    return answer;
}

// The Encoding Standard's name for one of uchardet's; empty when the standard has no table for it.
std::string_view standard_name(const std::string &detector_name) {
    // two names the standard does not list as labels of encodings it has
    if (detector_name == "UHC") return "EUC-KR"; // (the standard's EUC-KR is the whole of Windows code page 949)
    if (detector_name == "MAC-CYRILLIC") return "x-mac-cyrillic";
    const std::string_view name = enc::name_for_label(detector_name);
    // ("replacement" is the standard's stand-in for encodings it refuses to read)
    return name == "replacement" || name == "x-user-defined" ? std::string_view() : name;
}

DecodedFile decoded(std::string_view bytes, std::string_view name, FoundBy how, bool had_mark) {
    enc::Text text = *enc::decode(bytes, name);
    DecodedFile out;
    out.text = std::move(text.text);
    out.replaced = text.replaced;
    out.encoding = std::string(name);
    out.found_by = how;
    out.had_mark = had_mark;
    return out;
}

DecodedFile decoded_utf32(std::string_view bytes, bool big_endian) {
    enc::Text text = enc::decode_utf32(bytes, big_endian);
    return {std::move(text.text), big_endian ? "UTF-32BE" : "UTF-32LE", FoundBy::Mark, true, text.replaced, {}};
}

} // namespace

const char *found_by_name(FoundBy how) {
    switch (how) {
    case FoundBy::Mark: return "mark";
    case FoundBy::Pattern: return "pattern";
    case FoundBy::Utf8: return "utf-8";
    case FoundBy::Detector: return "detector";
    case FoundBy::Fallback: return "fallback";
    }
    return "";
}

DecodedFile decode_file(std::string_view bytes) {
    using namespace std::string_view_literals;
    // every byte from 0x80 up
    static const std::string kHighBytes = [] {
        std::string all;
        for (int b = 0x80; b <= 0xFF; b++) all += static_cast<char>(b);
        return all;
    }();
    // 1. a byte order mark (UTF-32's little-endian one begins like UTF-16's: it is looked for first)
    if (bytes.starts_with("\xEF\xBB\xBF")) return decoded(bytes.substr(3), "UTF-8", FoundBy::Mark, true);
    if (bytes.starts_with("\xFF\xFE\x00\x00"sv)) return decoded_utf32(bytes.substr(4), false);
    if (bytes.starts_with("\xFF\xFE")) return decoded(bytes.substr(2), "UTF-16LE", FoundBy::Mark, true);
    if (bytes.starts_with("\x00\x00\xFE\xFF"sv)) return decoded_utf32(bytes.substr(4), true);
    if (bytes.starts_with("\xFE\xFF")) return decoded(bytes.substr(2), "UTF-16BE", FoundBy::Mark, true);
    // 2. UTF-16 without one
    if (const char *utf16 = utf16_by_zeros(bytes)) return decoded(bytes, utf16, FoundBy::Pattern, false);
    // 3. UTF-8. One older encoding hides here: ISO-2022-JP writes Japanese in
    // 7-bit bytes, switched by escape sequences, and so passes for ASCII.
    // Plain text holds no escape byte; text that does is shown to the
    // detector, which knows those sequences.
    if (well_formed_utf8(bytes)) {
        if (bytes.find('\x1B') != std::string_view::npos && bytes.find_first_of(kHighBytes) == std::string_view::npos) {
            const std::string answer = ask_uchardet(bytes);
            if (standard_name(answer) == "ISO-2022-JP") {
                DecodedFile out = decoded(bytes, "ISO-2022-JP", FoundBy::Detector, false);
                out.detector = answer;
                return out;
            }
        }
        return decoded(bytes, "UTF-8", FoundBy::Utf8, false);
    }
    // 4. an older encoding
    const std::string answer = ask_uchardet(bytes);
    const std::string_view name = standard_name(answer);
    DecodedFile out = name.empty() ? decoded(bytes, "windows-1252", FoundBy::Fallback, false)
                                   : decoded(bytes, name, FoundBy::Detector, false);
    out.detector = answer;
    return out;
}

} // namespace vsg::subtitles
