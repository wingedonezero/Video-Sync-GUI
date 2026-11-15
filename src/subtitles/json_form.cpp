#include "subtitles/json_form.h"

#include <cerrno>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>

#include "base/pytext.h"

namespace vsg::subtitles {

namespace {

// A JSON text built the way Python's json.dump(indent=2, ensure_ascii=False) lays it out.
class Writer {
  public:
    std::string out;

    void null() { out += "null"; }
    void truth(bool b) { out += b ? "true" : "false"; }
    void whole(int64_t n) { out += std::to_string(n); }
    void number(double x) { out += std::isnan(x) ? "NaN" : std::isinf(x) ? (x > 0 ? "Infinity" : "-Infinity") : py::repr_float(x); }
    void text(std::string_view s) {
        out += '"';
        for (const char c : s) {
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20)
                    out += std::format("\\u{:04x}", static_cast<unsigned>(c));
                else
                    out += c;
            }
        }
        out += '"';
    }

    // { ... } and [ ... ]: an item to a line, two spaces deeper; nothing inside is "{}" or "[]"
    void open(char bracket) {
        out += bracket;
        levels_.push_back(0);
    }
    void close(char bracket) {
        const bool any = levels_.back() > 0;
        levels_.pop_back();
        if (any) {
            out += '\n';
            out.append(2 * levels_.size(), ' ');
        }
        out += bracket;
    }
    void item() {
        out += levels_.back()++ ? ",\n" : "\n";
        out.append(2 * levels_.size(), ' ');
    }
    void key(std::string_view name) {
        item();
        text(name);
        out += ": ";
    }

    void value(const Value &v) {
        if (std::holds_alternative<std::nullptr_t>(v)) return null();
        if (const bool *b = std::get_if<bool>(&v)) return truth(*b);
        if (const int64_t *i = std::get_if<int64_t>(&v)) return whole(*i);
        if (const double *d = std::get_if<double>(&v)) return number(*d);
        if (const std::string *s = std::get_if<std::string>(&v)) return text(*s);
        if (const ValueList *list = std::get_if<ValueList>(&v)) {
            open('[');
            for (const Value &entry : *list) {
                item();
                value(entry);
            }
            return close(']');
        }
        fields(std::get<Fields>(v));
    }
    void fields(const Fields &named) {
        open('{');
        for (const auto &[name, entry] : named) {
            key(name);
            value(entry);
        }
        close('}');
    }

  private:
    std::vector<int> levels_; // how many items each open bracket holds so far
};

} // namespace

