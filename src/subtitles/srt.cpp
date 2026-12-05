// SRT and WebVTT files. Port of python/vsg_core/subtitles/parsers/srt_parser.py
// and writers/srt_writer.py. The Python code works with regular expressions;
// each is written out here as the scan it amounts to, with Python's meaning
// of a digit (of any script) and of whitespace.

#include <format>

#include "base/pytext.h"
#include "subtitles/files.h"
#include "subtitles/internal.h"

namespace vsg::subtitles {

namespace {

using Text = std::u32string;

// ---- the timing line ----

// `count` digits at s[i...]; their value, and i moved past them.
bool digits(const Text &s, size_t &i, size_t count, int64_t &value) {
    if (i + count > s.size()) return false;
    int64_t v = 0;
    for (size_t k = 0; k < count; k++) {
        const int d = py::decimal_digit(s[i + k]);
        if (d < 0) return false;
        v = v * 10 + d;
    }
    value = v;
    i += count;
    return true;
}

bool character(const Text &s, size_t &i, std::u32string_view any_of) {
    if (i >= s.size() || any_of.find(s[i]) == std::u32string_view::npos) return false;
    i++;
    return true;
}

// (\d{1,2}):(\d{2}):(\d{2})[<point>](\d{3}); with hours_optional, (?:(\d{1,2}):)? in front.
bool time_at(const Text &s, size_t &i, bool hours_optional, std::u32string_view point, int64_t &ms) {
    const auto rest = [&](size_t at, int64_t hours) {
        int64_t minutes = 0, seconds = 0, thousandths = 0;
        if (!digits(s, at, 2, minutes) || !character(s, at, U":") || !digits(s, at, 2, seconds) ||
            !character(s, at, point) || !digits(s, at, 3, thousandths))
            return false;
        ms = hours * 3600000 + minutes * 60000 + seconds * 1000 + thousandths;
        i = at;
        return true;
    };
    // the hours: two digits if a colon follows them, else one
    for (size_t count : {size_t{2}, size_t{1}}) {
        size_t at = i;
        int64_t hours = 0;
        if (digits(s, at, count, hours) && character(s, at, U":") && rest(at, hours)) return true;
    }
    return hours_optional && rest(i, 0);
}

// <time>\s*-->\s*<time> at the start of the line.
bool timing(const Text &line, bool vtt, int64_t &start_ms, int64_t &end_ms) {
    const std::u32string_view point = vtt ? std::u32string_view(U".") : std::u32string_view(U",.");
    size_t i = 0;
    if (!time_at(line, i, vtt, point, start_ms)) return false;
    while (i < line.size() && py::is_space(line[i])) i++;
    if (line.compare(i, 3, U"-->") != 0) return false;
    i += 3;
    while (i < line.size() && py::is_space(line[i])) i++;
    return time_at(line, i, vtt, point, end_ms);
}

// re.split(r"\n\s*\n", text): cut at every run of whitespace that begins
// with a line end and holds another, up to the last line end in it.
std::vector<Text> blocks_of(const Text &s) {
    std::vector<Text> blocks;
    size_t from = 0;
    for (size_t i = 0; i < s.size();) {
        if (s[i] != U'\n') {
            i++;
            continue;
        }
        size_t last = 0;
        bool found = false;
        for (size_t k = i + 1; k < s.size() && py::is_space(s[k]); k++)
            if (s[k] == U'\n') {
                last = k;
                found = true;
            }
        if (!found) {
            i++;
            continue;
        }
        blocks.push_back(s.substr(from, i - from));
        from = i = last + 1;
    }
    blocks.push_back(s.substr(from));
    return blocks;
}

std::vector<Text> lines_of(const Text &block) {
    std::vector<Text> lines;
    size_t from = 0;
    while (true) {
        const size_t at = block.find(U'\n', from);
        lines.push_back(block.substr(from, at == Text::npos ? Text::npos : at - from));
        if (at == Text::npos) return lines;
        from = at + 1;
    }
}

Text stripped(const Text &s) {
    size_t begin = 0, end = s.size();
    while (begin < end && py::is_space(s[begin])) begin++;
    while (end > begin && py::is_space(s[end - 1])) end--;
    return s.substr(begin, end - begin);
}

Text joined(const std::vector<Text> &lines, size_t from) {
    Text out;
    for (size_t i = from; i < lines.size(); i++) {
        if (i > from) out += U'\n';
        out += lines[i];
    }
    return out;
}

// ---- tags ----

// Whether c is the letter `letter` (lower case, ASCII) under Python's
// re.IGNORECASE: either case of it, and for "i" also the dotted capital and
// the dotless small one, which Python folds onto it.
bool same_letter(char32_t c, char32_t letter) {
    if (c == letter || c == letter - 32) return true;
    return letter == U'i' && (c == 0x130 || c == 0x131);
}

// Whether `word` (lower case ASCII letters; other characters as they are) stands at s[i...], whatever the case.
bool word_at(const Text &s, size_t i, std::u32string_view word) {
    if (i + word.size() > s.size()) return false;
    for (size_t k = 0; k < word.size(); k++) {
        const char32_t w = word[k];
        const bool letter = w >= U'a' && w <= U'z';
        if (letter ? !same_letter(s[i + k], w) : s[i + k] != w) return false;
    }
    return true;
}

// re.sub(word, with, text, flags=re.IGNORECASE) for a pattern that is plain text.
Text replace_word(const Text &s, std::u32string_view word, std::u32string_view with, bool any_case = true) {
    Text out;
    for (size_t i = 0; i < s.size();) {
        const bool here = any_case ? word_at(s, i, word) : s.compare(i, word.size(), word) == 0;
        if (here) {
            out += with;
            i += word.size();
        } else {
            out += s[i++];
        }
    }
    return out;
}

// <font\s+color=["']?([^"'>\s]+)["']?\s*> at s[i...]: the colour's text and where the tag ends.
bool font_colour_at(const Text &s, size_t i, Text &colour, size_t &end) {
    if (!word_at(s, i, U"<font")) return false;
    size_t at = i + 5;
    const size_t after_font = at;
    while (at < s.size() && py::is_space(s[at])) at++;
    if (at == after_font || !word_at(s, at, U"color=")) return false;
    at += 6;
    const auto quote = [&] {
        if (at < s.size() && (s[at] == U'"' || s[at] == U'\'')) at++;
    };
    quote();
    const size_t begin = at;
    while (at < s.size() && s[at] != U'"' && s[at] != U'\'' && s[at] != U'>' && !py::is_space(s[at])) at++;
    if (at == begin) return false;
    colour = s.substr(begin, at - begin);
    quote();
    while (at < s.size() && py::is_space(s[at])) at++;
    if (at >= s.size() || s[at] != U'>') return false;
    end = at + 1;
    return true;
}

Text srt_to_ass(Text text) {
    text = replace_word(text, U"<b>", U"{\\b1}");
    text = replace_word(text, U"</b>", U"{\\b0}");
    text = replace_word(text, U"<i>", U"{\\i1}");
    text = replace_word(text, U"</i>", U"{\\i0}");
    text = replace_word(text, U"<u>", U"{\\u1}");
    text = replace_word(text, U"</u>", U"{\\u0}");

    // <font color="#RRGGBB"> becomes a colour override, any other colour nothing.
    // (The Python code writes the override with two backslashes, "{\\c&H...&}": kept.)
    Text out;
    for (size_t i = 0; i < text.size();) {
        Text colour;
        size_t end = 0;
        if (!font_colour_at(text, i, colour, end)) {
            out += text[i++];
            continue;
        }
        if (colour.starts_with(U"#") && colour.size() == 7)
            out += U"{\\\\c&H" + colour.substr(5, 2) + colour.substr(3, 2) + colour.substr(1, 2) + U"&}";
        i = end;
    }
    text = replace_word(out, U"</font>", U"{\\c}");

    // every other tag goes: "<", at least one character that is not ">", ">"
    out.clear();
    for (size_t i = 0; i < text.size();) {
        if (text[i] == U'<') {
            const size_t close = text.find(U'>', i + 1);
            if (close != Text::npos && close > i + 1) {
                i = close + 1;
                continue;
            }
        }
        out += text[i++];
    }
    return replace_word(out, U"\n", U"\\N", false);
}

// re.sub("<" + letter + "[^>]*>", "", text)
Text drop_open_tag(const Text &s, char32_t letter) {
    Text out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == U'<' && i + 1 < s.size() && s[i + 1] == letter) {
            const size_t close = s.find(U'>', i + 2);
            if (close != Text::npos) {
                i = close + 1;
                continue;
            }
        }
        out += s[i++];
    }
    return out;
}

