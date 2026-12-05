// Subtitle files: reading one into a Data and writing a Data out, in ASS,
// SSA, SRT and (read only) WebVTT. Port of the Python app's
// python/vsg_core/subtitles/parsers/ and writers/.
//
// What encoding a file is in is found as subtitles/detect.h describes (a
// byte order mark, UTF-8, or a detector's judgement of an older encoding),
// and every file is written as UTF-8. Both differ from the Python app on
// purpose for files that are not UTF-8 (docs/plans/native-rewrite.md, "Fixed
// here: the Python app is wrong"); for UTF-8 files nothing differs.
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
#include "subtitles/frame_grid.h"
#include "subtitles/surgical_rounding.h"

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
// ASS: every part as it was read, in the order it was read, as UTF-8, lines
// ending "\r\n".
// SRT: the dialogue lines numbered (a line read from an SRT file keeps its
// number), bold, italic and underline as <b>, <i>, <u>, every other
// override tag dropped; UTF-8, lines ending "\n".
//
// With a frame grid (the video the lines are shown on), every line that is
// no comment is rounded so that it stays on its frame (surgical_rounding.h:
// down, up only where down would put it on another frame), to centiseconds
// for ASS and milliseconds for SRT; `rounding` then only applies to comment
// lines. What that did is put in `stats` when one is given. A time that is
// not a finite number cannot be written with a grid.
Result<std::string> ass_bytes(const Data &data, const std::string &rounding = "floor", const FrameGrid *grid = nullptr,
                              SurgicalStats *stats = nullptr);
Result<std::string> srt_bytes(const Data &data, const std::string &rounding = "round", const FrameGrid *grid = nullptr,
                              SurgicalStats *stats = nullptr);

// Writes a file by its name's ending (.ass, .ssa, .srt). Without a rounding
// it is "floor" for either kind, as the Python app's save() has it.
Result<void> write_file(const Data &data, const std::string &path,
                        const std::optional<std::string> &rounding = std::nullopt, const FrameGrid *grid = nullptr,
                        SurgicalStats *stats = nullptr);

// Tags of an SRT or WebVTT text as ASS override tags, and back.
std::string srt_text_to_ass(const std::string &text);
std::string vtt_text_to_ass(const std::string &text);
std::string ass_text_to_srt(const std::string &text);

} // namespace vsg::subtitles

#endif
