// ASS and SSA files. Port of python/vsg_core/subtitles/parsers/ass_parser.py
// and writers/ass_writer.py, with Style and Event's from_format_line and
// to_format_values of data.py.

#include <cmath>
#include <format>
#include <map>

#include "base/pytext.h"
#include "subtitles/files.h"
#include "subtitles/internal.h"

namespace vsg::subtitles {

namespace {

// A Format line's field names against a line's values: field name (lower case) -> value.
using FieldMap = std::map<std::string, std::string>;

std::string value_or(const FieldMap &fields, const char *name, const char *otherwise) {
    const auto found = fields.find(name);
    return found == fields.end() ? std::string(otherwise) : found->second;
}

// float(fields[name]) and int(fields[name]), or the default when the line has no such field.
Result<double> number(const FieldMap &fields, const char *name, double otherwise, const std::string &line) {
    const auto found = fields.find(name);
    if (found == fields.end()) return otherwise;
    const auto value = py::to_float(found->second);
    if (!value)
        return fail(Msg::SubtitleValueInvalid,
                    std::format("'{}' is not a number ({} of: {})", found->second, name, line));
    return *value;
}

Result<int64_t> whole(const FieldMap &fields, const char *name, int64_t otherwise, const std::string &line) {
    const auto found = fields.find(name);
    if (found == fields.end()) return otherwise;
    const auto value = py::to_int(found->second);
    if (!value)
        return fail(Msg::SubtitleValueInvalid,
                    std::format("'{}' is not a whole number ({} of: {})", found->second, name, line));
    return *value;
}

// SubtitleStyle.from_format_line
Result<Style> style_from(const std::vector<std::string> &format, const std::vector<std::string> &values,
                         const std::string &line) {
    FieldMap fields;
    for (size_t i = 0; i < format.size() && i < values.size(); i++)
        fields[py::lower_for_compare(py::strip(format[i]))] = py::strip(values[i]);
    Style s;
    s.name = value_or(fields, "name", "Default");
    s.fontname = value_or(fields, "fontname", "Arial");
    const auto colour = [&](const char *british, const char *american, const char *otherwise) {
        return fields.contains(british) ? fields.at(british) : value_or(fields, american, otherwise);
    };
    s.primary_color = colour("primarycolour", "primarycolor", "&H00FFFFFF");
    s.secondary_color = colour("secondarycolour", "secondarycolor", "&H000000FF");
    s.outline_color = colour("outlinecolour", "outlinecolor", "&H00000000");
    s.back_color = colour("backcolour", "backcolor", "&H00000000");
#define VSG_NUMBER(member, name, otherwise)                                                                            \
    if (const auto v = number(fields, name, otherwise, line))                                                          \
        s.member = *v;                                                                                                 \
    else                                                                                                               \
        return std::unexpected(v.error());
#define VSG_WHOLE(member, name, otherwise)                                                                             \
    if (const auto v = whole(fields, name, otherwise, line))                                                           \
        s.member = *v;                                                                                                 \
    else                                                                                                               \
        return std::unexpected(v.error());
    // (in the order Python evaluates them: the first that is no number is the one reported)
    VSG_NUMBER(fontsize, "fontsize", 48)
    VSG_WHOLE(bold, "bold", 0)
    VSG_WHOLE(italic, "italic", 0)
    VSG_WHOLE(underline, "underline", 0)
    VSG_WHOLE(strike_out, "strikeout", 0)
    VSG_NUMBER(scale_x, "scalex", 100)
    VSG_NUMBER(scale_y, "scaley", 100)
    VSG_NUMBER(spacing, "spacing", 0)
    VSG_NUMBER(angle, "angle", 0)
    VSG_WHOLE(border_style, "borderstyle", 1)
    VSG_NUMBER(outline, "outline", 2)
    VSG_NUMBER(shadow, "shadow", 2)
    VSG_WHOLE(alignment, "alignment", 2)
    VSG_WHOLE(margin_l, "marginl", 10)
    VSG_WHOLE(margin_r, "marginr", 10)
    VSG_WHOLE(margin_v, "marginv", 10)
    VSG_WHOLE(encoding, "encoding", 1)
    return s;
}

// The ids of "{=1,2}" anywhere in the text (the first such group); none when there is no such group.
Result<std::vector<int64_t>> extradata_ids(const std::string &text, const std::string &line) {
    const std::u32string s = py::code_points(text);
    for (size_t at = 0; at + 1 < s.size(); at++) {
        if (s[at] != U'{' || s[at + 1] != U'=') continue;
        size_t i = at + 2;
        std::vector<std::u32string> numbers;
        while (true) {
            std::u32string digits;
            while (i < s.size() && py::decimal_digit(s[i]) >= 0) digits += s[i++];
            if (digits.empty()) break;
            numbers.push_back(digits);
            if (i + 1 < s.size() && s[i] == U',' && py::decimal_digit(s[i + 1]) >= 0)
                i++;
            else
                break;
        }
        if (numbers.empty() || i >= s.size() || s[i] != U'}') continue;
        std::vector<int64_t> ids;
        for (const std::u32string &digits : numbers) {
            const auto id = py::to_int(py::utf8(digits));
            if (!id)
                return fail(Msg::SubtitleValueInvalid, std::format("an extradata id too large to hold ({})", line));
            ids.push_back(*id);
        }
        return ids;
    }
    return std::vector<int64_t>();
}

// SubtitleEvent.from_format_line
Result<Event> event_from(const std::vector<std::string> &format, const std::vector<std::string> &values,
                         bool is_comment, const std::string &line) {
    FieldMap fields;
    std::optional<size_t> text_at;
    for (size_t i = 0; i < format.size(); i++) {
        const std::string key = py::lower_for_compare(py::strip(format[i]));
        if (key == "text") {
            text_at = i;
            break;
        }
        if (i < values.size()) fields[key] = py::strip(values[i]);
    }
    Event e;
    // the text is everything from its field on, commas and all
    if (text_at && *text_at < values.size())
        e.text = internal::join(
            std::vector<std::string>(values.begin() + static_cast<ptrdiff_t>(*text_at), values.end()), ",");
    e.start_ms = parse_ass_time(value_or(fields, "start", "0:00:00.00"));
    e.end_ms = parse_ass_time(value_or(fields, "end", "0:00:00.00"));
    if (fields.contains("extradataid") || fields.contains("extradata")) {
        const std::string held =
            fields.contains("extradataid") ? fields.at("extradataid") : value_or(fields, "extradata", "");
        auto ids = extradata_ids(held, line);
        if (!ids) return std::unexpected(ids.error());
        e.extradata_ids = std::move(*ids);
    }
    e.style = value_or(fields, "style", "Default");
#define VSG_EVENT_WHOLE(member, name)                                                                                  \
    if (const auto v = whole(fields, name, 0, line))                                                                   \
        e.member = *v;                                                                                                 \
    else                                                                                                               \
        return std::unexpected(v.error());
    VSG_EVENT_WHOLE(layer, "layer")
    e.name = fields.contains("name") ? fields.at("name") : value_or(fields, "actor", "");
    VSG_EVENT_WHOLE(margin_l, "marginl")
    VSG_EVENT_WHOLE(margin_r, "marginr")
    VSG_EVENT_WHOLE(margin_v, "marginv")
    e.effect = value_or(fields, "effect", "");
    e.is_comment = is_comment;
    return e;
}

std::vector<std::string> stripped_fields(const std::string &text) {
    std::vector<std::string> fields = internal::split(text, ',');
    for (std::string &field : fields) field = py::strip(field);
    return fields;
}

// "key: value" lines into an ordered list where a key seen again takes the new value at its old place.
void set_pair(std::vector<std::pair<std::string, std::string>> &pairs, std::string key, std::string value) {
    for (auto &pair : pairs)
        if (pair.first == key) {
            pair.second = std::move(value);
            return;
        }
    pairs.emplace_back(std::move(key), std::move(value));
}

Result<void> parse_script_info(Data &data, const std::vector<std::string> &lines) {
    static const std::string comments_key = "__comments__";
    const auto entry_of = [&](const std::string &key) -> InfoEntry * {
        for (InfoEntry &entry : data.script_info)
            if (entry.key == key) return &entry;
        return nullptr;
    };
    for (const std::string &line : lines) {
        const std::string stripped = py::strip(line);
        if (stripped.empty()) continue;
        if (stripped.starts_with(";")) {
            InfoEntry *entry = entry_of(comments_key);
            if (!entry) {
                data.script_info.push_back({comments_key, {}, {stripped}, true});
            } else if (entry->is_comments) {
                entry->comments.push_back(stripped);
            } else {
                // (a line "__comments__: x" took the comments' place; Python stops here with an AttributeError)
                return fail(Msg::SubtitleValueInvalid,
                            "[Script Info] has a key named __comments__ and comment lines after it");
            }
            continue;
        }
        const size_t colon = stripped.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = py::strip(stripped.substr(0, colon)), value = py::strip(stripped.substr(colon + 1));
        if (InfoEntry *entry = entry_of(key)) {
            entry->value = value;
            entry->comments.clear();
            entry->is_comments = false;
        } else {
            data.script_info.push_back({key, value, {}, false});
        }
    }
    return {};
}

Result<void> parse_styles(Data &data, const std::vector<std::string> &lines) {
    std::optional<std::vector<std::string>> format;
    for (const std::string &line : lines) {
        const std::string stripped = py::strip(line);
        if (stripped.empty() || stripped.starts_with(";")) continue;
        const std::string lower = py::lower_for_compare(stripped);
        if (lower.starts_with("format:")) {
            format = stripped_fields(py::strip(stripped.substr(7)));
            data.styles_format = *format;
            continue;
        }
        if (lower.starts_with("style:")) {
            if (!format) format = data.styles_format;
            auto style = style_from(*format, stripped_fields(py::strip(stripped.substr(6))), stripped);
            if (!style) return std::unexpected(style.error());
            style->original_line = stripped;
            data.set_style(std::move(*style));
        }
    }
    return {};
}

Result<void> parse_events(Data &data, const std::vector<std::string> &lines, int64_t &event_index) {
    std::optional<std::vector<std::string>> format;
    for (const std::string &line : lines) {
        const std::string stripped = py::strip(line);
        if (stripped.empty() || stripped.starts_with(";")) continue;
        const std::string lower = py::lower_for_compare(stripped);
        if (lower.starts_with("format:")) {
            format = stripped_fields(py::strip(stripped.substr(7)));
            data.events_format = *format;
            continue;
        }
        bool is_comment = false;
        std::string rest;
        if (lower.starts_with("dialogue:")) {
            rest = py::strip(stripped.substr(9));
        } else if (lower.starts_with("comment:")) {
            rest = py::strip(stripped.substr(8));
            is_comment = true;
        } else {
            continue;
        }
        if (!format) format = data.events_format;
        // The text may hold commas: the line is cut only as many times as there are fields before it.
        std::optional<size_t> text_at;
        for (size_t i = 0; i < format->size() && !text_at; i++)
            if (py::lower_for_compare(py::strip((*format)[i])) == "text") text_at = i;
        const std::vector<std::string> values =
            text_at ? internal::split(rest, ',', *text_at) : internal::split(rest, ',');
        auto event = event_from(*format, values, is_comment, stripped);
        if (!event) return std::unexpected(event.error());
        event->original_line = stripped;
        event->original_index = event_index++;
        data.events.push_back(std::move(*event));
    }
    return {};
}

// [Fonts] and [Graphics]: a name line ("fontname: x"), then that file's lines.
void parse_embedded(std::vector<Embedded> &out, const std::vector<std::string> &lines, const char *name_prefix) {
    std::string name;
    std::vector<std::string> body;
    const auto keep = [&] {
        if (!name.empty()) out.push_back({name, internal::join(body, "\n")});
    };
    for (const std::string &line : lines) {
        const std::string stripped = py::strip(line);
        if (stripped.empty()) continue;
        if (py::lower_for_compare(stripped).starts_with(name_prefix)) {
            keep();
            name = py::strip(stripped.substr(9)); // both prefixes are 9 characters long
            body.clear();
        } else {
            body.push_back(stripped);
        }
    }
    keep();
}

// ---- writing ----

// SubtitleStyle.to_format_values; empty when a number cannot be written.
std::optional<std::vector<std::string>> style_values(const Style &s, const std::vector<std::string> &format) {
    const auto n = [](double value) { return format_number(value); };
    const std::optional<std::string> fontsize = n(s.fontsize), scale_x = n(s.scale_x), scale_y = n(s.scale_y),
                                     spacing = n(s.spacing), angle = n(s.angle), outline = n(s.outline),
                                     shadow = n(s.shadow);
    // (Python works every number out before it looks at the Format line: one that cannot be written fails the file)
    if (!fontsize || !scale_x || !scale_y || !spacing || !angle || !outline || !shadow) return std::nullopt;
    const FieldMap values = {
        {"name", s.name},
        {"fontname", s.fontname},
        {"fontsize", *fontsize},
        {"primarycolour", s.primary_color},
        {"primarycolor", s.primary_color},
        {"secondarycolour", s.secondary_color},
        {"secondarycolor", s.secondary_color},
        {"outlinecolour", s.outline_color},
        {"outlinecolor", s.outline_color},
        {"backcolour", s.back_color},
        {"backcolor", s.back_color},
        {"bold", std::to_string(s.bold)},
        {"italic", std::to_string(s.italic)},
        {"underline", std::to_string(s.underline)},
        {"strikeout", std::to_string(s.strike_out)},
        {"scalex", *scale_x},
        {"scaley", *scale_y},
        {"spacing", *spacing},
        {"angle", *angle},
        {"borderstyle", std::to_string(s.border_style)},
        {"outline", *outline},
        {"shadow", *shadow},
        {"alignment", std::to_string(s.alignment)},
        {"marginl", std::to_string(s.margin_l)},
        {"marginr", std::to_string(s.margin_r)},
        {"marginv", std::to_string(s.margin_v)},
        {"encoding", std::to_string(s.encoding)},
    };
    std::vector<std::string> out;
    for (const std::string &field : format)
        out.push_back(value_or(values, py::lower_for_compare(py::strip(field)).c_str(), ""));
    return out;
}

void write_script_info(const Data &data, std::vector<std::string> &lines) {
    lines.push_back("[Script Info]");
    if (data.script_info.empty()) {
        // (a file that had no script info, like one made from an SRT)
        for (const char *line : {"; Script generated by Video-Sync-GUI", "ScriptType: v4.00+", "WrapStyle: 0",
                                 "ScaledBorderAndShadow: yes", "Collisions: Normal", ""})
            lines.push_back(line);
        return;
    }
    bool has_script_type = false, has_collisions = false;
    for (const InfoEntry &entry : data.script_info) {
        const std::string lower = py::lower_for_compare(entry.key);
        has_script_type = has_script_type || lower == "scripttype";
        has_collisions = has_collisions || lower == "collisions";
    }
    for (const InfoEntry &entry : data.script_info) {
        if (entry.key != "__comments__") {
            lines.push_back(entry.key + ": " + entry.value);
        } else if (entry.is_comments) {
            lines.insert(lines.end(), entry.comments.begin(), entry.comments.end());
        } else {
            // (a key of that very name holding text: Python walks it as it would the comments, a character a line)
            for (char32_t c : py::code_points(entry.value)) lines.push_back(py::utf8(std::u32string(1, c)));
        }
    }
    if (!has_script_type) lines.push_back("ScriptType: v4.00+");
    if (!has_collisions) lines.push_back("Collisions: Normal");
    lines.push_back("");
}

bool write_styles(const Data &data, std::vector<std::string> &lines, const std::string &section) {
    lines.push_back(section);
    lines.push_back("Format: " + internal::join(data.styles_format, ", "));
    for (const Style &style : data.styles) {
        const auto values = style_values(style, data.styles_format);
        if (!values) return false;
        lines.push_back("Style: " + internal::join(*values, ","));
    }
    lines.push_back("");
    return true;
}

// A time in milliseconds as "H:MM:SS.cc"; empty when it is not a number that can be written.
std::optional<std::string> ass_time(double ms, const std::string &mode) {
    const auto cs = internal::rounded(ms / 10, mode == "ceil"    ? internal::Rounding::Ceil
                                               : mode == "round" ? internal::Rounding::Round
                                                                 : internal::Rounding::Floor);
    if (!cs) return std::nullopt;
    const int64_t total_cs = std::max<int64_t>(*cs, 0);
    const int64_t total_seconds = total_cs / 100, total_minutes = total_seconds / 60;
    return std::format("{}:{:02d}:{:02d}.{:02d}", total_minutes / 60, total_minutes % 60, total_seconds % 60,
                       total_cs % 100);
}

// A time already rounded to a centisecond, in milliseconds, as "H:MM:SS.cc".
std::string ass_time_rounded(int64_t cs_ms) {
    const int64_t total_cs = std::max<int64_t>(cs_ms >= 0 ? cs_ms / 10 : -((-cs_ms + 9) / 10), 0);
    const int64_t total_seconds = total_cs / 100, total_minutes = total_seconds / 60;
    return std::format("{}:{:02d}:{:02d}.{:02d}", total_minutes / 60, total_minutes % 60, total_seconds % 60,
                       total_cs % 100);
}

bool write_events(const Data &data, std::vector<std::string> &lines, const std::string &mode,
                  const SurgicalBatch *surgical) {
    lines.push_back("[Events]");
    lines.push_back("Format: " + internal::join(data.events_format, ", "));
    std::vector<std::string> fields;
    for (const std::string &field : data.events_format) fields.push_back(py::lower_for_compare(py::strip(field)));
    for (size_t index = 0; index < data.events.size(); index++) {
        const Event &event = data.events[index];
        // a line rounded to stay on its frame (every line that is no comment, when there is a grid)
        const SurgicalEvent *kept = nullptr;
        if (surgical)
            if (const auto found = surgical->results.find(static_cast<int64_t>(index));
                found != surgical->results.end())
                kept = &found->second;
        std::vector<std::string> values;
        for (const std::string &field : fields) {
            if (field == "layer") {
                values.push_back(std::to_string(event.layer));
            } else if ((field == "start" || field == "end") && kept) {
                values.push_back(
                    ass_time_rounded(field == "start" ? kept->start.centisecond_ms : kept->end.centisecond_ms));
            } else if (field == "start" || field == "end") {
                const auto time = ass_time(field == "start" ? event.start_ms : event.end_ms, mode);
                if (!time) return false;
                values.push_back(*time);
            } else if (field == "style") {
                values.push_back(event.style);
            } else if (field == "name" || field == "actor") {
                values.push_back(event.name);
            } else if (field == "marginl") {
                values.push_back(std::to_string(event.margin_l));
            } else if (field == "marginr") {
                values.push_back(std::to_string(event.margin_r));
            } else if (field == "marginv") {
                values.push_back(std::to_string(event.margin_v));
            } else if (field == "effect") {
                values.push_back(event.effect);
            } else if (field == "text") {
                values.push_back(event.text);
            } else {
                values.emplace_back();
            }
        }
        lines.push_back(std::string(event.is_comment ? "Comment" : "Dialogue") + ": " + internal::join(values, ","));
    }
    lines.push_back("");
    return true;
}

void write_embedded(const std::vector<Embedded> &files, std::vector<std::string> &lines, const char *section,
                    const char *name_prefix) {
    if (files.empty()) return;
    lines.push_back(section);
    for (const Embedded &file : files) {
        lines.push_back(std::string(name_prefix) + file.name);
        for (std::string &line : internal::split(file.data, '\n')) lines.push_back(std::move(line));
    }
    lines.push_back("");
}

void write_garbage(const Data &data, std::vector<std::string> &lines) {
    if (data.aegisub_garbage.empty()) return;
    lines.push_back("[Aegisub Project Garbage]");
    for (const auto &[key, value] : data.aegisub_garbage) lines.push_back(key + ": " + value);
    lines.push_back("");
}

void write_extradata(const Data &data, std::vector<std::string> &lines) {
    if (data.aegisub_extradata.empty()) return;
    lines.push_back("[Aegisub Extradata]");
    lines.insert(lines.end(), data.aegisub_extradata.begin(), data.aegisub_extradata.end());
    lines.push_back("");
}

} // namespace

Result<Data> read_ass(std::string_view bytes, const std::string &path) {
    Data data;
    data.source_path = path;
    data.source_format = internal::suffix_lower(path) == ".ass" ? "ass" : "ssa";
    const std::vector<std::string> lines = py::splitlines(internal::text_of(bytes, data));

    std::optional<std::string> section;
    std::vector<std::string> held;
    int64_t event_index = 0;
    const auto flush = [&]() -> Result<void> {
        Result<void> done;
        if (!section) {
            data.header_lines = held; // what stands before the first section
        } else {
            if (std::find(data.section_order.begin(), data.section_order.end(), *section) == data.section_order.end())
                data.section_order.push_back(*section);
            const std::string lower = py::lower_for_compare(*section);
            if (lower == "[script info]") {
                done = parse_script_info(data, held);
            } else if (lower == "[v4+ styles]" || lower == "[v4 styles]") {
                done = parse_styles(data, held);
            } else if (lower == "[events]") {
                done = parse_events(data, held, event_index);
            } else if (lower == "[fonts]") {
                parse_embedded(data.fonts, held, "fontname:");
            } else if (lower == "[graphics]") {
                parse_embedded(data.graphics, held, "filename:");
            } else if (lower == "[aegisub project garbage]") {
                for (const std::string &line : held) {
                    const std::string stripped = py::strip(line);
                    const size_t colon = stripped.find(':');
                    if (stripped.empty() || stripped.starts_with(";") || colon == std::string::npos) continue;
                    set_pair(data.aegisub_garbage, py::strip(stripped.substr(0, colon)),
                             py::strip(stripped.substr(colon + 1)));
                }
            } else if (lower == "[aegisub extradata]") {
                for (const std::string &line : held)
                    if (std::string stripped = py::strip(line); !stripped.empty())
                        data.aegisub_extradata.push_back(std::move(stripped));
            } else {
                // a section the app does not know: kept as its lines (a second one of the same name takes the first's
                // place)
                bool replaced = false;
                for (auto &[name, lines_of] : data.custom_sections)
                    if (name == *section) {
                        lines_of = held;
                        replaced = true;
                    }
                if (!replaced) data.custom_sections.emplace_back(*section, held);
            }
        }
        held.clear();
        return done;
    };
    for (const std::string &line : lines) {
        const std::string stripped = py::strip(line);
        if (stripped.starts_with("[") && stripped.ends_with("]")) {
            if (const auto done = flush(); !done) return std::unexpected(done.error());
            section = stripped;
            continue;
        }
        held.push_back(line);
    }
    if (const auto done = flush(); !done) return std::unexpected(done.error());
    return data;
}

Result<std::string> ass_bytes(const Data &data, const std::string &rounding, const FrameGrid *grid,
                              SurgicalStats *stats) {
    const std::string mode = py::lower_for_compare(rounding.empty() ? "floor" : rounding);
    const auto cannot = [] {
        return fail(Msg::SubtitleWriteFailed, "a time or a style's number is not a number that can be written");
    };
    std::optional<SurgicalBatch> batch;
    if (grid) {
        if (!internal::times_are_finite(data.events)) return cannot();
        batch = surgical_round_batch(data.events, *grid, 10);
        if (stats) *stats = batch->stats;
    }
    const SurgicalBatch *surgical = batch ? &*batch : nullptr;
    std::vector<std::string> lines = data.header_lines;
    static const std::vector<std::string> usual = {
        "[Script Info]", "[Aegisub Project Garbage]", "[V4+ Styles]", "[Events]", "[Fonts]",
        "[Graphics]",    "[Aegisub Extradata]"};
    const std::vector<std::string> &order = data.section_order.empty() ? usual : data.section_order;
    std::vector<std::string> written;
    const auto was_written = [&](const std::string &name) {
        return std::find(written.begin(), written.end(), name) != written.end();
    };
    const auto custom = [&](const std::string &name) -> const std::vector<std::string> * {
        for (const auto &[section, section_lines] : data.custom_sections)
            if (section == name) return &section_lines;
        return nullptr;
    };

    for (const std::string &section : order) {
        const std::string lower = py::lower_for_compare(section);
        if (lower == "[script info]") {
            write_script_info(data, lines);
            written.push_back(lower);
        } else if (lower == "[v4+ styles]" || lower == "[v4 styles]") {
            if (!write_styles(data, lines, section)) return cannot();
            written.push_back("[v4+ styles]");
            written.push_back("[v4 styles]");
        } else if (lower == "[events]") {
            if (!write_events(data, lines, mode, surgical)) return cannot();
            written.push_back(lower);
        } else if (lower == "[fonts]") {
            write_embedded(data.fonts, lines, "[Fonts]", "fontname: ");
            written.push_back(lower);
        } else if (lower == "[graphics]") {
            write_embedded(data.graphics, lines, "[Graphics]", "filename: ");
            written.push_back(lower);
        } else if (lower == "[aegisub project garbage]") {
            write_garbage(data, lines);
            written.push_back(lower);
        } else if (lower == "[aegisub extradata]") {
            write_extradata(data, lines);
            written.push_back(lower);
        } else if (const std::vector<std::string> *section_lines = custom(section)) {
            lines.push_back(section);
            lines.insert(lines.end(), section_lines->begin(), section_lines->end());
            lines.push_back("");
            written.push_back(lower);
        }
    }
    // what the order did not name
    if (!was_written("[script info]") && !data.script_info.empty()) write_script_info(data, lines);
    if (!was_written("[v4+ styles]") && !was_written("[v4 styles]") && !data.styles.empty())
        if (!write_styles(data, lines, "[V4+ Styles]")) return cannot();
    if (!was_written("[events]") && !data.events.empty())
        if (!write_events(data, lines, mode, surgical)) return cannot();
    if (!was_written("[fonts]")) write_embedded(data.fonts, lines, "[Fonts]", "fontname: ");
    if (!was_written("[graphics]")) write_embedded(data.graphics, lines, "[Graphics]", "filename: ");
    if (!was_written("[aegisub project garbage]")) write_garbage(data, lines);
    if (!was_written("[aegisub extradata]")) write_extradata(data, lines);
    for (const auto &[section, section_lines] : data.custom_sections) {
        if (was_written(py::lower_for_compare(section))) continue;
        lines.push_back(section);
        lines.insert(lines.end(), section_lines.begin(), section_lines.end());
        lines.push_back("");
    }

    // UTF-8, with a mark first when the data says so; every line end becomes "\r\n". (The Python app wrote a
    // file back in the encoding it was read with; a file in an older encoding is muxed as nonsense that way,
    // because mkvmerge takes text subtitles to be UTF-8 unless it is told otherwise, and it never was.)
    std::string content = data.has_bom || data.encoding == "utf-8-sig" ? "\xEF\xBB\xBF" : "";
    for (size_t i = 0; i < lines.size(); i++) {
        if (i) content += "\r\n";
        for (char c : lines[i]) {
            if (c == '\n')
                content += "\r\n";
            else
                content += c;
        }
    }
    return content;
}

} // namespace vsg::subtitles
