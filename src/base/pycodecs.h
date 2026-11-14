// Text encodings as Python's codecs read and write them. The subtitle
// reader of the Python app finds a file's encoding by trying a list of
// codecs until one decodes the whole file without an error, and writes the
// file back in the one it found; which bytes a codec accepts, and what they
// become, therefore decides what the app does with a file. These are Python's
// own tables (src/base/pytables.inc, generated from Python), not the
// system's: glibc's Shift-JIS, for one, reads the byte 0x5C as a yen sign
// where Python reads a backslash.
//
// Decoding is strict, as open(path, encoding=...).read() is: any byte that
// is not right fails the whole text.

#ifndef VSG_BASE_PYCODECS_H
#define VSG_BASE_PYCODECS_H

#include <optional>
#include <string>
#include <string_view>

namespace vsg::py {

enum class Codec { Utf8, Utf8Sig, Utf16, Utf16Le, Utf16Be, ShiftJis, Gbk, Gb2312, Big5, Cp1252, Latin1 };

// A codec by the name the Python app uses for it ("utf-8-sig", "utf-16-le",
// "shift_jis", "latin1", ...), and that name.
std::optional<Codec> codec_by_name(std::string_view name);
std::string_view codec_name(Codec codec);

// What reading a file of these bytes as text gives, in UTF-8; empty when
// Python raises UnicodeDecodeError.
//   Utf8Sig  a byte order mark at the start is dropped (and so is a text
//            that is nothing but the mark's first byte or two)
//   Utf16    needs a byte order mark, which says the byte order and is
//            dropped (a file of two bytes or more without one is an error)
//   Utf16Le, Utf16Be   no mark is looked for: one at the start stays in the
//            text as the character U+FEFF
std::optional<std::string> decode(std::string_view bytes, Codec codec);

// What writing this text (UTF-8) to a file gives; empty when Python raises
// UnicodeEncodeError (a character the codec has no bytes for).
//   Utf8Sig  a byte order mark first
//   Utf16    a byte order mark first, then little endian
std::optional<std::string> encode(std::string_view text, Codec codec);

// Whether the bytes are well-formed UTF-8 (no overlong forms, no surrogates,
// nothing above U+10FFFF).
bool is_utf8(std::string_view bytes);

} // namespace vsg::py

#endif
