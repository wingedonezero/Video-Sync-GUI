#include "subtitles/editor.h"

#include <format>
#include <map>

#include "base/pytext.h"
#include "subtitles/files.h"
#include "subtitles/style_ops.h"

namespace vsg::subtitles {

namespace {

// re.sub(r"\{[^}]*\}", "", text): every "{" with the nearest "}" after it
// goes, with what is between; a "{" that is never closed stays.
std::string without_blocks(const std::string &text) {
    std::string out;
    size_t at = 0;
    while (at < text.size()) {
        const size_t open = text.find('{', at);
        if (open == std::string::npos) break;
        const size_t close = text.find('}', open + 1);
        if (close == std::string::npos) break;
        out.append(text, at, open - at);
        at = close + 1;
    }
    out.append(text, at, std::string::npos);
    return out;
}

void replace_all(std::string &text, std::string_view what, std::string_view with) {
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + with.size()))
        text.replace(at, what.size(), with);
}

} // namespace

std::string editor_time(double ms) {
    if (!(ms > 0)) ms = 0;                               // max(ms, 0)
    const auto total_cs = static_cast<int64_t>(ms / 10); // int(): towards 0
    const int64_t total_seconds = total_cs / 100;
    const int64_t total_minutes = total_seconds / 60;
    return std::format("{}:{:02d}:{:02d}.{:02d}", total_minutes / 60, total_minutes % 60, total_seconds % 60,
                       total_cs % 100);
}

double chars_per_second(const std::string &text, double duration_ms) {
    if (!(duration_ms > 0)) return 0.0;
    std::string clean = without_blocks(text);
    replace_all(clean, "\\N", " ");
    replace_all(clean, "\\n", " ");
    replace_all(clean, "\\h", " ");
    const auto count = static_cast<double>(py::code_points(py::strip(clean)).size()); // len(): characters, not bytes
    const double seconds = duration_ms / 1000.0;
    return seconds > 0 ? count / seconds : 0.0;
}

CpsCell cps_cell(double cps) {
    CpsCell cell;
    if (!(cps > 0)) {
        cell.text = "-";
        return cell;
    }
    cell.text = std::format("{:.0f}", cps);
    if (cps < 15) {
        cell.red = 100, cell.green = 200, cell.blue = 100;
        cell.tip = cell.text + " CPS - Comfortable reading speed";
    } else if (cps < 20) {
        cell.red = 200, cell.green = 200, cell.blue = 200;
        cell.tip = cell.text + " CPS - Normal reading speed";
    } else if (cps < 25) {
        cell.red = 230, cell.green = 180, cell.blue = 80;
        cell.tip = cell.text + " CPS - Fast reading speed";
    } else {
        cell.red = 230, cell.green = 100, cell.blue = 100;
        cell.tip = cell.text + " CPS - Too fast to read comfortably";
    }
    return cell;
}

EditorView editor_view(const Data &data) {
    EditorView view;
    std::map<std::string, int64_t> counts;
    view.lines.reserve(data.events.size());
    for (size_t i = 0; i < data.events.size(); ++i) {
        const Event &event = data.events[i];
        if (!event.is_comment) ++counts[event.style];
        EditorLine line;
        line.number = static_cast<int64_t>(i) + 1;
        line.layer = event.layer;
        line.start = editor_time(event.start_ms);
        line.end = editor_time(event.end_ms);
        line.start_ms = event.start_ms;
        line.end_ms = event.end_ms;
        line.cps = cps_cell(chars_per_second(event.text, event.end_ms - event.start_ms));
        line.style = event.style;
        line.actor = event.name;
        const bool tagged = event.text.find('{') != std::string::npos && event.text.find('}') != std::string::npos;
        line.text = tagged ? "* " + event.text : event.text;
        line.comment = event.is_comment;
        view.lines.push_back(std::move(line));
    }
    view.styles.reserve(data.styles.size());
    for (const Style &style : data.styles) {
        EditorStyle shown;
        shown.style = style;
        if (const auto found = counts.find(style.name); found != counts.end()) shown.lines = found->second;
        shown.primary = ass_color_to_qt(style.primary_color);
        shown.secondary = ass_color_to_qt(style.secondary_color);
        shown.outline = ass_color_to_qt(style.outline_color);
        shown.back = ass_color_to_qt(style.back_color);
        view.styles.push_back(std::move(shown));
    }
    return view;
}

Result<Data> editor_data(Data read, const std::string &path, bool *converted) {
    if (converted) *converted = false;
    const size_t dot = path.rfind('.');
    if (dot == std::string::npos || py::lower_ascii(path.substr(dot)) != ".srt") return read;
    auto bytes = ass_bytes(read);
    if (!bytes) return std::unexpected(bytes.error());
    auto again = read_ass(*bytes, py::path_with_suffix(path, ".ass"));
    if (again && converted) *converted = true;
    return again;
}

} // namespace vsg::subtitles
