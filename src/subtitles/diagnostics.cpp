#include "subtitles/diagnostics.h"

#include "base/file_map.h"
#include "base/pytext.h"
#include "subtitles/data.h"
#include "subtitles/detect.h"

namespace vsg::subtitles {

namespace {

using Text = std::u32string;

bool is_digit(char32_t c) {
    return py::decimal_digit(c) >= 0;
}

// digits ":" digits ":" digits "." digits at `at`; the place after it, or nothing
size_t time_at(const Text &s, size_t at) {
    for (const char32_t separator : {U':', U':', U'.', U'\0'}) {
        const size_t first = at;
        while (at < s.size() && is_digit(s[at])) at++;
        if (at == first) return std::u32string::npos;
        if (!separator) break;
        if (at >= s.size() || s[at] != separator) return std::u32string::npos;
        at++;
    }
    return at;
}

} // namespace

std::vector<RawTimes> raw_ass_timestamps(std::string_view utf8, int64_t max_events) {
    std::vector<RawTimes> found;
    const Text s = py::code_points(utf8);
    size_t line = 0; // a place a line starts at
    while (line < s.size() && static_cast<int64_t>(found.size()) < max_events) {
        // (Dialogue|Comment): spaces, a layer, then two times and a style, each followed by a comma
        size_t at = std::u32string::npos;
        for (const Text &word : {Text(U"Dialogue:"), Text(U"Comment:")})
            if (s.compare(line, word.size(), word) == 0) at = line + word.size();
        size_t end = std::u32string::npos;
        RawTimes times;
        if (at != std::u32string::npos) {
            while (at < s.size() && py::is_space(s[at])) at++;
            const size_t layer = at;
            while (at < s.size() && is_digit(s[at])) at++;
            if (at > layer && at < s.size() && s[at] == U',') {
                const size_t start = at + 1, start_end = time_at(s, start);
                const bool comma = start_end != std::u32string::npos && start_end < s.size() && s[start_end] == U',';
                const size_t stop = comma ? time_at(s, start_end + 1) : std::u32string::npos;
                if (stop != std::u32string::npos && stop < s.size() && s[stop] == U',') {
                    const size_t style_end = s.find(U',', stop + 1);
                    if (style_end != std::u32string::npos) {
                        times = {py::utf8(s.substr(start, start_end - start)),
                                 py::utf8(s.substr(start_end + 1, stop - start_end - 1)),
                                 py::utf8(s.substr(stop + 1, style_end - stop - 1))};
                        end = style_end + 1;
                    }
                }
            }
        }
        if (end != std::u32string::npos) found.push_back(std::move(times));
        // the next line start at or after where this match ended (or after this line)
        const size_t from = end != std::u32string::npos ? end : line;
        if (end != std::u32string::npos && end > 0 && s[end - 1] == U'\n') {
            line = end;
            continue;
        }
        const size_t newline = s.find(U'\n', from);
        if (newline == std::u32string::npos) break;
        line = newline + 1;
    }
    return found;
}

std::vector<RawTimes> read_raw_ass_timestamps(const std::string &path, int64_t max_events) {
    const auto file = MappedFile::open(path);
    if (!file) return {};
    const DecodedFile decoded =
        decode_file(std::string_view(reinterpret_cast<const char *>(file->bytes().data()), file->bytes().size()));
    return raw_ass_timestamps(py::universal_newlines(decoded.text), max_events);
}

int64_t timestamp_precision(std::string_view time) {
    const size_t point = time.find('.');
    if (point == std::string_view::npos || time.find('.', point + 1) != std::string_view::npos) return 2;
    return static_cast<int64_t>(py::code_points(time.substr(point + 1)).size());
}

double parse_ass_time_text(std::string_view time) {
    const std::string stripped = py::strip(time);
    std::vector<std::string> parts(1);
    for (const char c : stripped) c == ':' ? parts.emplace_back(), void() : parts.back().push_back(c);
    if (parts.size() != 3) return 0.0;
    // the seconds and, after the first point, the centiseconds (what follows a second point is not looked at)
    const size_t point = parts[2].find('.');
    const std::string seconds_text = parts[2].substr(0, point);
    const std::optional<int64_t> hours = py::to_int(parts[0]), minutes = py::to_int(parts[1]),
                                 seconds = py::to_int(seconds_text);
    std::optional<int64_t> centiseconds = 0;
    if (point != std::string::npos) {
        const size_t second_point = parts[2].find('.', point + 1);
        centiseconds = py::to_int(parts[2].substr(
            point + 1, second_point == std::string::npos ? std::string::npos : second_point - point - 1));
    }
    if (!hours || !minutes || !seconds || !centiseconds) return 0.0;
    return static_cast<double>(*hours * 3'600'000 + *minutes * 60'000 + *seconds * 1000 + *centiseconds * 10);
}

} // namespace vsg::subtitles
