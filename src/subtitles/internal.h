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

#include "base/pycodecs.h"
#include "base/pytext.h"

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
    const double whole = how == Rounding::Floor ? std::floor(value) : how == Rounding::Ceil ? std::ceil(value) : std::nearbyint(value);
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

// detect_encoding of the Python parsers: a byte order mark decides; without
// one, the first codec of the list that reads all the bytes. has_bom is what
// the Python app records: true for a mark, and true for any file the first
// codec of both lists (UTF-8 with or without a mark) reads.
struct Found {
    py::Codec codec;
    bool has_bom;
};
inline Found find_encoding(std::string_view bytes, const std::vector<py::Codec> &tried, bool utf16_be_mark) {
    const std::string_view start = bytes.substr(0, 4);
    if (start.starts_with("\xEF\xBB\xBF")) return {py::Codec::Utf8Sig, true};
    if (start.starts_with("\xFF\xFE")) return {py::Codec::Utf16Le, true};
    if (utf16_be_mark && start.starts_with("\xFE\xFF")) return {py::Codec::Utf16Be, true};
    for (py::Codec codec : tried)
        if (py::decode(bytes, codec)) return {codec, codec == py::Codec::Utf8Sig};
    return {py::Codec::Utf8, false};
}

} // namespace vsg::subtitles::internal

#endif
