#include "subtitles/style_ops.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <numeric>
#include <set>

#include "base/pytext.h"

namespace vsg::subtitles {

namespace {

using Text = std::u32string;

std::string now_text() {
    const auto local = std::chrono::current_zone()->to_local(
        std::chrono::floor<std::chrono::microseconds>(std::chrono::system_clock::now()));
    return std::format("{:%Y-%m-%dT%H:%M:%S}", local);
}

// ---- exact fractions (Python's Fraction, for the sizes met here) ----

using Whole = __int128;

Whole gcd(Whole a, Whole b) {
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b) {
        const Whole t = a % b;
        a = b;
        b = t;
    }
    return a ? a : 1;
}

struct Frac {
    Whole n = 0;
    Whole d = 1;
    Frac() = default;
    Frac(Whole num, Whole den = 1) : n(num), d(den) {
        if (d < 0) {
            n = -n;
            d = -d;
        }
        const Whole g = gcd(n, d);
        n /= g;
        d /= g;
    }
    friend Frac operator+(const Frac &a, const Frac &b) { return {a.n * b.d + b.n * a.d, a.d * b.d}; }
    friend Frac operator-(const Frac &a, const Frac &b) { return {a.n * b.d - b.n * a.d, a.d * b.d}; }
    friend Frac operator*(const Frac &a, const Frac &b) { return {a.n * b.n, a.d * b.d}; }
    friend Frac operator/(const Frac &a, const Frac &b) { return {a.n * b.d, a.d * b.n}; }
    friend bool operator<(const Frac &a, const Frac &b) { return a.n * b.d < b.n * a.d; }
    friend bool operator==(const Frac &a, const Frac &b) { return a.n == b.n && a.d == b.d; }
    // float(fraction): the nearest double
    double value() const { return py::int_true_divide(n, static_cast<int64_t>(d)); }
    // round(fraction): the nearest whole number, a half to the even one
    int64_t rounded() const {
        Whole q = n / d, r = n % d;
        if (r < 0) {
            q -= 1;
            r += d;
        }
        const Whole twice = 2 * r;
        if (twice > d || (twice == d && (q % 2 != 0))) q += 1;
        return static_cast<int64_t>(q);
    }
};

// ---- numbers as text ----

// f"{x:.3f}".rstrip("0").rstrip(".")
std::string trimmed(double x) {
    std::string text = std::format("{:.3f}", x);
    while (!text.empty() && text.back() == '0') text.pop_back();
    while (!text.empty() && text.back() == '.') text.pop_back();
    return text;
}

Text u32(std::string_view text) {
    return py::code_points(text);
}

bool is_ascii_letter(char32_t c) {
    return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z');
}
bool is_digit(char32_t c) {
    return py::decimal_digit(c) >= 0;
}

// str.strip() of a piece of text
Text stripped(const Text &text) {
    return u32(py::strip(py::utf8(text)));
}

Text lowered(const Text &text) {
    Text out = text;
    for (char32_t &c : out)
        if (c >= U'A' && c <= U'Z') c += 32;
    return out;
}

std::vector<Text> split(const Text &text, char32_t at) {
    std::vector<Text> parts(1);
    for (const char32_t c : text) {
        if (c == at)
            parts.emplace_back();
        else
            parts.back() += c;
    }
    return parts;
}

Text joined(const std::vector<Text> &parts, char32_t with) {
    Text out;
    for (size_t i = 0; i < parts.size(); i++) {
        if (i) out += with;
        out += parts[i];
    }
    return out;
}

// A number scaled, an offset added, written cleanly; a text that is no number stays as it is.
Text scale_value(const Text &value, double factor, double offset = 0) {
    const std::optional<double> number = py::to_float(py::utf8(value));
    return number ? u32(trimmed(*number * factor + offset)) : value;
}

// Aegisub's transform_drawing: the numbers alternate x and y, anything that is no number starts again at x.
Text scale_drawing_text(const Text &drawing, double scale_x, double scale_y, double offset_x, double offset_y) {
    Text out;
    bool is_x = true;
    size_t i = 0;
    while (i < drawing.size()) {
        const bool space = py::is_space(drawing[i]);
        size_t end = i;
        while (end < drawing.size() && py::is_space(drawing[end]) == space) end++;
        const Text token = drawing.substr(i, end - i);
        i = end;
        if (space) {
            out += token;
            continue;
        }
        const std::optional<double> value = py::to_float(py::utf8(token));
        if (!value) {
            out += token;
            is_x = true;
            continue;
        }
        out += u32(trimmed(is_x ? *value * scale_x + offset_x : *value * scale_y + offset_y));
        is_x = !is_x;
    }
    return out;
}

// The arguments of a tag written with parentheses, scaled by what the tag is.
Text scale_tag(const Text &name, const Text &args, const RescaleGeometry &g) {
    if (args.empty()) return args;
    const std::string tag = py::utf8(lowered(name));
    std::vector<Text> parts = split(args, U',');
    for (Text &part : parts) part = stripped(part);
    const bool clip = tag == "clip" || tag == "iclip";
    // A vector clip, \clip(<drawing>) or \clip(<scale>, <drawing>): its
    // coordinates are script pixels, so they are scaled and take the border.
    if (clip && parts.size() <= 2 && std::any_of(parts.back().begin(), parts.back().end(), is_ascii_letter)) {
        parts.back() = scale_drawing_text(parts.back(), g.scale_x, g.scale_y, g.offset_x, g.offset_y);
        return joined(parts, U',');
    }
    const std::optional<double> size = g.size_factor(tag);
    for (size_t i = 0; i < parts.size(); i++) {
        if (size) {
            parts[i] = scale_value(parts[i], *size);
        } else if (((tag == "pos" || tag == "org") && i < 2) || (clip && i < 4) || (tag == "move" && i < 4)) {
            // x and y in turn: \pos and \org (x, y), \clip (x1, y1, x2, y2), \move (x1, y1, x2, y2, then times)
            parts[i] = i % 2 == 0 ? scale_value(parts[i], g.scale_x, g.offset_x)
                                  : scale_value(parts[i], g.scale_y, g.offset_y);
        }
        // everything else (times, percentages) stays
    }
    return joined(parts, U',');
}

// Every tag of a stretch of a block that holds no \t(: "\name(args)", "\name<number>", or "\name" alone.
Text simple_tags(const Text &content, const RescaleGeometry &g) {
    Text out;
    size_t i = 0;
    while (i < content.size()) {
        if (content[i] != U'\\' || i + 1 >= content.size() || !is_ascii_letter(content[i + 1])) {
            out += content[i++];
            continue;
        }
        size_t at = i + 1;
        while (at < content.size() && is_ascii_letter(content[at])) at++;
        const Text name = content.substr(i + 1, at - i - 1);
        const std::string tag = py::utf8(lowered(name));
        if (at < content.size() && content[at] == U'(') {
            // up to the closing parenthesis; one that is missing ends at the block's end, as libass reads it
            size_t close = at + 1;
            while (close < content.size() && content[close] != U')') close++;
            const bool closed = close < content.size();
            out += U'\\';
            out += name;
            out += U'(';
            out += scale_tag(name, content.substr(at + 1, close - at - 1), g);
            if (closed) out += U')';
            i = closed ? close + 1 : close;
            continue;
        }
        // a number right after the name: -?digits(.digits)?
        size_t end = at;
        if (end < content.size() && content[end] == U'-') end++;
        const size_t digits = end;
        while (end < content.size() && is_digit(content[end])) end++;
        if (end == digits) { // no number: the tag alone
            out += content.substr(i, at - i);
            i = at;
            continue;
        }
        if (end + 1 < content.size() && content[end] == U'.' && is_digit(content[end + 1])) {
            end++;
            while (end < content.size() && is_digit(content[end])) end++;
        }
        const Text value = content.substr(at, end - at);
        const std::optional<double> size = g.size_factor(tag);
        out += U'\\';
        out += name;
        // (\fs-N is a step relative to the style's size, not a size)
        if (size && !(tag == "fs" && value.front() == U'-'))
            out += scale_value(value, *size);
        else if (tag == "fscx" && g.text_x != 1.0)
            out += scale_value(value, g.text_x);
        else
            out += value;
        i = end;
    }
    return out;
}

// One {...} block's content: \t( ... ) taken apart with its parentheses matched, the tags inside it done the same way.
Text override_block(const Text &content, const RescaleGeometry &g) {
    Text out;
    size_t last_end = 0, i = 0;
    while (i < content.size()) {
        if (!(content[i] == U'\\' && i + 2 < content.size() && content[i + 1] == U't' && content[i + 2] == U'(')) {
            i++;
            continue;
        }
        if (i > last_end) out += simple_tags(content.substr(last_end, i - last_end), g);
        // the matching closing parenthesis
        size_t close = std::u32string::npos;
        int depth = 1;
        for (size_t pos = i + 3; pos < content.size(); pos++) {
            if (content[pos] == U'(') {
                depth++;
            } else if (content[pos] == U')' && --depth == 0) {
                close = pos;
                break;
            }
        }
        const bool closed = close != std::u32string::npos;
        const size_t end = closed ? close : content.size();
        const Text inside = content.substr(i + 3, end - i - 3);
        // what stands before the first backslash is the times and the acceleration
        const size_t slash = inside.find(U'\\');
        out += U"\\t(";
        if (slash == std::u32string::npos) {
            out += inside;
        } else {
            Text timing = inside.substr(0, slash);
            while (!timing.empty() && (timing.back() == U',' || timing.back() == U' ')) timing.pop_back();
            if (!timing.empty()) {
                out += timing;
                out += U',';
            }
            out += override_block(inside.substr(slash), g);
        }
        if (closed) out += U')';
        i = end + 1;
        last_end = i;
    }
    if (last_end < content.size()) out += simple_tags(content.substr(last_end), g);
    return out;
}

Text scale_text(const Text &text, const RescaleGeometry &g) {
    Text out;
    int64_t drawing_mode = 0;
    size_t i = 0;
    const auto run = [&](const Text &segment) {
        out += drawing_mode > 0 ? scale_drawing_text(segment, g.scale_x / g.text_x, g.scale_y, 0.0, 0.0) : segment;
    };
    while (i < text.size()) {
        const size_t open = text.find(U'{', i);
        const size_t close = open == std::u32string::npos ? open : text.find(U'}', open);
        if (close == std::u32string::npos) break;
        if (open > i) run(text.substr(i, open - i));
        const Text inside = text.substr(open + 1, close - open - 1);
        out += U'{';
        out += override_block(inside, g);
        out += U'}';
        // \p<N> turns drawing mode on (N above 0) or off; the last one in the block counts
        for (size_t at = 0; at + 2 < inside.size() + 1; at++) {
            if (inside[at] != U'\\' || at + 2 > inside.size() || inside[at + 1] != U'p') continue;
            size_t end = at + 2;
            int64_t mode = 0;
            while (end < inside.size() && is_digit(inside[end])) {
                mode = std::min<int64_t>(mode * 10 + py::decimal_digit(inside[end]), 1'000'000'000);
                end++;
            }
            if (end == at + 2) continue;
            drawing_mode = mode;
            at = end - 1;
        }
        i = close + 1;
    }
    if (i < text.size()) run(text.substr(i));
    return out;
}

bool finite_size(Size size) {
    return size.first > 0 && size.second > 0;
}

// int(text) of a [Script Info] value; nothing when the key is not there gives the default.
std::optional<int64_t> info_int(const Data &data, const std::string &key, bool &bad) {
    const std::string *value = data.info(key);
    if (!value) return 0;
    const std::optional<int64_t> number = py::to_int(*value);
    if (!number) bad = true;
    return number;
}

// str() of a value, as Python prints it in a message
std::string shown(const Value &value) {
    if (std::holds_alternative<std::nullptr_t>(value)) return "None";
    if (const bool *b = std::get_if<bool>(&value)) return *b ? "True" : "False";
    if (const int64_t *i = std::get_if<int64_t>(&value)) return std::to_string(*i);
    if (const double *d = std::get_if<double>(&value)) return py::repr_float(*d);
    if (const std::string *s = std::get_if<std::string>(&value)) return *s;
    return "[...]";
}

// Common names of a style's fields to the fields' own names.
std::string style_field(const std::string &name) {
    static const std::pair<const char *, const char *> known[] = {
        {"font", "fontname"},
        {"font_name", "fontname"},
        {"size", "fontsize"},
        {"font_size", "fontsize"},
        {"primarycolor", "primary_color"},
        {"secondarycolor", "secondary_color"},
        {"outlinecolor", "outline_color"},
        {"backcolor", "back_color"},
        {"color", "primary_color"},
        {"colour", "primary_color"},
        {"primary", "primary_color"},
        {"secondary", "secondary_color"},
        {"outline_colour", "outline_color"},
        {"back_colour", "back_color"},
        {"strikeout", "strike_out"},
        {"border", "border_style"},
        {"align", "alignment"},
        {"marginl", "margin_l"},
        {"marginr", "margin_r"},
        {"marginv", "margin_v"},
        {"scalex", "scale_x"},
        {"scaley", "scale_y"},
    };
    std::string lower = py::lower_ascii(name);
    for (const auto &[from, to] : known)
        if (lower == from) return to;
    std::replace(lower.begin(), lower.end(), '-', '_');
    return lower;
}

struct StyleFields {
    std::vector<std::pair<const char *, std::string Style::*>> texts{{"name", &Style::name},
                                                                     {"fontname", &Style::fontname},
                                                                     {"primary_color", &Style::primary_color},
                                                                     {"secondary_color", &Style::secondary_color},
                                                                     {"outline_color", &Style::outline_color},
                                                                     {"back_color", &Style::back_color}};
    std::vector<std::pair<const char *, double Style::*>> numbers{
        {"fontsize", &Style::fontsize}, {"scale_x", &Style::scale_x}, {"scale_y", &Style::scale_y},
        {"spacing", &Style::spacing},   {"angle", &Style::angle},     {"outline", &Style::outline},
        {"shadow", &Style::shadow}};
    std::vector<std::pair<const char *, int64_t Style::*>> wholes{{"bold", &Style::bold},
                                                                  {"italic", &Style::italic},
                                                                  {"underline", &Style::underline},
                                                                  {"strike_out", &Style::strike_out},
                                                                  {"border_style", &Style::border_style},
                                                                  {"alignment", &Style::alignment},
                                                                  {"margin_l", &Style::margin_l},
                                                                  {"margin_r", &Style::margin_r},
                                                                  {"margin_v", &Style::margin_v},
                                                                  {"encoding", &Style::encoding}};
};

} // namespace

// ---- geometry ----

std::optional<double> RescaleGeometry::size_factor(std::string_view tag) const {
    const double vx = video_x ? *video_x : scale_x, vy = video_y ? *video_y : scale_y;
    if (tag == "blur" || tag == "be") return vy;
    if (tag == "bord" || tag == "ybord" || tag == "shad" || tag == "yshad") return scaled_borders ? scale_y : vy;
    if (tag == "xbord" || tag == "xshad") return scaled_borders ? scale_x : vx;
    if (tag == "fs" || tag == "fsp" || tag == "pbo") return scale_y;
    return std::nullopt;
}

bool RescaleGeometry::is_identity() const {
    return scale_x == 1.0 && scale_y == 1.0 && offset_x == 0.0 && offset_y == 0.0 && text_x == 1.0 &&
           (!video_x || *video_x == 1.0) && (!video_y || *video_y == 1.0);
}

RescaleGeometry rescale_geometry(Size play_res, Size target, std::optional<Ratio> source_dar, Ratio target_sar,
                                 std::optional<Size> layout_res, std::optional<Size> source_size, bool scaled_borders) {
    const Whole px = play_res.first, py_ = play_res.second, tw = target.first, th = target.second;
    const Frac play_ar(px, py_);
    const Frac src_dar = source_dar ? Frac(source_dar->num, source_dar->den) : play_ar;
    const Frac sar(target_sar.num, target_sar.den);
    const Frac tgt_dar = Frac(tw, th) * sar;
    // how wide one unit of the script's x is shown, in units of its y
    const Frac unit_aspect = src_dar / play_ar;
    const Frac glyph_aspect = layout_res ? src_dar / Frac(layout_res->first, layout_res->second) : unit_aspect;

    Frac border_x, border_y;
    if (src_dar < tgt_dar) // the target is wider: bars left and right
        border_x = Frac(py_) * (tgt_dar - src_dar) / (Frac(2) * unit_aspect);
    else if (tgt_dar < src_dar) // the target is taller: bars above and below
        border_y = (Frac(px) * unit_aspect / tgt_dar - Frac(py_)) / Frac(2);

    const Frac scale_x = Frac(tw) / (Frac(px) + Frac(2) * border_x);
    const Frac scale_y = Frac(th) / (Frac(py_) + Frac(2) * border_y);

    const Whole unit_h = (layout_res ? *layout_res : source_size ? *source_size : play_res).second;
    const Frac layout_y = Frac(unit_h) * (Frac(py_) + Frac(2) * border_y) / Frac(py_);
    const Frac layout_x = layout_y * Frac(tw, th);
    const Size target_layout{layout_x.rounded(), layout_y.rounded()};

    RescaleGeometry g;
    g.scale_x = scale_x.value();
    g.scale_y = scale_y.value();
    g.offset_x = (border_x * scale_x).value();
    g.offset_y = (border_y * scale_y).value();
    g.text_x = (glyph_aspect / sar).value();
    g.video_x = (Frac(target_layout.first) / layout_x).value();
    g.video_y = (Frac(target_layout.second) / layout_y).value();
    g.scaled_borders = scaled_borders;
    g.layout_res = target_layout;
    return g;
}

std::string scale_override_tags(const std::string &text, const RescaleGeometry &geometry) {
    return py::utf8(scale_text(u32(text), geometry));
}

std::string scale_drawing(const std::string &drawing, double scale_x, double scale_y, double offset_x,
                          double offset_y) {
    return py::utf8(scale_drawing_text(u32(drawing), scale_x, scale_y, offset_x, offset_y));
}

std::string scale_effect(const std::string &effect, const RescaleGeometry &g) {
    std::vector<Text> parts = split(u32(effect), U';');
    const std::string name = py::lower_for_compare(py::strip(py::utf8(parts[0])));
    // a position or a size: times the factor, plus the border, rounded
    const auto number = [&](size_t i, double factor, double offset = 0.0) {
        if (i >= parts.size()) return;
        if (const std::optional<int64_t> value = py::to_int(py::utf8(parts[i])))
            parts[i] = u32(std::to_string(py::round_half_even(static_cast<double>(*value) * factor + offset)));
    };
    // a delay is milliseconds per pixel: it shrinks as pixels do, and stays at least 1
    const auto delay = [&](size_t i, double factor) {
        if (i >= parts.size()) return;
        if (const std::optional<int64_t> value = py::to_int(py::utf8(parts[i])))
            parts[i] = u32(
                *value ? std::to_string(std::max<int64_t>(py::round_half_even(static_cast<double>(*value) / factor), 1))
                       : "0");
    };
    if (name == "scroll up" || name == "scroll down") {
        number(1, g.scale_y, g.offset_y);
        number(2, g.scale_y, g.offset_y);
        delay(3, g.scale_y);
        number(4, g.scale_y);
    } else if (name == "banner") {
        delay(1, g.scale_x);
        number(3, g.scale_x);
    }
    return py::utf8(joined(parts, U';'));
}

// ---- rescale ----

Result<OperationResult> apply_rescale(Data &data, Size target, std::vector<std::string> &log,
                                      std::optional<Ratio> source_dar, Ratio target_sar,
                                      std::optional<Size> source_size) {
    OperationResult result;
    result.success = true;
    result.operation = "rescale";
    const auto [target_x, target_y] = target;
    bool bad = false;
    const std::optional<int64_t> current_x = info_int(data, "PlayResX", bad),
                                 current_y = bad ? std::nullopt : info_int(data, "PlayResY", bad);
    if (bad) return fail(Msg::SubtitleValueInvalid, "PlayResX or PlayResY of the script is not a whole number");
    const std::string target_text = std::format("{}x{}", target_x, target_y);

    if (*current_x == 0 || *current_y == 0) {
        // no resolution in the script: it only gets one
        data.set_info("PlayResX", std::to_string(target_x));
        data.set_info("PlayResY", std::to_string(target_y));
        result.summary = std::format("Set resolution to {}", target_text);
        data.operations.push_back({"rescale", now_text(), {{"target", target_text}}, 0, 0, result.summary});
        log.push_back(std::format("[Rescale] Set resolution to {}", target_text));
        return result;
    }
    if (*current_x < 0 || *current_y < 0 || !finite_size(target) || target_sar.num <= 0 || target_sar.den <= 0 ||
        (source_dar && (source_dar->num <= 0 || source_dar->den <= 0)))
        return fail(Msg::SubtitleValueInvalid, "a size or an aspect of the rescale is not above 0");

    // the script's LayoutRes, when both are whole numbers above 0
    std::optional<Size> layout_res;
    {
        bool none = false;
        const std::optional<int64_t> lx = info_int(data, "LayoutResX", none),
                                     ly = none ? std::nullopt : info_int(data, "LayoutResY", none);
        if (!none && *lx > 0 && *ly > 0) layout_res = Size{*lx, *ly};
    }
    // ScaledBorderAndShadow: borders in script pixels (yes) or in the video's; missing is no, as in libass
    const std::string *scaled = data.info("ScaledBorderAndShadow");
    const std::string scaled_text = py::lower_for_compare(py::strip(scaled ? *scaled : "no"));
    const bool scaled_borders = scaled_text == "yes" || scaled_text == "1" || scaled_text == "true";

    const RescaleGeometry g = rescale_geometry({*current_x, *current_y}, target, source_dar, target_sar, layout_res,
                                               source_size, scaled_borders);
    const bool anamorphic_target = target_sar.num != target_sar.den;
    const Size new_layout = g.layout_res ? *g.layout_res : target;
    // LayoutRes is written when the script had one, when the target's pixels
    // are not square (libass then takes the glyphs' shape from it, not from
    // each player's own setting), or when it differs from the target's size.
    const bool write_layout = layout_res || anamorphic_target || new_layout != target;

    if (g.is_identity() && new_layout == (layout_res ? *layout_res : target)) {
        log.push_back(std::format("[Rescale] Already at target resolution {}", target_text));
        result.summary = "Already at target resolution";
        return result;
    }

    // one line: what the two pictures are and what is done
    {
        const Frac sar(target_sar.num, target_sar.den);
        const std::string source = source_dar ? [&] {
            const Frac dar(source_dar->num, source_dar->den);
            return std::format("picture {}:{}", static_cast<int64_t>(dar.n), static_cast<int64_t>(dar.d));
        }()
                                              : std::string("no source video, PlayRes taken as square pixels");
        const std::string shown_as = anamorphic_target
                                         ? std::format("shown {}x{}", (Frac(target_x) * sar).rounded(), target_y)
                                         : std::string("square pixels");
        std::string what = std::format("x {:.4f}, y {:.4f}", g.scale_x, g.scale_y);
        if (g.offset_x != 0)
            what += std::format(", side bars {:.1f} px", g.offset_x);
        else if (g.offset_y != 0)
            what += std::format(", top/bottom bars {:.1f} px", g.offset_y);
        else
            what += ", same picture shape, no bars";
        if (g.text_x != 1.0) what += std::format(", text width x{:.4f}", g.text_x);
        if (write_layout) what += std::format(", LayoutRes {}x{}", new_layout.first, new_layout.second);
        log.push_back(std::format("[Rescale] {}x{} ({}) -> {} ({}): {}", *current_x, *current_y, source, target_text,
                                  shown_as, what));
    }

    // int(x + 0.5), as the Python app rounds margins
    const auto margin = [](int64_t value, double scale, double offset) {
        return static_cast<int64_t>(static_cast<double>(value) * scale + offset + 0.5);
    };
    // (a factor of 0 counts as none, as Python's "or" has it)
    const auto or_y = [&](std::optional<double> factor) { return factor && *factor != 0 ? *factor : g.scale_y; };
    int64_t styles_affected = 0, events_affected = 0;
    for (Style &style : data.styles) {
        // Glyph sizes follow the vertical factor. Kept with decimals: Aegisub
        // rounds to whole sizes, which shows (35 becomes 52.5, then 53).
        style.fontsize = py::round_digits(style.fontsize * g.scale_y, 3);
        style.outline *= or_y(g.size_factor("bord"));
        style.shadow *= or_y(g.size_factor("shad"));
        style.spacing *= g.scale_y; // (drawn in glyph space, so the vertical factor too)
        if (g.text_x != 1.0) style.scale_x *= g.text_x;
        // margins are distances from the frame's edge: the border goes in first
        style.margin_l = margin(style.margin_l, g.scale_x, g.offset_x);
        style.margin_r = margin(style.margin_r, g.scale_x, g.offset_x);
        style.margin_v = margin(style.margin_v, g.scale_y, g.offset_y);
        styles_affected++;
    }
    for (Event &event : data.events) {
        // Karaoke template and code lines are a generator's source, never
        // shown: left as written, as Aegisub leaves them.
        if (event.is_comment) {
            const std::string effect = py::lower_for_compare(event.effect);
            if (effect.starts_with("template") || effect.starts_with("code")) continue;
        }
        // a margin of 0 means "the style's": only set ones move
        if (event.margin_l != 0) event.margin_l = margin(event.margin_l, g.scale_x, g.offset_x);
        if (event.margin_r != 0) event.margin_r = margin(event.margin_r, g.scale_x, g.offset_x);
        if (event.margin_v != 0) event.margin_v = margin(event.margin_v, g.scale_y, g.offset_y);
        if (!event.effect.empty()) event.effect = scale_effect(event.effect, g);
        if (event.text.find('{') != std::string::npos) {
            event.text = scale_override_tags(event.text, g);
            events_affected++;
        }
    }
    data.set_info("PlayResX", std::to_string(target_x));
    data.set_info("PlayResY", std::to_string(target_y));
    if (write_layout) {
        data.set_info("LayoutResX", std::to_string(new_layout.first));
        data.set_info("LayoutResY", std::to_string(new_layout.second));
    }

    result.summary = std::format("Rescaled from {}x{} to {}", *current_x, *current_y, target_text);
    result.styles_affected = styles_affected;
    result.events_affected = events_affected;
    result.details = {{"scale_x", g.scale_x},
                      {"scale_y", g.scale_y},
                      {"offset_x", g.offset_x},
                      {"offset_y", g.offset_y},
                      {"text_x", g.text_x}};
    Fields parameters = {{"from", std::format("{}x{}", *current_x, *current_y)}, {"to", target_text}};
    parameters.insert(parameters.end(), result.details.begin(), result.details.end());
    data.operations.push_back(
        {"rescale", now_text(), std::move(parameters), events_affected, styles_affected, result.summary});
    log.push_back(std::format("[Rescale] Successfully rescaled to {}", target_text));
    return result;
}

// ---- style values ----

OperationResult apply_style_patch(Data &data, const std::vector<StylePatch> &patches, std::vector<std::string> &log) {
    OperationResult result;
    result.success = true;
    result.operation = "style_patch";
    if (patches.empty()) {
        result.summary = "No patches provided";
        return result;
    }
    static const StyleFields fields;
    ValueList changes;
    Fields patched;
    int64_t styles_affected = 0;
    for (const auto &[style_name, attributes] : patches) {
        ValueList names;
        for (const auto &[attr, value] : attributes) names.emplace_back(attr);
        patched.emplace_back(style_name, std::move(names));
        const auto found =
            std::find_if(data.styles.begin(), data.styles.end(), [&](const Style &s) { return s.name == style_name; });
        if (found == data.styles.end()) {
            log.push_back(std::format("[StylePatch] WARNING: Style '{}' not found", style_name));
            continue;
        }
        Style &style = *found;
        for (const auto &[attr, given] : attributes) {
            const std::string field = style_field(attr);
            const auto changed = [&](const std::string &before, const std::string &after) {
                changes.emplace_back(std::format("{}.{}: {} -> {}", style_name, field, before, after));
            };
            const auto refused = [&] {
                log.push_back(std::format(
                    "[StylePatch] WARNING: The value given for '{}' of style '{}' is not of that field's kind", attr,
                    style_name));
            };
            bool known = false;
            for (const auto &[name, member] : fields.texts) {
                if (field != name) continue;
                known = true;
                if (!std::holds_alternative<std::string>(given)) {
                    refused();
                    break;
                }
                // a colour as the style editor has it becomes ASS's
                std::string text = std::get<std::string>(given);
                const bool colour = field.ends_with("_color");
                if (colour && text.starts_with("#")) {
                    const std::optional<std::string> ass = qt_color_to_ass(text);
                    if (!ass) {
                        refused();
                        break;
                    }
                    text = *ass;
                }
                changed(style.*member, text);
                style.*member = text;
            }
            for (const auto &[name, member] : fields.numbers) {
                if (field != name) continue;
                known = true;
                const double *number = std::get_if<double>(&given);
                const int64_t *whole = std::get_if<int64_t>(&given);
                if (!number && !whole) {
                    refused();
                    break;
                }
                changed(py::repr_float(style.*member), shown(given));
                style.*member = number ? *number : static_cast<double>(*whole);
            }
            for (const auto &[name, member] : fields.wholes) {
                if (field != name) continue;
                known = true;
                // a truth value for bold, italic, underline and strike-out is -1 or 0, as ASS writes them
                const bool flag = field == "bold" || field == "italic" || field == "underline" || field == "strike_out";
                const int64_t *whole = std::get_if<int64_t>(&given);
                const bool *truth = flag ? std::get_if<bool>(&given) : nullptr;
                if (!whole && !truth) {
                    refused();
                    break;
                }
                const int64_t converted = whole ? *whole : *truth ? -1 : 0;
                changed(std::to_string(style.*member), std::to_string(converted));
                style.*member = converted;
            }
            if (!known)
                log.push_back(
                    std::format("[StylePatch] WARNING: Unknown attribute '{}' for style '{}'", attr, style_name));
        }
        styles_affected++;
    }
    result.styles_affected = styles_affected;
    result.summary = std::format("Patched {} style(s)", styles_affected);
    data.operations.push_back(
        {"style_patch", now_text(), {{"patches", std::move(patched)}}, 0, styles_affected, result.summary});
    log.push_back(std::format("[StylePatch] Applied {} change(s) to {} style(s)", changes.size(), styles_affected));
    result.details = {{"changes", std::move(changes)}};
    return result;
}

OperationResult apply_font_replacement(Data &data, const std::vector<std::pair<std::string, std::string>> &replacements,
                                       std::vector<std::string> &log) {
    OperationResult result;
    result.success = true;
    result.operation = "font_replacement";
    if (replacements.empty()) {
        result.summary = "No replacements provided";
        return result;
    }
    ValueList changes;
    int64_t styles_affected = 0;
    for (Style &style : data.styles) {
        // (a name given twice: the later one counts, as in a dictionary)
        const auto found = std::find_if(replacements.rbegin(), replacements.rend(),
                                        [&](const auto &r) { return r.first == style.fontname; });
        if (found == replacements.rend()) continue;
        changes.emplace_back(std::format("{}: {} -> {}", style.name, style.fontname, found->second));
        style.fontname = found->second;
        styles_affected++;
    }
    Fields given;
    for (const auto &[from, to] : replacements) {
        const auto seen = std::find_if(given.begin(), given.end(), [&](const auto &g) { return g.first == from; });
        if (seen == given.end())
            given.emplace_back(from, to);
        else
            seen->second = to;
    }
    result.styles_affected = styles_affected;
    result.summary = std::format("Replaced fonts in {} style(s)", styles_affected);
    data.operations.push_back(
        {"font_replacement", now_text(), {{"replacements", std::move(given)}}, 0, styles_affected, result.summary});
    log.push_back(std::format("[FontReplacement] Replaced {} font(s)", styles_affected));
    result.details = {{"changes", std::move(changes)}};
    return result;
}

OperationResult apply_font_replacement_by_style(Data &data,
                                                const std::vector<std::pair<std::string, std::string>> &by_style,
                                                std::vector<std::string> &log) {
    OperationResult result;
    result.success = true;
    result.operation = "font_replacement";
    if (by_style.empty()) {
        result.summary = "No replacements provided";
        return result;
    }
    ValueList changes;
    int64_t styles_affected = 0;
    for (Style &style : data.styles) {
        // (a style named twice: the later one counts, as in a dictionary)
        const auto found =
            std::find_if(by_style.rbegin(), by_style.rend(), [&](const auto &r) { return r.first == style.name; });
        if (found == by_style.rend() || found->second.empty() || found->second == style.fontname) continue;
        changes.emplace_back(std::format("{}: {} -> {}", style.name, style.fontname, found->second));
        style.fontname = found->second;
        styles_affected++;
    }
    Fields given;
    for (const auto &[name, font] : by_style) {
        const auto seen = std::find_if(given.begin(), given.end(), [&](const auto &g) { return g.first == name; });
        if (seen == given.end())
            given.emplace_back(name, font);
        else
            seen->second = font;
    }
    result.styles_affected = styles_affected;
    result.summary = std::format("Replaced fonts in {} style(s)", styles_affected);
    data.operations.push_back(
        {"font_replacement", now_text(), {{"replacements", std::move(given)}}, 0, styles_affected, result.summary});
    log.push_back(std::format("[FontReplacement] Replaced {} font(s)", styles_affected));
    result.details = {{"changes", std::move(changes)}};
    return result;
}

OperationResult apply_size_multiplier(Data &data, double multiplier, std::vector<std::string> &log) {
    OperationResult result;
    result.success = true;
    result.operation = "size_multiplier";
    if (std::fabs(multiplier - 1.0) < 1e-6) {
        result.summary = "Multiplier is 1.0, no changes";
        return result;
    }
    if (!(multiplier >= 0.1 && multiplier <= 10.0)) {
        result.success = false;
        result.error = std::format("Multiplier {} out of range (0.1-10.0)", py::repr_float(multiplier));
        return result;
    }
    ValueList changes;
    int64_t styles_affected = 0;
    for (Style &style : data.styles) {
        const double before = style.fontsize;
        style.fontsize = before * multiplier;
        changes.emplace_back(std::format("{}: {} -> {:.1f}", style.name, py::repr_float(before), style.fontsize));
        styles_affected++;
    }
    result.styles_affected = styles_affected;
    result.summary = std::format("Scaled {} style(s) by {}x", styles_affected, py::repr_float(multiplier));
    data.operations.push_back(
        {"size_multiplier", now_text(), {{"multiplier", multiplier}}, 0, styles_affected, result.summary});
    log.push_back(
        std::format("[SizeMultiplier] Scaled {} style(s) by {}x", styles_affected, py::repr_float(multiplier)));
    result.details = {{"changes", std::move(changes)}};
    return result;
}

OperationResult apply_style_filter(Data &data, const std::vector<std::string> &styles, const std::string &mode,
                                   const std::vector<int64_t> &forced_include,
                                   const std::vector<int64_t> &forced_exclude, std::vector<std::string> &log) {
    OperationResult result;
    result.success = true;
    result.operation = "style_filter";
    const std::set<int64_t> always_in(forced_include.begin(), forced_include.end()),
        always_out(forced_exclude.begin(), forced_exclude.end());
    if (styles.empty() && always_in.empty() && always_out.empty()) {
        result.summary = "No styles specified for filtering";
        return result;
    }
    const std::set<std::string> wanted(styles.begin(), styles.end());
    const int64_t original_count = static_cast<int64_t>(data.events.size());
    std::set<std::string> found;
    for (const Event &event : data.events)
        if (wanted.contains(event.style)) found.insert(event.style);
    const bool include = mode == "include";
    std::vector<Event> kept;
    for (size_t i = 0; i < data.events.size(); i++) {
        const int64_t index = static_cast<int64_t>(i);
        if (always_out.contains(index)) continue;
        if (always_in.contains(index) || wanted.contains(data.events[i].style) == include)
            kept.push_back(std::move(data.events[i]));
    }
    data.events = std::move(kept);
    const int64_t filtered_count = static_cast<int64_t>(data.events.size()), removed = original_count - filtered_count;
    const std::string done = include ? "Included" : "Excluded";
    log.push_back(
        std::format("[StyleFilter] {} {} style(s), removed {}/{} events", done, found.size(), removed, original_count));
    ValueList found_list, missing_list, given_list, in_list, out_list;
    std::string found_text, missing_text;
    for (const std::string &name : found) {
        found_list.emplace_back(name);
        found_text += (found_text.empty() ? "" : ", ") + name;
    }
    for (const std::string &name : wanted)
        if (!found.contains(name)) {
            missing_list.emplace_back(name);
            missing_text += (missing_text.empty() ? "" : ", ") + name;
        }
    if (!missing_list.empty())
        log.push_back(std::format("[StyleFilter] WARNING: Styles not found in file: {}", missing_text));
    for (const std::string &name : styles) given_list.emplace_back(name);
    for (const int64_t index : always_in) in_list.emplace_back(index);
    for (const int64_t index : always_out) out_list.emplace_back(index);
    result.events_affected = removed;
    result.summary =
        std::format("{} styles: {}, removed {} events", done, found_text.empty() ? "none" : found_text, removed);
    data.operations.push_back({"style_filter",
                               now_text(),
                               {{"styles", std::move(given_list)},
                                {"mode", mode},
                                {"forced_include", std::move(in_list)},
                                {"forced_exclude", std::move(out_list)}},
                               removed,
                               0,
                               result.summary});
    result.details = {{"original_count", original_count},
                      {"filtered_count", filtered_count},
                      {"removed_count", removed},
                      {"styles_found", std::move(found_list)},
                      {"styles_missing", std::move(missing_list)}};
    return result;
}

// ---- colours ----

namespace {

// int(text, 16) of two characters: spaces around it, a sign, hex digits. Nothing when it is no number.
std::optional<int64_t> hex_pair(std::string_view text) {
    const auto blank = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r') || (c >= '\x1c' && c <= '\x1f'); };
    while (!text.empty() && blank(text.front())) text.remove_prefix(1);
    while (!text.empty() && blank(text.back())) text.remove_suffix(1);
    bool negative = false;
    if (!text.empty() && (text.front() == '+' || text.front() == '-')) {
        negative = text.front() == '-';
        text.remove_prefix(1);
    }
    if (text.empty()) return std::nullopt;
    int64_t value = 0;
    for (const char c : text) {
        const int digit = c >= '0' && c <= '9'   ? c - '0'
                          : c >= 'A' && c <= 'F' ? c - 'A' + 10
                          : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                                 : -1;
        if (digit < 0) return std::nullopt;
        value = value * 16 + digit;
    }
    return negative ? -value : value;
}

// The colour without its prefix, in capitals, filled with zeros on the left to eight characters (after a sign, as
// str.zfill does).
std::optional<std::string> eight(std::string_view color, std::string_view prefix) {
    for (const char c : color)
        if (static_cast<unsigned char>(c) >= 0x80)
            return std::nullopt; // (only plain ASCII is matched to the Python app)
    while (!color.empty() && prefix.find(color.front()) != std::string_view::npos) color.remove_prefix(1);
    std::string text = py::upper_ascii(color);
    if (text.size() < 8) {
        const bool sign = !text.empty() && (text.front() == '+' || text.front() == '-');
        text.insert(sign ? 1 : 0, 8 - text.size(), '0');
    }
    return text;
}

// f"{n:02X}"
std::string hex2(int64_t n) {
    return n < 0 ? std::format("-{:X}", -n) : std::format("{:02X}", n);
}

} // namespace

std::optional<std::string> qt_color_to_ass(std::string_view qt_color) {
    const std::optional<std::string> color = eight(qt_color, "#");
    const std::optional<int64_t> alpha = color ? hex_pair(std::string_view(*color).substr(0, 2)) : std::nullopt;
    if (!alpha) return std::nullopt;
    // AARRGGBB to AABBGGRR, the alpha turned over (ASS: 0 is opaque)
    return "&H" + hex2(255 - *alpha) + color->substr(6, 2) + color->substr(4, 2) + color->substr(2, 2);
}

std::optional<std::string> ass_color_to_qt(std::string_view ass_color) {
    const std::optional<std::string> color = eight(ass_color, "&Hh");
    const std::optional<int64_t> alpha = color ? hex_pair(std::string_view(*color).substr(0, 2)) : std::nullopt;
    if (!alpha) return std::nullopt;
    return "#" + hex2(255 - *alpha) + color->substr(6, 2) + color->substr(4, 2) + color->substr(2, 2);
}

} // namespace vsg::subtitles
