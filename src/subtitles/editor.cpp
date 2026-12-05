#include "subtitles/editor.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <format>
#include <map>

#include <json.hpp>

#include "base/numbox.h"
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

// ---- the editor's document ----

namespace {

using Json = nlohmann::ordered_json;

// A style's 23 values under the names the Python app gives them (SubtitleStyle.to_dict), in its order.
Fields style_fields(const Style &s) {
    return {{"name", s.name},
            {"fontname", s.fontname},
            {"fontsize", s.fontsize},
            {"primary_color", s.primary_color},
            {"secondary_color", s.secondary_color},
            {"outline_color", s.outline_color},
            {"back_color", s.back_color},
            {"bold", s.bold},
            {"italic", s.italic},
            {"underline", s.underline},
            {"strike_out", s.strike_out},
            {"scale_x", s.scale_x},
            {"scale_y", s.scale_y},
            {"spacing", s.spacing},
            {"angle", s.angle},
            {"border_style", s.border_style},
            {"outline", s.outline},
            {"shadow", s.shadow},
            {"alignment", s.alignment},
            {"margin_l", s.margin_l},
            {"margin_r", s.margin_r},
            {"margin_v", s.margin_v},
            {"encoding", s.encoding}};
}

// One value put on a style by its name; a name the style has not, or a value of another kind, is passed over.
void set_style_field(Style &s, const std::string &key, const Value &value) {
    const auto text = [&](std::string &into) {
        if (const std::string *v = std::get_if<std::string>(&value)) into = *v;
    };
    const auto number = [&](double &into) {
        if (const double *v = std::get_if<double>(&value))
            into = *v;
        else if (const int64_t *w = std::get_if<int64_t>(&value))
            into = static_cast<double>(*w);
    };
    const auto whole = [&](int64_t &into) {
        if (const int64_t *v = std::get_if<int64_t>(&value))
            into = *v;
        else if (const double *d = std::get_if<double>(&value); d && *d == std::floor(*d) && std::abs(*d) < 9e15)
            into = static_cast<int64_t>(*d);
    };
    if (key == "fontname")
        text(s.fontname);
    else if (key == "fontsize")
        number(s.fontsize);
    else if (key == "primary_color")
        text(s.primary_color);
    else if (key == "secondary_color")
        text(s.secondary_color);
    else if (key == "outline_color")
        text(s.outline_color);
    else if (key == "back_color")
        text(s.back_color);
    else if (key == "bold")
        whole(s.bold);
    else if (key == "italic")
        whole(s.italic);
    else if (key == "underline")
        whole(s.underline);
    else if (key == "strike_out")
        whole(s.strike_out);
    else if (key == "scale_x")
        number(s.scale_x);
    else if (key == "scale_y")
        number(s.scale_y);
    else if (key == "spacing")
        number(s.spacing);
    else if (key == "angle")
        number(s.angle);
    else if (key == "border_style")
        whole(s.border_style);
    else if (key == "outline")
        number(s.outline);
    else if (key == "shadow")
        number(s.shadow);
    else if (key == "alignment")
        whole(s.alignment);
    else if (key == "margin_l")
        whole(s.margin_l);
    else if (key == "margin_r")
        whole(s.margin_r);
    else if (key == "margin_v")
        whole(s.margin_v);
    else if (key == "encoding")
        whole(s.encoding);
}

Style *style_named(Data &data, const std::string &name) {
    for (Style &style : data.styles)
        if (style.name == name) return &style;
    return nullptr;
}

const Style *style_named(const std::vector<Style> &styles, const std::string &name) {
    for (const Style &style : styles)
        if (style.name == name) return &style;
    return nullptr;
}

bool holds(const std::vector<std::string> &names, const std::string &name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

// The filter's styles that the track has, in the track's order: what is ticked in the list.
std::vector<std::string> ticked(const EditorDoc &doc) {
    std::vector<std::string> out;
    for (const Style &style : doc.data.styles)
        if (holds(doc.filter.styles, style.name)) out.push_back(style.name);
    return out;
}

void put(std::vector<int64_t> &sorted, int64_t value) {
    const auto at = std::lower_bound(sorted.begin(), sorted.end(), value);
    if (at == sorted.end() || *at != value) sorted.insert(at, value);
}

bool take(std::vector<int64_t> &sorted, int64_t value) {
    const auto at = std::lower_bound(sorted.begin(), sorted.end(), value);
    if (at == sorted.end() || *at != value) return false;
    sorted.erase(at);
    return true;
}

std::vector<int64_t> as_set(std::vector<int64_t> values) {
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    return values;
}

Json json_of(const Value &value) {
    if (const bool *b = std::get_if<bool>(&value)) return *b;
    if (const int64_t *i = std::get_if<int64_t>(&value)) return *i;
    if (const double *d = std::get_if<double>(&value)) return *d;
    if (const std::string *t = std::get_if<std::string>(&value)) return *t;
    return nullptr;
}

std::optional<Json> parsed(std::string_view text) {
    if (text.empty()) return Json(nullptr);
    Json value = Json::parse(text, nullptr, false);
    if (value.is_discarded()) return std::nullopt;
    return value;
}

Error step_refused(std::string text) {
    return Error{Msg::EditStepRefused, std::move(text)};
}

} // namespace

bool has_override_block(const std::string &text) {
    // "{[^}]+}": an opening brace, at least one character that is no closing one, a closing brace
    for (size_t at = text.find('{'); at != std::string::npos; at = text.find('{', at + 1)) {
        const size_t close = text.find('}', at + 1);
        if (close == std::string::npos) return false;
        if (close > at + 1) return true;
    }
    return false;
}

std::string strip_style_tags(const std::string &text) {
    if (!has_override_block(text)) return text;
    // Python's r"\\(c|1c|...|p)[^\\}]*" taken out: at a backslash that one of the names follows, everything up to
    // the next backslash or closing brace goes (which of the names it is makes no difference to how far)
    static const char *const kNames[] = {"c",   "1c",   "2c",  "3c",  "4c",  "fn",  "fs",   "bord", "shad",
                                         "b",   "i",    "u",   "s",   "an",  "pos", "move", "fad",  "fade",
                                         "org", "clip", "frx", "fry", "frz", "fax", "fay",  "fscx", "fscy",
                                         "fsp", "fe",   "q",   "r",   "t",   "p"};
    std::string out;
    for (size_t at = 0; at < text.size();) {
        bool tag = false;
        if (text[at] == '\\')
            for (const char *name : kNames)
                if (text.compare(at + 1, std::strlen(name), name) == 0) {
                    tag = true;
                    break;
                }
        if (!tag) {
            out += text[at++];
            continue;
        }
        ++at;
        while (at < text.size() && text[at] != '\\' && text[at] != '}') ++at;
    }
    // str.replace("{}", ""): once through, from the left
    std::string cleaned;
    for (size_t at = 0; at < out.size();) {
        if (out.compare(at, 2, "{}") == 0) {
            at += 2;
        } else {
            cleaned += out[at++];
        }
    }
    return cleaned;
}

Result<Data> apply_script_edits(const Data &file, const ScriptEdits &edits) {
    Data data = file;
    const auto there = [&](int64_t line) { return line >= 0 && static_cast<size_t>(line) < data.events.size(); };
    for (const auto &[line, style] : edits.styles)
        if (there(line) && style_named(data.styles, style)) data.events[static_cast<size_t>(line)].style = style;
    for (const int64_t line : edits.stripped)
        if (there(line)) {
            std::string &text = data.events[static_cast<size_t>(line)].text;
            text = strip_style_tags(text);
        }
    if (edits.resample) {
        std::vector<std::string> log;
        if (auto done = apply_rescale(data, *edits.resample, log); !done) return std::unexpected(done.error());
    }
    return data;
}

Size script_size(const Data &data) {
    const auto side = [&](const char *key) -> int64_t {
        const std::string *value = data.info(key);
        if (!value) return 0;
        const std::string text = py::strip(*value);
        int64_t number = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
        return error == std::errc() && end == text.data() + text.size() ? number : 0;
    };
    return {side("PlayResX"), side("PlayResY")};
}

namespace {

bool among(const std::vector<int64_t> &lines, int64_t line) {
    return std::find(lines.begin(), lines.end(), line) != lines.end();
}

// The document made anew of its file: the script edits, then these style changes.
Result<void> remake(EditorDoc &doc, ScriptEdits edits, const std::vector<StylePatch> &style_patch) {
    auto made = apply_script_edits(doc.file, edits);
    if (!made) return std::unexpected(made.error());
    doc.data = std::move(*made);
    doc.original = doc.data.styles;
    doc.edits = std::move(edits);
    for (const auto &[name, fields] : style_patch)
        if (Style *style = style_named(doc.data, name))
            for (const auto &[key, value] : fields) set_style_field(*style, key, value);
    return {};
}

} // namespace

EditorDoc open_editor(Data data, const std::vector<StylePatch> &style_patch, const std::optional<FilterConfig> &filter,
                      std::vector<FontReplacement> fonts, ScriptEdits edits) {
    EditorDoc doc;
    doc.file = std::move(data);
    edits.stripped = as_set(std::move(edits.stripped));
    if (!remake(doc, edits, style_patch)) {
        // a resample that cannot be done: the track without it (the edits of single lines always can)
        edits.resample.reset();
        (void)remake(doc, edits, style_patch);
    }
    if (filter) {
        doc.filter = *filter;
        doc.filter.forced_include = as_set(std::move(doc.filter.forced_include));
        doc.filter.forced_exclude = as_set(std::move(doc.filter.forced_exclude));
        // the list is filled and ticked: once one of the styles is ticked, the filter is what is ticked
        if (auto found = ticked(doc); !found.empty()) doc.filter.styles = std::move(found);
    }
    doc.fonts = std::move(fonts);
    return doc;
}

Result<void> resample_script(EditorDoc &doc, Size size) {
    if (size.first < 1 || size.first > 9999 || size.second < 1 || size.second > 9999)
        return std::unexpected(step_refused("a resample is to a width and a height from 1 to 9999"));
    // the changed style values, scaled as the script is from the size it has now (the Python editor's resample of
    // the track as it stands)
    Data now = doc.data;
    std::vector<std::string> log;
    if (auto done = apply_rescale(now, size, log); !done) return std::unexpected(step_refused(done.error().text));
    std::vector<StylePatch> changed = style_changes(doc);
    for (auto &[name, fields] : changed)
        if (const Style *scaled = style_named(now.styles, name)) {
            const Fields all = style_fields(*scaled);
            for (auto &[key, value] : fields)
                for (const auto &[other, scaled_value] : all)
                    if (other == key) value = scaled_value;
        }
    ScriptEdits edits = doc.edits;
    edits.resample = script_size(doc.file) == size ? std::nullopt : std::optional<Size>(size);
    if (auto made = remake(doc, std::move(edits), changed); !made)
        return std::unexpected(step_refused(made.error().text));
    return {};
}

size_t strip_tags(EditorDoc &doc, const std::vector<int64_t> &lines) {
    ScriptEdits edits = doc.edits;
    size_t changed = 0;
    for (const int64_t line : lines) {
        if (line < 0 || static_cast<size_t>(line) >= doc.data.events.size() || among(edits.stripped, line)) continue;
        const std::string &text = doc.data.events[static_cast<size_t>(line)].text;
        if (strip_style_tags(text) == text) continue;
        edits.stripped.push_back(line);
        ++changed;
    }
    if (changed == 0) return 0;
    edits.stripped = as_set(std::move(edits.stripped));
    return remake(doc, std::move(edits), style_changes(doc)) ? changed : 0;
}

size_t restore_tags(EditorDoc &doc, const std::vector<int64_t> &lines) {
    ScriptEdits edits = doc.edits;
    const size_t before = edits.stripped.size();
    std::erase_if(edits.stripped, [&](int64_t line) { return among(lines, line); });
    const size_t restored = before - edits.stripped.size();
    if (restored == 0) return 0;
    return remake(doc, std::move(edits), style_changes(doc)) ? restored : 0;
}

bool set_line_style(EditorDoc &doc, int64_t line, const std::string &style) {
    if (line < 0 || static_cast<size_t>(line) >= doc.data.events.size() || !style_named(doc.data.styles, style))
        return false;
    if (doc.data.events[static_cast<size_t>(line)].style == style) return true;
    ScriptEdits edits = doc.edits;
    std::erase_if(edits.styles, [&](const auto &one) { return one.first == line; });
    // (the style the file has for the line: no edit at all)
    if (doc.file.events[static_cast<size_t>(line)].style != style) {
        edits.styles.emplace_back(line, style);
        std::sort(edits.styles.begin(), edits.styles.end());
    }
    return static_cast<bool>(remake(doc, std::move(edits), style_changes(doc)));
}

StripSaid strip_tags_said(size_t selected, size_t changed) {
    if (selected == 0) return {"No lines selected. Select lines in the Events table first.", false};
    if (changed == 0) return {"No lines with style tags in selection.", false};
    return {std::format("✓ Stripped tags from {} line(s).", changed), true};
}

std::optional<StyleForm> style_form(const Style &style) {
    StyleForm form;
    const auto primary = ass_color_to_qt(style.primary_color), secondary = ass_color_to_qt(style.secondary_color),
               outline = ass_color_to_qt(style.outline_color), back = ass_color_to_qt(style.back_color);
    if (!primary || !secondary || !outline || !back) return std::nullopt;
    form.fontname = style.fontname;
    form.fontsize = two_decimal_box(style.fontsize, 1.0, 500.0);
    form.primary = *primary, form.secondary = *secondary, form.outline_color = *outline, form.back = *back;
    form.bold = style.bold != 0, form.italic = style.italic != 0;
    form.underline = style.underline != 0, form.strikeout = style.strike_out != 0;
    form.outline = two_decimal_box(style.outline, 0.0, 20.0);
    form.shadow = two_decimal_box(style.shadow, 0.0, 20.0);
    form.margin_l = std::clamp<int64_t>(style.margin_l, 0, 9999);
    form.margin_r = std::clamp<int64_t>(style.margin_r, 0, 9999);
    form.margin_v = std::clamp<int64_t>(style.margin_v, 0, 9999);
    return form;
}

bool apply_style_form(EditorDoc &doc, const std::string &name, const StyleForm &form) {
    Style *style = style_named(doc.data, name);
    if (!style) return false;
    const auto primary = qt_color_to_ass(form.primary), secondary = qt_color_to_ass(form.secondary),
               outline = qt_color_to_ass(form.outline_color), back = qt_color_to_ass(form.back);
    if (!primary || !secondary || !outline || !back) return false;
    style->fontname = form.fontname;
    style->fontsize = form.fontsize;
    style->primary_color = *primary, style->secondary_color = *secondary;
    style->outline_color = *outline, style->back_color = *back;
    style->bold = form.bold ? -1 : 0, style->italic = form.italic ? -1 : 0;
    style->underline = form.underline ? -1 : 0, style->strike_out = form.strikeout ? -1 : 0;
    style->outline = form.outline, style->shadow = form.shadow;
    style->margin_l = form.margin_l, style->margin_r = form.margin_r, style->margin_v = form.margin_v;
    return true;
}

bool reset_style(EditorDoc &doc, const std::string &name) {
    Style *style = style_named(doc.data, name);
    const Style *original = style_named(doc.original, name);
    if (!style || !original) return false;
    *style = *original;
    return true;
}

void set_font_replacements(EditorDoc &doc, std::vector<FontReplacement> replacements) {
    // (a style named twice: the later one, where the first stood)
    std::vector<FontReplacement> kept;
    for (FontReplacement &r : replacements) {
        const auto same =
            std::find_if(kept.begin(), kept.end(), [&](const FontReplacement &k) { return k.style == r.style; });
        if (same == kept.end())
            kept.push_back(std::move(r));
        else
            *same = std::move(r);
    }
    doc.fonts = std::move(kept);
    for (Style &style : doc.data.styles) {
        const auto named = std::find_if(doc.fonts.begin(), doc.fonts.end(),
                                        [&](const FontReplacement &r) { return r.style == style.name; });
        if (named != doc.fonts.end()) {
            if (!named->new_font_name.empty()) style.fontname = named->new_font_name;
        } else if (const Style *original = style_named(doc.original, style.name);
                   original && !original->fontname.empty()) {
            style.fontname = original->fontname;
        }
    }
}

bool set_filter_mode(EditorDoc &doc, const std::string &mode) {
    if (mode != "include" && mode != "exclude") return false;
    doc.filter.mode = mode;
    return true;
}

void set_filter_styles(EditorDoc &doc, const std::vector<std::string> &styles) {
    std::vector<std::string> wanted;
    for (const Style &style : doc.data.styles)
        if (holds(styles, style.name)) wanted.push_back(style.name);
    if (wanted != ticked(doc)) doc.filter.styles = std::move(wanted);
}

void force_include(EditorDoc &doc, int64_t line) {
    if (line < 0 || line >= static_cast<int64_t>(doc.data.events.size())) return;
    take(doc.filter.forced_exclude, line);
    put(doc.filter.forced_include, line);
}

void force_exclude(EditorDoc &doc, int64_t line) {
    if (line < 0 || line >= static_cast<int64_t>(doc.data.events.size())) return;
    take(doc.filter.forced_include, line);
    put(doc.filter.forced_exclude, line);
}

void clear_forced(EditorDoc &doc, int64_t line) {
    if (line < 0 || line >= static_cast<int64_t>(doc.data.events.size())) return;
    take(doc.filter.forced_include, line);
    take(doc.filter.forced_exclude, line);
}

std::vector<int64_t> kept_lines(const EditorDoc &doc) {
    std::vector<int64_t> kept;
    const bool include = doc.filter.mode == "include";
    for (size_t i = 0; i < doc.data.events.size(); ++i) {
        const Event &event = doc.data.events[i];
        const auto line = static_cast<int64_t>(i);
        bool keep = true;
        if (!event.is_comment) {
            const bool match = holds(doc.filter.styles, event.style);
            keep = include ? match : !match;
            if (std::binary_search(doc.filter.forced_include.begin(), doc.filter.forced_include.end(), line))
                keep = true;
            if (std::binary_search(doc.filter.forced_exclude.begin(), doc.filter.forced_exclude.end(), line))
                keep = false;
        }
        if (keep) kept.push_back(line);
    }
    return kept;
}

std::vector<int64_t> overlapping_lines(const Data &data, int64_t line) {
    std::vector<int64_t> out;
    if (line < 0 || line >= static_cast<int64_t>(data.events.size())) return out;
    const Event &target = data.events[static_cast<size_t>(line)];
    for (size_t i = 0; i < data.events.size(); ++i) {
        const Event &event = data.events[i];
        if (static_cast<int64_t>(i) == line || event.is_comment) continue;
        if (target.start_ms < event.end_ms && event.start_ms < target.end_ms) out.push_back(static_cast<int64_t>(i));
    }
    return out;
}

bool has_effect_tags(const std::string &text) {
    const std::u32string points = py::code_points(text);
    // a letter as Python's re compares it when case is ignored
    const auto folded = [](char32_t c) -> char32_t {
        if (c >= U'A' && c <= U'Z') return c + 32;
        if (c == 0x212A) return U'k'; // the Kelvin sign
        if (c == 0x017F) return U's'; // the long s
        if (c == 0x0131) return U'i'; // the dotless i
        return c;
    };
    const size_t size = points.size();
    const auto word_at = [&](size_t at, std::u32string_view word) {
        if (at + word.size() > size) return false;
        for (size_t i = 0; i < word.size(); ++i)
            if (folded(points[at + i]) != word[i]) return false;
        return true;
    };
    // the word, any spaces, an opening bracket
    const auto call_at = [&](size_t at, std::u32string_view word) {
        if (!word_at(at, word)) return false;
        size_t after = at + word.size();
        while (after < size && py::is_space(points[after])) ++after;
        return after < size && points[after] == U'(';
    };
    const auto digit_at = [&](size_t at) { return at < size && py::decimal_digit(points[at]) >= 0; };
    const auto one_to_nine_at = [&](size_t at) { return at < size && points[at] >= U'1' && points[at] <= U'9'; };
    for (size_t i = 0; i + 1 < size; ++i) {
        if (points[i] != U'\\') continue;
        const size_t at = i + 1;
        for (const std::u32string_view word : {U"pos", U"move", U"org", U"fad", U"fade", U"t", U"clip", U"iclip"})
            if (call_at(at, word)) return true;
        if (word_at(at, U"k")) {
            const bool longer = at + 1 < size && (folded(points[at + 1]) == U'f' || folded(points[at + 1]) == U'o');
            if (digit_at(at + 1) || (longer && digit_at(at + 2))) return true;
        }
        if (word_at(at, U"an") && one_to_nine_at(at + 2)) return true;
        if (word_at(at, U"p") && one_to_nine_at(at + 1)) return true;
    }
    return false;
}

std::vector<int64_t> flagged_lines(const EditorDoc &doc) {
    std::vector<int64_t> flagged;
    const std::vector<int64_t> kept = kept_lines(doc);
    for (size_t i = 0; i < doc.data.events.size(); ++i) {
        const auto line = static_cast<int64_t>(i);
        if (!std::binary_search(kept.begin(), kept.end(), line) && has_effect_tags(doc.data.events[i].text))
            flagged.push_back(line);
    }
    return flagged;
}

int64_t next_flagged(const std::vector<int64_t> &flagged, int64_t picked) {
    if (flagged.empty()) return -1;
    for (const int64_t line : flagged)
        if (line > picked) return line;
    return flagged.front();
}

std::string filter_said(const EditorDoc &doc) {
    int64_t comments = 0;
    for (const Event &event : doc.data.events) comments += event.is_comment ? 1 : 0;
    const int64_t total = static_cast<int64_t>(doc.data.events.size()) - comments;
    const int64_t kept = static_cast<int64_t>(kept_lines(doc).size()) - comments;
    return std::format("Result: {} events {}, {} events removed (total: {})", kept,
                       doc.filter.mode == "include" ? "included" : "kept", total - kept, total);
}

std::vector<FontChoice> font_choices(const std::vector<FontFile> &fonts) {
    std::vector<const FontFile *> sorted;
    for (const FontFile &font : fonts) sorted.push_back(&font);
    std::stable_sort(sorted.begin(), sorted.end(), [](const FontFile *a, const FontFile *b) {
        return py::lower(a->names.family_name) < py::lower(b->names.family_name);
    });
    std::vector<FontChoice> choices = {{"(none)", "", ""}};
    for (const FontFile *font : sorted) {
        const FontNames &names = font->names;
        FontChoice choice;
        choice.path = font->path;
        if (!names.full_name.empty() && names.full_name != names.family_name) {
            // (the full name tells a family's fonts apart: "Vesta Pro Bold", "Vesta Pro Bold Italic")
            choice.shown = choice.libass_name = names.full_name;
        } else {
            choice.shown = choice.libass_name = names.family_name;
            if (!names.subfamily.empty() && py::lower(names.subfamily) != "regular")
                choice.shown += " (" + names.subfamily + ")";
        }
        choices.push_back(std::move(choice));
    }
    // One font in several versions (the fonts folder keeps them: font_library.h) would be offered under one name
    // more than once: each then says its version, the newest first. (The app's own; the Python list shows the
    // name twice.)
    std::map<std::string, std::vector<size_t>> same; // by what is shown: where in the list
    for (size_t i = 1; i < choices.size(); i++) same[choices[i].shown].push_back(i);
    for (const auto &[shown, places] : same) {
        const auto file = [&](size_t place) { return sorted[place - 1]; };
        const bool differ = std::any_of(places.begin(), places.end(), [&](size_t place) {
            return file(place)->version_label != file(places.front())->version_label ||
                   file(place)->date != file(places.front())->date;
        });
        if (!differ) continue;
        // into the places these had, the newest first
        std::vector<size_t> order = places;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return file(a)->date > file(b)->date; });
        std::vector<FontChoice> named;
        for (const size_t from : order) {
            FontChoice choice = choices[from];
            // its version; the date as well where another of them has the same version
            std::string label = file(from)->version_label;
            const bool shared = std::any_of(places.begin(), places.end(), [&](size_t other) {
                return other != from && file(other)->version_label == label;
            });
            if (shared && !file(from)->date.empty() && label != file(from)->date)
                label += (label.empty() ? "" : ", ") + file(from)->date;
            if (!label.empty()) choice.shown += "  [" + label + "]";
            named.push_back(std::move(choice));
        }
        for (size_t k = 0; k < places.size(); k++) choices[places[k]] = std::move(named[k]);
    }
    return choices;
}

