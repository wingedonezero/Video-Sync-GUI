// Small helpers shared by the subtitle readers and writers; not part of the
// module's interface.

#ifndef VSG_SUBTITLES_INTERNAL_H
#define VSG_SUBTITLES_INTERNAL_H

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/pytext.h"
#include "subtitles/data.h"
#include "subtitles/detect.h"

namespace vsg::subtitles::internal {

// separator.join(parts)
inline std::string join(const std::vector<std::string> &parts, std::string_view separator) {
    std::string out;
    for (size_t i = 0; i < parts.size(); i++) {
        if (i) out += separator;
        out += parts[i];
    }
    return out;
}

// text.split(separator) and text.split(separator, most): at most `most` cuts.
inline std::vector<std::string> split(const std::string &text, char separator, size_t most = static_cast<size_t>(-1)) {
    std::vector<std::string> parts;
    size_t from = 0;
    while (parts.size() < most) {
        const size_t at = text.find(separator, from);
        if (at == std::string::npos) break;
        parts.push_back(text.substr(from, at - from));
        from = at + 1;
    }
    parts.push_back(text.substr(from));
    return parts;
}

enum class Rounding { Floor, Round, Ceil };

// int(math.floor(x)), int(round(x)) (an exact half to the even neighbour) and
// int(math.ceil(x)); empty for a value that is not finite (Python raises) or
// too large for 64 bits (Python has no limit; no time is that large).
inline std::optional<int64_t> rounded(double value, Rounding how) {
    if (!std::isfinite(value)) return std::nullopt;
    const double whole = how == Rounding::Floor  ? std::floor(value)
                         : how == Rounding::Ceil ? std::ceil(value)
                                                 : std::nearbyint(value);
    if (whole >= 9223372036854775808.0 || whole < -9223372036854775808.0) return std::nullopt;
    return static_cast<int64_t>(whole);
}

// Path(path).suffix.lower(): the name's ending from its last dot (".ass"),
// nothing for a name that starts or ends with its only dot.
inline std::string suffix_lower(const std::string &path) {
    const std::string name = py::path_name(path);
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= name.size()) return "";
    return py::lower_for_compare(name.substr(dot));
}

// What every reader starts with: the file's text (subtitles/detect.h), line
// ends made "\n", and where the text came from noted in the data.
inline std::string text_of(std::string_view bytes, Data &data) {
    DecodedFile file = decode_file(bytes);
    data.source_encoding = file.encoding;
    data.source_found_by = found_by_name(file.found_by);
    data.source_had_mark = file.had_mark;
    data.source_replaced = file.replaced;
    data.source_detector = file.detector;
    // (as the Python app has it for a UTF-8 file, which is what the text now is)
    data.encoding = "utf-8-sig";
    data.has_bom = true;
    return py::universal_newlines(file.text);
}

// Whether every line that is no comment has times surgical rounding can
// work with (Python stops on a time that is not a finite number).
inline bool times_are_finite(const std::vector<Event> &events) {
    for (const Event &event : events)
        if (!event.is_comment && !(std::isfinite(event.start_ms) && std::isfinite(event.end_ms) &&
                                   std::fabs(event.start_ms) < 9.0e15 && std::fabs(event.end_ms) < 9.0e15))
            return false;
    return true;
}

} // namespace vsg::subtitles::internal

#endif