Text vtt_to_ass(Text text) {
    text = srt_to_ass(std::move(text));
    text = drop_open_tag(text, U'c');
    text = replace_word(text, U"</c>", U"", false);
    text = drop_open_tag(text, U'v');
    return replace_word(text, U"</v>", U"", false);
}

Result<Data> read(std::string_view bytes, const std::string &path, bool vtt) {
    Data data;
    data.source_path = path;
    data.source_format = vtt ? "vtt" : "srt";
    Text content = py::code_points(internal::text_of(bytes, data));
    Style plain;
    plain.name = "Default";
    data.styles.push_back(plain); // a style for the lines, should they be written as ASS

    if (vtt) {
        // past the first line that begins "WEBVTT", when there is one
        const std::vector<Text> all = lines_of(content);
        size_t from = 0;
        for (size_t i = 0; i < all.size(); i++)
            if (py::upper_ascii(py::utf8(stripped(all[i]))).starts_with("WEBVTT")) {
                from = i + 1;
                break;
            }
        content = joined(all, from);
    }
    const std::vector<Text> blocks = blocks_of(stripped(content));
    for (size_t block_index = 0; block_index < blocks.size(); block_index++) {
        const std::vector<Text> lines = lines_of(stripped(blocks[block_index]));
        int64_t start_ms = 0, end_ms = 0;
        size_t timing_line = 0;
        std::optional<int64_t> srt_index;
        if (vtt) {
            // the first line of the block that is a timing line
            bool found_line = false;
            for (size_t i = 0; i < lines.size() && !found_line; i++)
                if (timing(stripped(lines[i]), true, start_ms, end_ms)) {
                    timing_line = i;
                    found_line = true;
                }
            if (!found_line) continue;
        } else {
            if (lines.size() < 2) continue;
            // a first line of digits is the subtitle's number
            const std::string first = py::utf8(stripped(lines[0]));
            if (py::is_digit_text(first)) {
                srt_index = py::to_int(first);
                // (digits int() does not read, like a superscript two: Python stops with a ValueError)
                if (!srt_index)
                    return fail(Msg::SubtitleValueInvalid,
                                std::format("'{}' is not a subtitle number ({})", first, path));
                timing_line = 1;
            }
            if (!timing(stripped(lines[timing_line]), false, start_ms, end_ms)) continue;
        }
        Event event;
        event.start_ms = static_cast<double>(start_ms);
        event.end_ms = static_cast<double>(end_ms);
        const Text text = joined(lines, timing_line + 1);
        event.text = py::utf8(vtt ? vtt_to_ass(text) : srt_to_ass(text));
        event.style = "Default";
        event.srt_index = srt_index;
        event.original_index = static_cast<int64_t>(block_index);
        data.events.push_back(std::move(event));
    }
    return data;
}