std::vector<FontRow> font_rows(const EditorDoc &doc, const std::vector<FontFile> &fonts) {
    const std::vector<FontChoice> choices = font_choices(fonts);
    std::vector<FontRow> rows;
    for (const Style &style : doc.data.styles) {
        const Style *original = style_named(doc.original, style.name);
        const std::string &font = original ? original->fontname : style.fontname;
        if (font.empty()) continue;
        FontRow row{style.name, font, choices, 0};
        const auto replaced = std::find_if(doc.fonts.begin(), doc.fonts.end(),
                                           [&](const FontReplacement &r) { return r.style == style.name; });
        if (replaced != doc.fonts.end() && !replaced->new_font_name.empty()) {
            size_t found = 0;
            // the replacement's own file, when the folder has it
            if (replaced->font_file_path)
                for (size_t i = 1; i < row.choices.size() && !found; ++i)
                    if (row.choices[i].path == *replaced->font_file_path &&
                        row.choices[i].libass_name == replaced->new_font_name)
                        found = i;
            for (size_t i = 1; i < row.choices.size() && !found; ++i)
                if (row.choices[i].shown.starts_with(replaced->new_font_name)) found = i;
            if (!found) {
                row.choices.push_back({replaced->new_font_name, "", ""});
                found = row.choices.size() - 1;
            }
            row.current = found;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<std::string> replacement_font_files(const EditorDoc &doc) {
    std::vector<std::string> files;
    for (const FontReplacement &one : doc.fonts)
        if (one.font_file_path && !one.font_file_path->empty() &&
            std::find(files.begin(), files.end(), *one.font_file_path) == files.end())
            files.push_back(*one.font_file_path);
    return files;
}

std::vector<FontReplacement> picked_fonts(const std::vector<FontRow> &rows) {
    std::vector<FontReplacement> picked;
    for (const FontRow &row : rows) {
        if (row.current >= row.choices.size()) continue;
        const FontChoice &choice = row.choices[row.current];
        if (choice.shown.empty() || choice.shown == "(none)") continue;
        FontReplacement one;
        one.style = row.style;
        one.original_font = row.original_font;
        // (a name that is in no file: what stands before a bracket)
        one.new_font_name =
            !choice.libass_name.empty() ? choice.libass_name : choice.shown.substr(0, choice.shown.find(" ("));
        if (!choice.path.empty()) one.font_file_path = choice.path;
        picked.push_back(std::move(one));
    }
    return picked;
}

std::vector<StylePatch> style_changes(const EditorDoc &doc) {
    std::vector<StylePatch> patch;
    for (const Style &style : doc.data.styles) {
        const Style *original = style_named(doc.original, style.name);
        if (!original) continue;
        const Fields now = style_fields(style), was = style_fields(*original);
        Fields changed;
        for (size_t i = 0; i < now.size(); ++i)
            if (now[i].second != was[i].second) changed.push_back(now[i]);
        if (!changed.empty()) patch.emplace_back(style.name, std::move(changed));
    }
    return patch;
}

std::string style_patch_json(const std::vector<StylePatch> &patch) {
    if (patch.empty()) return {};
    Json out = Json::object();
    for (const auto &[name, fields] : patch) {
        Json values = Json::object();
        for (const auto &[key, value] : fields) values[key] = json_of(value);
        out[name] = std::move(values);
    }
    return out.dump();
}

std::string font_replacements_json(const std::vector<FontReplacement> &fonts) {
    if (fonts.empty()) return {};
    Json out = Json::object();
    for (const FontReplacement &r : fonts)
        out[r.style] = Json{{"original_font", r.original_font},
                            {"new_font_name", r.new_font_name},
                            {"font_file_path", r.font_file_path ? Json(*r.font_file_path) : Json(nullptr)}};
    return out.dump();
}

std::string filter_config_json(const FilterConfig &filter) {
    return Json{{"filter_mode", filter.mode},
                {"filter_styles", filter.styles},
                {"forced_include", filter.forced_include},
                {"forced_exclude", filter.forced_exclude}}
        .dump();
}

Result<std::vector<StylePatch>> style_patch_of(std::string_view json) {
    const auto value = parsed(json);
    if (!value || !(value->is_null() || value->is_object()))
        return fail(Msg::StyleEditsRefused, "style changes that are no JSON object");
    std::vector<StylePatch> out;
    if (value->is_null()) return out;
    for (const auto &[name, values] : value->items()) {
        Fields fields;
        if (values.is_object())
            for (const auto &[key, v] : values.items()) {
                if (v.is_string())
                    fields.emplace_back(key, v.get<std::string>());
                else if (v.is_boolean())
                    fields.emplace_back(key, v.get<bool>());
                else if (v.is_number_integer())
                    fields.emplace_back(key, v.get<int64_t>());
                else if (v.is_number())
                    fields.emplace_back(key, v.get<double>());
                else
                    fields.emplace_back(key, nullptr);
            }
        out.emplace_back(name, std::move(fields));
    }
    return out;
}

Result<std::vector<FontReplacement>> font_replacements_of(std::string_view json) {
    const auto value = parsed(json);
    if (!value || !(value->is_null() || value->is_object()))
        return fail(Msg::StyleEditsRefused, "font replacements that are no JSON object");
    std::vector<FontReplacement> out;
    if (value->is_null()) return out;
    for (const auto &[name, r] : value->items()) {
        FontReplacement one;
        one.style = name;
        if (r.is_object()) {
            if (r.contains("original_font") && r["original_font"].is_string()) one.original_font = r["original_font"];
            if (r.contains("new_font_name") && r["new_font_name"].is_string()) one.new_font_name = r["new_font_name"];
            if (r.contains("font_file_path") && r["font_file_path"].is_string())
                one.font_file_path = r["font_file_path"].get<std::string>();
        }
        out.push_back(std::move(one));
    }
    return out;
}

Result<std::optional<FilterConfig>> filter_config_of(std::string_view json) {
    const auto value = parsed(json);
    if (!value || !(value->is_null() || value->is_object()))
        return fail(Msg::StyleEditsRefused, "a filter that is no JSON object");
    if (value->is_null() || value->empty()) return std::optional<FilterConfig>();
    const Json &v = *value;
    FilterConfig filter;
    // (the newer names, or the older ones: "mode" and "styles")
    const auto text_at = [&](const char *key) {
        return v.contains(key) && v[key].is_string() ? v[key].get<std::string>() : std::string();
    };
    if (const std::string mode = text_at("filter_mode"); !mode.empty())
        filter.mode = mode;
    else if (v.contains("mode"))
        filter.mode = text_at("mode");
    const auto names_at = [&](const char *key) {
        std::vector<std::string> names;
        if (v.contains(key) && v[key].is_array())
            for (const Json &name : v[key])
                if (name.is_string() && !holds(names, name.get<std::string>())) names.push_back(name);
        return names;
    };
    filter.styles = names_at("filter_styles");
    if (filter.styles.empty()) filter.styles = names_at("styles");
    const auto lines_at = [&](const char *key) {
        std::vector<int64_t> lines;
        if (v.contains(key) && v[key].is_array())
            for (const Json &line : v[key])
                if (line.is_number_integer()) lines.push_back(line.get<int64_t>());
        return as_set(std::move(lines));
    };
    filter.forced_include = lines_at("forced_include");
    filter.forced_exclude = lines_at("forced_exclude");
    return std::optional<FilterConfig>(std::move(filter));
}

Result<void> apply_editor_step(EditorDoc &doc, std::string_view step_json) {
    const Json step = Json::parse(step_json, nullptr, false);
    if (step.is_discarded() || !step.is_object() || step.size() != 1)
        return std::unexpected(step_refused("an editor step is a JSON object with one name"));
    const std::string kind = step.begin().key();
    const Json &value = step.begin().value();

    if (kind == "style") {
        if (!value.is_array() || value.size() != 2 || !value[0].is_string() || !value[1].is_object())
            return std::unexpected(step_refused("\"style\" takes a style's name and the controls that are set"));
        const std::string name = value[0];
        const Style *style = style_named(doc.data.styles, name);
        if (!style) return std::unexpected(step_refused(std::format("the track has no style {}", name)));
        const auto held = style_form(*style);
        if (!held)
            return std::unexpected(step_refused(std::format("the style {} has a colour that is no hex number", name)));
        StyleForm form = *held;
        bool always = false; // a name typed and a colour picked write the controls even when nothing differs
        for (const auto &[key, v] : value[1].items()) {
            const auto colour = [&](std::string &into) {
                if (!v.is_string() || v.get<std::string>().empty()) return false;
                into = v.get<std::string>();
                always = true;
                return true;
            };
            const auto number = [&](double &into, double low, double high) {
                if (!v.is_number()) return false;
                into = two_decimal_box(v.get<double>(), low, high);
                return true;
            };
            const auto margin = [&](int64_t &into) {
                if (!v.is_number_integer()) return false;
                into = std::clamp<int64_t>(v.get<int64_t>(), 0, 9999);
                return true;
            };
            const auto tick = [&](bool &into) {
                if (!v.is_boolean()) return false;
                into = v.get<bool>();
                return true;
            };
            bool good = false;
            if (key == "fontname") {
                if ((good = v.is_string())) form.fontname = v, always = true;
            } else if (key == "fontsize")
                good = number(form.fontsize, 1.0, 500.0);
            else if (key == "outline")
                good = number(form.outline, 0.0, 20.0);
            else if (key == "shadow")
                good = number(form.shadow, 0.0, 20.0);
            else if (key == "primarycolor")
                good = colour(form.primary);
            else if (key == "secondarycolor")
                good = colour(form.secondary);
            else if (key == "outlinecolor")
                good = colour(form.outline_color);
            else if (key == "backcolor")
                good = colour(form.back);
            else if (key == "bold")
                good = tick(form.bold);
            else if (key == "italic")
                good = tick(form.italic);
            else if (key == "underline")
                good = tick(form.underline);
            else if (key == "strikeout")
                good = tick(form.strikeout);
            else if (key == "marginl")
                good = margin(form.margin_l);
            else if (key == "marginr")
                good = margin(form.margin_r);
            else if (key == "marginv")
                good = margin(form.margin_v);
            if (!good)
                return std::unexpected(
                    step_refused(std::format("\"style\": {} is no control, or its value is of another kind", key)));
        }
        if (!always && form == *held) return {};
        if (!apply_style_form(doc, name, form))
            return std::unexpected(
                step_refused(std::format("the style {} was given a colour that is no hex number", name)));
        return {};
    }
    if (kind == "reset") {
        if (!value.is_string()) return std::unexpected(step_refused("\"reset\" takes a style's name"));
        const std::string name = value;
        const Style *style = style_named(doc.data.styles, name);
        if (!style) return std::unexpected(step_refused(std::format("the track has no style {}", name)));
        if (!style_form(*style))
            return std::unexpected(step_refused(std::format("the style {} has a colour that is no hex number", name)));
        reset_style(doc, name);
        return {};
    }
    if (kind == "fonts") {
        if (!value.is_array()) return std::unexpected(step_refused("\"fonts\" takes a list of replacements"));
        std::vector<FontReplacement> list;
        for (const Json &r : value) {
            if (!r.is_object() || !r.contains("style") || !r["style"].is_string())
                return std::unexpected(step_refused("a font replacement names its style"));
            FontReplacement one;
            one.style = r["style"];
            if (r.contains("original_font") && r["original_font"].is_string()) one.original_font = r["original_font"];
            if (r.contains("new_font_name") && r["new_font_name"].is_string()) one.new_font_name = r["new_font_name"];
            if (r.contains("font_file_path") && r["font_file_path"].is_string())
                one.font_file_path = r["font_file_path"].get<std::string>();
            list.push_back(std::move(one));
        }
        set_font_replacements(doc, std::move(list));
        return {};
    }
    if (kind == "filter-mode") {
        if (!value.is_string() || !set_filter_mode(doc, value))
            return std::unexpected(step_refused("\"filter-mode\" is \"include\" or \"exclude\""));
        return {};
    }
    if (kind == "filter-styles") {
        std::vector<std::string> names;
        if (!value.is_array()) return std::unexpected(step_refused("\"filter-styles\" takes a list of style names"));
        for (const Json &name : value) {
            if (!name.is_string())
                return std::unexpected(step_refused("\"filter-styles\" takes a list of style names"));
            names.push_back(name);
        }
        set_filter_styles(doc, names);
        return {};
    }
    if (kind == "force-include" || kind == "force-exclude" || kind == "clear-forced") {
        if (!value.is_number_integer())
            return std::unexpected(step_refused(std::format("\"{}\" takes a line's number", kind)));
        const int64_t line = value;
        if (kind == "force-include")
            force_include(doc, line);
        else if (kind == "force-exclude")
            force_exclude(doc, line);
        else
            clear_forced(doc, line);
        return {};
    }
    if (kind == "resample") {
        if (!value.is_array() || value.size() != 2 || !value[0].is_number_integer() || !value[1].is_number_integer())
            return std::unexpected(step_refused("\"resample\" takes a width and a height"));
        return resample_script(doc, {value[0].get<int64_t>(), value[1].get<int64_t>()});
    }
    if (kind == "strip-tags" || kind == "restore-tags") {
        if (!value.is_array())
            return std::unexpected(step_refused(std::format("\"{}\" takes a list of lines' numbers", kind)));
        std::vector<int64_t> lines;
        for (const Json &line : value) {
            if (!line.is_number_integer())
                return std::unexpected(step_refused(std::format("\"{}\" takes a list of lines' numbers", kind)));
            lines.push_back(line.get<int64_t>());
        }
        // (lines that have nothing to lose, or to get back, are no error: the window says how many had)
        if (kind == "strip-tags")
            strip_tags(doc, lines);
        else
            restore_tags(doc, lines);
        return {};
    }
    if (kind == "line-style") {
        if (!value.is_array() || value.size() != 2 || !value[0].is_number_integer() || !value[1].is_string())
            return std::unexpected(step_refused("\"line-style\" takes a line's number and a style's name"));
        if (!set_line_style(doc, value[0].get<int64_t>(), value[1].get<std::string>()))
            return std::unexpected(step_refused(
                std::format("line {} cannot have the style {}: the track has no such line or no such style",
                            value[0].get<int64_t>(), value[1].get<std::string>())));
        return {};
    }
    return std::unexpected(step_refused(std::format("{} is no editor step", kind)));
}

std::string script_edits_json(const ScriptEdits &edits) {
    if (edits.empty()) return {};
    Json out = Json::object();
    if (edits.resample) out["resample"] = Json::array({edits.resample->first, edits.resample->second});
    if (!edits.stripped.empty()) out["stripped_lines"] = edits.stripped;
    if (!edits.styles.empty()) {
        Json styles = Json::object();
        for (const auto &[line, style] : edits.styles) styles[std::to_string(line)] = style;
        out["line_styles"] = std::move(styles);
    }
    return out.dump();
}

Result<ScriptEdits> script_edits_of(std::string_view json) {
    const auto value = parsed(json);
    if (!value || !(value->is_null() || value->is_object()))
        return fail(Msg::StyleEditsRefused, "script edits that are no JSON object");
    ScriptEdits edits;
    if (value->is_null()) return edits;
    const Json &v = *value;
    if (v.contains("resample") && !v["resample"].is_null()) {
        const Json &size = v["resample"];
        if (!size.is_array() || size.size() != 2 || !size[0].is_number_integer() || !size[1].is_number_integer() ||
            size[0].get<int64_t>() < 1 || size[1].get<int64_t>() < 1)
            return fail(Msg::StyleEditsRefused, "a resample that is no width and height");
        edits.resample = Size{size[0].get<int64_t>(), size[1].get<int64_t>()};
    }
    if (v.contains("stripped_lines") && v["stripped_lines"].is_array()) {
        for (const Json &line : v["stripped_lines"])
            if (line.is_number_integer()) edits.stripped.push_back(line.get<int64_t>());
        edits.stripped = as_set(std::move(edits.stripped));
    }
    if (v.contains("line_styles") && v["line_styles"].is_object()) {
        for (const auto &[line, style] : v["line_styles"].items()) {
            int64_t number = 0;
            const auto [end, error] = std::from_chars(line.data(), line.data() + line.size(), number);
            if (error != std::errc() || end != line.data() + line.size() || !style.is_string()) continue;
            std::erase_if(edits.styles, [&](const auto &one) { return one.first == number; });
            edits.styles.emplace_back(number, style.get<std::string>());
        }
        std::sort(edits.styles.begin(), edits.styles.end());
    }
    return edits;
}

Result<void> apply_editor_steps(EditorDoc &doc, std::string_view steps_json) {
    const Json all = Json::parse(steps_json, nullptr, false);
    if (all.is_discarded() || !all.is_object() || !all.contains("steps") || !all["steps"].is_array())
        return std::unexpected(step_refused("an editor steps file is a JSON object with a list \"steps\""));
    for (size_t i = 0; i < all["steps"].size(); ++i) {
        if (auto done = apply_editor_step(doc, all["steps"][i].dump()); !done)
            return std::unexpected(step_refused(std::format("step {}: {}", i + 1, done.error().text)));
    }
    return {};
}

} // namespace vsg::subtitles
