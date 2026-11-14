// Subtitle files: reading one into a Data and writing a Data out, in ASS,
// SSA, SRT and (read only) WebVTT. Port of the Python app's
// python/vsg_core/subtitles/parsers/ and writers/.
//
// The Python app does not ask what encoding a file is in: it tries a list of
// codecs in order and takes the first that reads the whole file without an
// error (base/pycodecs.h), and an ASS file is written back in that codec.
// The lists and their order are the Python app's, and so are their
// consequences (docs/plans/native-rewrite.md, "Python behaviour kept as it
// is").
//
// The one rounding of times happens when a file is written: to centiseconds
// for ASS, to milliseconds for SRT.

#ifndef VSG_SUBTITLES_FILES_H
#define VSG_SUBTITLES_FILES_H

#include <optional>
#include <string>
#include <string_view>

#include "base/error.h"
#include "subtitles/data.h"

namespace vsg::subtitles {

// A file's bytes as a Data. path names the file (it is kept as the source,
// and ".ass" against ".ssa" comes from it); nothing is read from it here.
Result<Data> read_ass(std::string_view bytes, const std::string &path);
Result<Data> read_srt(std::string_view bytes, const std::string &path);
Result<Data> read_vtt(std::string_view bytes, const std::string &path);

// Reads a file by its name's ending: .ass, .ssa, .srt, .vtt, in any case.
Result<Data> read_file(const std::string &path);

// The bytes of the file a Data makes. rounding: "floor", "round" (an exact
// half to the even neighbour) or "ceil"; anything else is "floor" for ASS
// and "round" for SRT, as in the Python app.
//
// ASS: every part as it was read, in the order it was read, in the encoding
// it was read with, lines ending "\r\n".
// SRT: the dialogue lines numbered (a line read from an SRT file keeps its
// number), bold, italic and underline as <b>, <i>, <u>, every other
// override tag dropped; UTF-8, lines ending "\n".
Result<std::string> ass_bytes(const Data &data, const std::string &rounding = "floor");
Result<std::string> srt_bytes(const Data &data, const std::string &rounding = "round");

// Writes a file by its name's ending (.ass, .ssa, .srt). Without a rounding
// it is "floor" for either kind, as the Python app's save() has it.
Result<void> write_file(const Data &data, const std::string &path, const std::optional<std::string> &rounding = std::nullopt);

// Tags of an SRT or WebVTT text as ASS override tags, and back.
std::string srt_text_to_ass(const std::string &text);
std::string vtt_text_to_ass(const std::string &text);
std::string ass_text_to_srt(const std::string &text);

} // namespace vsg::subtitles

#endif
