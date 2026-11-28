// VobSub (.idx and .sub): a DVD's subtitle pictures and their times.
//
// The .idx is text: the frame size, the track's 16 colours, and one
// "timestamp: ..., filepos: ..." line per subtitle. The .sub is an MPEG
// programme stream; at each filepos a subtitle's packets hold its control
// sequences (where it goes, which 4 of the 16 colours, how see-through,
// when it stops) and its picture as run lengths of 2-bit colour numbers,
// odd and even rows apart.
//
// Port of the Python app's
//   python/vsg_core/subtitles/ocr/parsers/vobsub.py      (VobSubParser)
//   python/vsg_core/subtitles/ocr/parsers/raw_vobsub.py  (RawVobSubParser:
//       the pictures in the disc's own colours, which is the form the app
//       uses; the base class's black-on-white pictures are used by nothing
//       and are not ported)

#ifndef VSG_SUBTITLES_VOBSUB_H
#define VSG_SUBTITLES_VOBSUB_H

#include <string>

#include "subtitles/image_subs.h"

namespace vsg::subtitles {

// Timing rules, as SubtitleEdit has them.
inline constexpr int64_t kVobSubMinGapMs = 24;            // between a subtitle with no stop time and the next
inline constexpr int64_t kVobSubMaxDurationMs = 8000;     // no subtitle is shown longer
inline constexpr int64_t kVobSubMinDurationMs = 1000;     // for a subtitle with no stop time of its own
inline constexpr int64_t kVobSubLastDurationMs = 3000;    // the last subtitle, when it has no stop time

// Reads a VobSub track given either of its two files (the other is looked
// for beside it). What cannot be read is told in the result's errors and
// warnings, as the Python parser tells it.
ImageParse parse_vobsub(const std::string &path);

} // namespace vsg::subtitles

#endif
