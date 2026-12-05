// A look at an ASS file's times as they are written, before the file is
// parsed: for the log lines that show whether reading and writing a track
// loses anything of its timing.
//
// Port of python/vsg_core/subtitles/diagnostics/timestamp_debug.py. The file
// is decoded as every subtitle file is (subtitles/detect.h), where the
// Python code has a short list of codecs of its own to try.

#ifndef VSG_SUBTITLES_DIAGNOSTICS_H
#define VSG_SUBTITLES_DIAGNOSTICS_H

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vsg::subtitles {

struct RawTimes {
    std::string start, end, style;
};

// The start, end and style of the first lines (Dialogue and Comment both) of
// an ASS file's text, as written: up to max_events of them.
std::vector<RawTimes> raw_ass_timestamps(std::string_view text, int64_t max_events = 5);
// The same for a file; nothing when it cannot be read.
std::vector<RawTimes> read_raw_ass_timestamps(const std::string &path, int64_t max_events = 5);

// How many digits a written time has after its point; 2 when it has no single point.
int64_t timestamp_precision(std::string_view time);

// A written time as milliseconds, its fraction counted as centiseconds; 0 for what is no time.
double parse_ass_time_text(std::string_view time);

} // namespace vsg::subtitles

#endif
