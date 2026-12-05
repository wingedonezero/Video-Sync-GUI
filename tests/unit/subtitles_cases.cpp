// `vsg-unit subtitles <cases.json>`: runs src/subtitles on the cases of
// tests/data/subtitles.json and prints what each gave, one JSON value per
// line. tests/test_subtitles.py compares that with what the Python app gave.
//
// A case is a file (its name and bytes), changes made to it once read, and
// what is asked of the result: everything it holds, the files it writes.

#include <bit>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "subtitles/data.h"
#include "subtitles/detect.h"
#include "subtitles/files.h"

namespace {

using nlohmann::json;
using namespace vsg::subtitles;

std::string unhex(const std::string &hex) {
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    return out;
}

std::string hexed(const std::string &text) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (unsigned char c : text) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

// A float as the reference holds it: its 8 bytes in hex, or "nan".
std::string bits(double x) {
    if (x != x) return "nan";
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(x)));
    return text;
}
double from_bits(const json &v) {
    const std::string text = v.get<std::string>();
    return text == "nan" ? std::nan("") : std::bit_cast<double>(std::stoull(text, nullptr, 16));
}

json optional_text(const std::optional<std::string> &v) {
    return v ? json(*v) : json(nullptr);
}
json optional_number(const std::optional<int64_t> &v) {
    return v ? json(*v) : json(nullptr);
}

// Everything a Data holds, but where it was read from.
json dump(const Data &d) {
    json info = json::array();
    for (const InfoEntry &e : d.script_info)
        info.push_back(e.is_comments ? json::array({e.key, e.comments}) : json::array({e.key, e.value}));
    json styles = json::array();
    for (const Style &s : d.styles)
        styles.push_back({s.name,
                          s.fontname,
                          bits(s.fontsize),
                          s.primary_color,
                          s.secondary_color,
                          s.outline_color,
                          s.back_color,
                          s.bold,
                          s.italic,
                          s.underline,
                          s.strike_out,
                          bits(s.scale_x),
                          bits(s.scale_y),
                          bits(s.spacing),
                          bits(s.angle),
                          s.border_style,
                          bits(s.outline),
                          bits(s.shadow),
                          s.alignment,
                          s.margin_l,
                          s.margin_r,
                          s.margin_v,
                          s.encoding,
                          optional_text(s.original_line)});
    json events = json::array();
    for (const Event &e : d.events)
        events.push_back({bits(e.start_ms), bits(e.end_ms), e.text, e.style, e.layer, e.name, e.margin_l, e.margin_r,
                          e.margin_v, e.effect, e.is_comment, e.extradata_ids, optional_number(e.original_index),
                          optional_number(e.srt_index), optional_text(e.original_line)});
    const auto embedded = [](const std::vector<Embedded> &files) {
        json out = json::array();
        for (const Embedded &f : files) out.push_back({f.name, f.data});
        return out;
    };
    json custom = json::array();
    for (const auto &[name, lines] : d.custom_sections) custom.push_back({name, lines});
    return {{"encoding", d.encoding},
            {"has_bom", d.has_bom},
            {"source_format", d.source_format},
            {"header_lines", d.header_lines},
            {"section_order", d.section_order},
            {"script_info", info},
            {"styles_format", d.styles_format},
            {"styles", styles},
            {"events_format", d.events_format},
            {"events", events},
            {"fonts", embedded(d.fonts)},
            {"graphics", embedded(d.graphics)},
            {"garbage", d.aegisub_garbage},
            {"extradata", d.aegisub_extradata},
            {"custom", custom}};
}

