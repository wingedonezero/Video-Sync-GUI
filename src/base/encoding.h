// Text encodings as the Encoding Standard defines them
// (https://encoding.spec.whatwg.org/, the standard web browsers follow):
// which bytes are which character in UTF-8, UTF-16 and every legacy encoding
// the standard knows, and the names each encoding goes by.
//
// The tables are the standard's own published files (libs/encoding), turned
// into C++ when the app is built; the decoders here follow the standard's
// text step by step. The legacy encodings are the wide, Windows-compatible
// forms that real files are written in: its Shift_JIS reads what Windows
// calls code page 932, its GBK is gb18030, its Big5 includes the Hong Kong
// characters.
//
// A byte sequence that is not valid in the encoding becomes the replacement
// character U+FFFD, as in a browser, and is counted; nothing is refused.

#ifndef VSG_BASE_ENCODING_H
#define VSG_BASE_ENCODING_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vsg::enc {

// The standard's name of the encoding a label stands for ("sjis",
// "windows-31j" and "Shift_JIS" all give "Shift_JIS"; "latin1" gives
// "windows-1252"): case and whitespace around the label do not matter.
// Empty for a label the standard does not know.
std::string_view name_for_label(std::string_view label);

// Every encoding's name, in the standard's order.
std::vector<std::string_view> names();

struct Text {
    std::string text;     // UTF-8
    int64_t replaced = 0; // how many places became U+FFFD
};

// The bytes read as that encoding (its standard name, as name_for_label
// gives it). A byte order mark is not looked for: one at the start comes out
// as the character U+FEFF. Empty for a name that is none of the standard's
// encodings, or one of the two that are not for reading text ("replacement",
// "x-user-defined").
std::optional<Text> decode(std::string_view bytes, std::string_view name);

// UTF-32, which the standard leaves out and some files are in.
Text decode_utf32(std::string_view bytes, bool big_endian);

} // namespace vsg::enc

#endif
