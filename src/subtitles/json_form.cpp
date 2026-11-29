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

    // a list of whole numbers, and names with a count each
    void wholes(const std::vector<int64_t> &numbers) {
        open('[');
        for (const int64_t n : numbers) item(), whole(n);
        close(']');
    }
    void counts(const std::vector<std::pair<std::string, int64_t>> &named) {
        open('{');
        for (const auto &[name, count] : named) key(name), whole(count);
        close('}');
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

    if (data.ocr_metadata) {
        const OcrMetadata &m = *data.ocr_metadata;
        w.key("ocr_metadata");
        w.open('{');
        w.key("engine"), w.text(m.engine);
        w.key("language"), w.text(m.language);
        w.key("source_format"), w.text(m.source_format);
        w.key("source_file"), w.text(m.source_file);
        w.key("source_resolution"), w.wholes(m.source_resolution);
        w.key("master_palette");
        w.open('[');
        for (const std::vector<int64_t> &colour : m.master_palette) w.item(), w.wholes(colour);
        w.close(']');
        w.key("statistics");
        w.open('{');
        w.key("total_subtitles"), w.whole(m.total_subtitles);
        w.key("successful"), w.whole(m.successful);
        w.key("failed"), w.whole(m.failed);
        w.key("average_confidence"), w.number(m.average_confidence);
        w.key("min_confidence"), w.number(m.min_confidence);
        w.key("max_confidence"), w.number(m.max_confidence);
        w.key("total_fixes_applied"), w.whole(m.total_fixes_applied);
        w.key("positioned_subtitles"), w.whole(m.positioned_subtitles);
        w.close('}');
        w.key("fixes_by_type"), w.counts(m.fixes_by_type);
        w.key("unknown_words");
        w.open('[');
        for (const OcrUnknownWord &word : m.unknown_words) {
            w.item();
            w.open('{');
            w.key("word"), w.text(word.word);
            w.key("first_seen_index"), w.whole(word.first_seen_index);
            w.key("occurrences"), w.whole(word.occurrences);
            w.close('}');
        }
        w.close(']');
        w.key("pixel_verification"), w.counts(m.pixel_verification);
        w.close('}');
    }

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
        if (e.ocr) {
            const OcrRecord &o = *e.ocr;
            w.key("ocr");
            w.open('{');
            w.key("index"), w.whole(o.index);
            w.key("image"), w.text(o.image);
            w.key("confidence"), w.number(o.confidence);
            w.key("raw_text"), w.text(o.raw_text);
            w.key("fixes_applied"), w.counts(o.fixes_applied);
            w.key("unknown_words");
            w.open('[');
            for (const std::string &word : o.unknown_words) w.item(), w.text(word);
            w.close(']');
            w.key("position");
            w.open('{');
            w.key("x"), w.whole(o.x);
            w.key("y"), w.whole(o.y);
            w.key("width"), w.whole(o.width);
            w.key("height"), w.whole(o.height);
            w.close('}');
            w.key("frame_size"), w.wholes(std::vector<int64_t>{o.frame_width, o.frame_height});
            w.key("is_forced"), w.truth(o.is_forced);
            w.key("subtitle_colors");
            w.open('[');
            for (const std::vector<int64_t> &colour : o.subtitle_colors) w.item(), w.wholes(colour);
            w.close(']');
            w.key("dominant_color"), w.wholes(o.dominant_color);
            w.close('}');
        }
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
