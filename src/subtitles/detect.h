// What encoding a subtitle file's bytes are in, and its text.
//
// The steps and their order are Subtitle Edit's (its GetEncodingFromFile),
// the tables the Encoding Standard's (base/encoding.h):
//
//   1. A byte order mark says it: UTF-8, UTF-16 or UTF-32, either byte order.
//      The mark is not part of the text.
//   2. UTF-16 without a mark, when the bytes look like it: at least 64 of
//      them, with a zero in more than 40 % of every second position and in
//      fewer than 2 % of the others (Latin text in UTF-16 is that).
//   3. Bytes that are well-formed UTF-8 are UTF-8. (But 7-bit text with
//      escape bytes in it, which the detector calls ISO-2022-JP, is that.)
//   4. Anything else is in some older encoding, and which one can only be
//      judged from what the text would be: uchardet (Mozilla's detector, the
//      one mpv and VLC use) is asked. Its answer is read with the Encoding
//      Standard's table of that name; an answer the standard has no table
//      for, or no answer, is read as windows-1252.
//
// Nothing is refused: a byte that is no text in the encoding found becomes
// U+FFFD, and how many did is reported.
//
// This is not what the Python app does. It tried a list of codecs in turn
// and took the first that raised no error, which read files in older
// encodings wrongly or not at all (docs/plans/native-rewrite.md, "Fixed
// here: the Python app is wrong"). For a UTF-8 file, with or without a
// mark, the text is the same either way.

#ifndef VSG_SUBTITLES_DETECT_H
#define VSG_SUBTITLES_DETECT_H

#include <cstdint>
#include <string>
#include <string_view>

namespace vsg::subtitles {

enum class FoundBy {
    Mark,     // a byte order mark
    Pattern,  // UTF-16 without a mark, by where its zero bytes are
    Utf8,     // the bytes are well-formed UTF-8
    Detector, // uchardet's answer
    Fallback, // uchardet had no answer, or one there is no table for: windows-1252
};

struct DecodedFile {
    std::string text;       // UTF-8, without a mark
    std::string encoding;   // the Encoding Standard's name ("UTF-8", "Shift_JIS", "windows-1251"), or "UTF-32LE" / "UTF-32BE"
    FoundBy found_by = FoundBy::Utf8;
    bool had_mark = false;
    int64_t replaced = 0;   // places that were no text in that encoding and became U+FFFD
    std::string detector;   // what uchardet answered, when it was asked ("" for no answer)
};

DecodedFile decode_file(std::string_view bytes);

const char *found_by_name(FoundBy how);

} // namespace vsg::subtitles

#endif