// One change, as tests/reference/gen_subtitles.py lists them; what it returns, if anything.
json change(Data &d, const json &edit) {
    const std::string what = edit[0];
    if (what == "times") {
        Event &e = d.events.at(edit[1].get<size_t>());
        e.start_ms = from_bits(edit[2]);
        e.end_ms = from_bits(edit[3]);
    } else if (what == "shift") {
        d.shift_timing(from_bits(edit[1]));
    } else if (what == "sort") {
        d.sort_events_by_time();
    } else if (what == "remove") {
        return d.remove_events(edit[1].get<std::vector<int64_t>>());
    } else if (what == "remove_style") {
        return d.remove_events_by_style(edit[1].get<std::string>());
    } else if (what == "dedupe") {
        return d.remove_overlapping_events();
    } else if (what == "style_number") {
        for (Style &s : d.styles) {
            if (s.name != edit[1].get<std::string>()) continue;
            const std::string field = edit[2];
            (field == "fontsize"  ? s.fontsize
             : field == "scale_x" ? s.scale_x
             : field == "scale_y" ? s.scale_y
             : field == "spacing" ? s.spacing
             : field == "angle"   ? s.angle
             : field == "outline" ? s.outline
                                  : s.shadow) = from_bits(edit[3]);
        }
    } else if (what == "encoding") {
        d.encoding = edit[1].get<std::string>();
        d.has_bom = edit[2].get<bool>();
    } else if (what == "text") {
        d.events.at(edit[1].get<size_t>()).text = edit[2].get<std::string>();
    } else if (what == "srt_index") {
        d.events.at(edit[1].get<size_t>()).srt_index =
            edit[2].is_null() ? std::optional<int64_t>() : edit[2].get<int64_t>();
    } else if (what == "comment") {
        d.events.at(edit[1].get<size_t>()).is_comment = edit[2].get<bool>();
    } else if (what == "order") {
        d.section_order = edit[1].get<std::vector<std::string>>();
    } else if (what == "custom") {
        d.custom_sections.emplace_back(edit[1].get<std::string>(), edit[2].get<std::vector<std::string>>());
    } else if (what == "clear_info") {
        d.script_info.clear();
    } else if (what == "format") {
        (edit[1].get<std::string>() == "events" ? d.events_format : d.styles_format) =
            edit[2].get<std::vector<std::string>>();
    }
    return nullptr;
}

json written(const vsg::Result<std::string> &bytes) {
    return bytes ? json(hexed(*bytes)) : json{{"fails", true}};
}

json run(const json &c) {
    const std::string op = c["op"];
    if (op == "srt_to_ass") return hexed(srt_text_to_ass(unhex(c["in"])));
    if (op == "vtt_to_ass") return hexed(vtt_text_to_ass(unhex(c["in"])));
    if (op == "ass_to_srt") return hexed(ass_text_to_srt(unhex(c["in"])));
    if (op == "ass_time") return bits(parse_ass_time(unhex(c["in"])));
    if (op == "detect") {
        const DecodedFile file = decode_file(unhex(c["in"]));
        return {{"encoding", file.encoding}, {"found_by", found_by_name(file.found_by)},
                {"mark", file.had_mark},     {"replaced", file.replaced},
                {"detector", file.detector}, {"text", hexed(file.text)}};
    }

    // op "file": read, change, and answer what "ask" lists
    const std::string name = c["name"], bytes = unhex(c["bytes"]);
    vsg::Result<Data> read = name.ends_with(".srt")   ? read_srt(bytes, name)
                             : name.ends_with(".vtt") ? read_vtt(bytes, name)
                                                      : read_ass(bytes, name);
    if (!read) return {{"fails", true}};
    Data &data = *read;
    // (what the file was in: not part of what the Python app reads, checked on its own)
    json out = {{"read", dump(data)},
                {"source",
                 {data.source_encoding, data.source_found_by, data.source_had_mark, data.source_replaced,
                  data.source_detector}}};
    if (c.contains("edits")) {
        json returned = json::array();
        for (const json &edit : c["edits"]) returned.push_back(change(data, edit));
        out["returned"] = returned;
        out["after"] = dump(data);
    }
    for (const json &ask : c["ask"]) {
        const std::string what = ask[0];
        if (what == "ass") {
            out["ass:" + ask[1].get<std::string>()] = written(ass_bytes(data, ask[1].get<std::string>()));
        } else if (what == "srt") {
            out["srt:" + ask[1].get<std::string>()] = written(srt_bytes(data, ask[1].get<std::string>()));
        } else if (what == "counts") {
            out["counts"] = data.style_counts();
        } else if (what == "range") {
            const auto range = data.timing_range();
            out["range"] = {bits(range.first), bits(range.second)};
        } else if (what == "validate") {
            out["validate"] = data.validate();
        }
    }
    return out;
}

} // namespace

int run_subtitles_cases(const char *path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
    for (const json &c : data["cases"]) std::printf("%s\n", run(c).dump(-1, ' ', true).c_str());
    return 0;
}