// A time in milliseconds as "HH:MM:SS,mmm"; empty when it is not a number that can be written.
std::optional<std::string> srt_time(double ms, const std::string &mode) {
    const auto whole = internal::rounded(ms, mode == "ceil"    ? internal::Rounding::Ceil
                                             : mode == "floor" ? internal::Rounding::Floor
                                                               : internal::Rounding::Round);
    if (!whole) return std::nullopt;
    const int64_t total_ms = std::max<int64_t>(*whole, 0);
    const int64_t total_seconds = total_ms / 1000, total_minutes = total_seconds / 60;
    return std::format("{:02d}:{:02d}:{:02d},{:03d}", total_minutes / 60, total_minutes % 60, total_seconds % 60,
                       total_ms % 1000);
}

} // namespace

Result<Data> read_srt(std::string_view bytes, const std::string &path) {
    return read(bytes, path, false);
}
Result<Data> read_vtt(std::string_view bytes, const std::string &path) {
    return read(bytes, path, true);
}

std::string srt_text_to_ass(const std::string &text) {
    return py::utf8(srt_to_ass(py::code_points(text)));
}
std::string vtt_text_to_ass(const std::string &text) {
    return py::utf8(vtt_to_ass(py::code_points(text)));
}

std::string ass_text_to_srt(const std::string &text) {
    Text s = py::code_points(text);
    s = replace_word(s, U"\\N", U"\n", false);
    s = replace_word(s, U"\\n", U"\n", false);
    s = replace_word(s, U"{\\b1}", U"<b>", false);
    s = replace_word(s, U"{\\b0}", U"</b>", false);
    s = replace_word(s, U"{\\i1}", U"<i>", false);
    s = replace_word(s, U"{\\i0}", U"</i>", false);
    s = replace_word(s, U"{\\u1}", U"<u>", false);
    s = replace_word(s, U"{\\u0}", U"</u>", false);
    // every other override block goes: "{" up to the next "}"
    Text out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == U'{') {
            const size_t close = s.find(U'}', i + 1);
            if (close != Text::npos) {
                i = close + 1;
                continue;
            }
        }
        out += s[i++];
    }
    return py::utf8(out);
}