std::string json_text(const Data &data) {
    Writer w;
    w.open('{');
    w.key("version");
    w.text("1.0");
    w.key("source_path");
    if (data.source_path.empty())
        w.null();
    else
        w.text(py::path_str(data.source_path));
    w.key("source_format");
    w.text(data.source_format);
    w.key("encoding");
    w.text(data.encoding);

    w.key("script_info");
    w.open('{');
    for (const InfoEntry &entry : data.script_info) {
        if (entry.is_comments) {
            w.key("__comments__");
            w.open('[');
            for (const std::string &line : entry.comments) {
                w.item();
                w.text(line);
            }
            w.close(']');
        } else {
            w.key(entry.key);
            w.text(entry.value);
        }
    }
    w.close('}');

    w.key("styles");
    w.open('{');
    for (const Style &s : data.styles) {
        w.key(s.name);
        w.open('{');
        const auto text = [&](const char *name, const std::string &v) { w.key(name), w.text(v); };
        const auto number = [&](const char *name, double v) { w.key(name), w.number(v); };
        const auto whole = [&](const char *name, int64_t v) { w.key(name), w.whole(v); };
        text("name", s.name);
        text("fontname", s.fontname);
        number("fontsize", s.fontsize);
        text("primary_color", s.primary_color);
        text("secondary_color", s.secondary_color);
        text("outline_color", s.outline_color);
        text("back_color", s.back_color);
        whole("bold", s.bold);
        whole("italic", s.italic);
        whole("underline", s.underline);
        whole("strike_out", s.strike_out);
        number("scale_x", s.scale_x);
        number("scale_y", s.scale_y);
        number("spacing", s.spacing);
        number("angle", s.angle);
        whole("border_style", s.border_style);
        number("outline", s.outline);
        number("shadow", s.shadow);
        whole("alignment", s.alignment);
        whole("margin_l", s.margin_l);
        whole("margin_r", s.margin_r);
        whole("margin_v", s.margin_v);
        whole("encoding", s.encoding);
        w.close('}');
    }
    w.close('}');

    w.key("events");
    w.open('[');
    for (const Event &e : data.events) {
        w.item();
        w.open('{');
        w.key("index");
        e.original_index ? w.whole(*e.original_index) : w.null();
        w.key("start_ms"), w.number(e.start_ms);
        w.key("end_ms"), w.number(e.end_ms);
        w.key("duration_ms"), w.number(e.end_ms - e.start_ms);
        w.key("text"), w.text(e.text);
        w.key("style"), w.text(e.style);
        w.key("layer"), w.whole(e.layer);
        w.key("name"), w.text(e.name);
        w.key("margin_l"), w.whole(e.margin_l);
        w.key("margin_r"), w.whole(e.margin_r);
        w.key("margin_v"), w.whole(e.margin_v);
        w.key("effect"), w.text(e.effect);
        w.key("is_comment"), w.truth(e.is_comment);
        if (e.sync) {
            w.key("sync");
            w.open('{');
            w.key("original_start_ms"), w.number(e.sync->original_start_ms);
            w.key("original_end_ms"), w.number(e.sync->original_end_ms);
            w.key("start_adjustment_ms"), w.number(e.sync->start_adjustment_ms);
            w.key("end_adjustment_ms"), w.number(e.sync->end_adjustment_ms);
            w.key("snapped_to_frame"), w.truth(e.sync->snapped_to_frame);
            if (e.sync->target_frame_start) w.key("target_frame_start"), w.whole(*e.sync->target_frame_start);
            if (e.sync->target_frame_end) w.key("target_frame_end"), w.whole(*e.sync->target_frame_end);
            w.close('}');
        }
        if (e.stepping) {
            w.key("stepping");
            w.open('{');
            w.key("original_start_ms"), w.number(e.stepping->original_start_ms);
            w.key("original_end_ms"), w.number(e.stepping->original_end_ms);
            w.key("segment_index");
            e.stepping->segment_index ? w.whole(*e.stepping->segment_index) : w.null();
            w.key("adjustment_ms"), w.number(e.stepping->adjustment_ms);
            w.close('}');
        }
        if (!e.extradata_ids.empty()) {
            w.key("extradata_ids");
            w.open('[');
            for (const int64_t id : e.extradata_ids) {
                w.item();
                w.whole(id);
            }
            w.close(']');
        }
        if (e.srt_index) w.key("srt_index"), w.whole(*e.srt_index);
        w.close('}');
    }
    w.close(']');

    w.key("operations");
    w.open('[');
    for (const OperationRecord &op : data.operations) {
        w.item();
        w.open('{');
        w.key("operation"), w.text(op.operation);
        w.key("timestamp"), w.text(op.timestamp);
        w.key("parameters"), w.fields(op.parameters);
        w.key("events_affected"), w.whole(op.events_affected);
        w.key("styles_affected"), w.whole(op.styles_affected);
        w.key("summary"), w.text(op.summary);
        w.close('}');
    }
    w.close(']');

    w.key("event_count"), w.whole(static_cast<int64_t>(data.events.size()));
    w.key("style_count"), w.whole(static_cast<int64_t>(data.styles.size()));
    w.close('}');
    return w.out;
}

Result<void> save_json(const Data &data, const std::string &path) {
    const std::string text = json_text(data);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    if (!out) return fail(Msg::SubtitleWriteFailed, std::format("cannot write {}: {}", path, std::strerror(errno)));
    return {};
}

} // namespace vsg::subtitles