Result<std::string> srt_bytes(const Data &data, const std::string &rounding, const FrameGrid *grid,
                              SurgicalStats *stats) {
    const std::string mode = py::lower_for_compare(rounding.empty() ? "round" : rounding);
    std::optional<SurgicalBatch> surgical;
    if (grid) {
        if (!internal::times_are_finite(data.events))
            return fail(Msg::SubtitleWriteFailed, "a time is not a number that can be written");
        surgical = surgical_round_batch(data.events, *grid, 1);
        if (stats) *stats = surgical->stats;
    }
    // a time already rounded to the millisecond
    const auto rounded_time = [](int64_t ms) {
        const int64_t total_ms = std::max<int64_t>(ms, 0);
        const int64_t total_seconds = total_ms / 1000, total_minutes = total_seconds / 60;
        return std::format("{:02d}:{:02d}:{:02d},{:03d}", total_minutes / 60, total_minutes % 60, total_seconds % 60,
                           total_ms % 1000);
    };
    std::string content;
    int64_t number = 0;
    for (size_t index = 0; index < data.events.size(); index++) {
        const Event &event = data.events[index];
        if (event.is_comment) continue;
        number++;
        std::optional<std::string> start, end;
        if (surgical) {
            const SurgicalEvent &kept = surgical->results.at(static_cast<int64_t>(index));
            start = rounded_time(kept.start.rounded_ms);
            end = rounded_time(kept.end.rounded_ms);
        } else {
            start = srt_time(event.start_ms, mode);
            end = srt_time(event.end_ms, mode);
        }
        if (!start || !end) return fail(Msg::SubtitleWriteFailed, "a time is not a number that can be written");
        // (each of the four lines ends with "\n" but the last of the file, which is an empty line)
        if (number > 1) content += "\n";
        content += std::to_string(event.srt_index ? *event.srt_index : number) + "\n" + *start + " --> " + *end + "\n" +
                   ass_text_to_srt(event.text) + "\n";
    }
    return (data.has_bom ? "\xEF\xBB\xBF" : "") + content;
}

} // namespace vsg::subtitles
