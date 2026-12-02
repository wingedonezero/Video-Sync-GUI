// `vsg-unit ocr-reading <cases.json>`: runs src/ocr/reading.h on the tracks of
// tests/data/ocr_reading.json (pictures made of rectangles, the model's
// answers as written there) and prints what each track gave, one JSON object
// per line. tests/test_ocr_reading.py compares that with what the Python
// app's pipeline gave. A float is printed as its 8 bytes in hex.
//
// `vsg-unit ocr-output <cases.json>`: runs src/ocr/output.h on the cases of
// tests/data/ocr_output.json (results into a track) and prints each track's
// JSON form and ASS file. tests/test_ocr_output.py compares those with the
// Python app's.

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include <json.hpp>

#include "base/pytext.h"
#include "ocr/output.h"
#include "ocr/reading.h"
#include "ocr_stand_ins.h"
#include "subtitles/files.h"
#include "subtitles/json_form.h"
#include "values.h"

namespace {

using nlohmann::json;
using namespace vsg::ocr;
using unit::float_bits;
using vsg::subtitles::RgbaImage;

} // namespace

namespace unit {

RgbaImage picture(int width, int height, const json &rects) {
    RgbaImage image{width, height,
                    std::vector<uint8_t>(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0)};
    for (const json &r : rects)
        for (int y = std::max(r[1].get<int>(), 0); y < std::min(r[3].get<int>(), height); y++)
            for (int x = std::max(r[0].get<int>(), 0); x < std::min(r[2].get<int>(), width); x++)
                for (size_t c = 0; c < 4; c++)
                    image.pixels[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4 +
                                 c] = r[4 + c].get<uint8_t>();
    return image;
}

namespace {
size_t count_of(const std::string &text, const std::string &piece) {
    size_t count = 0;
    for (size_t at = text.find(piece); at != std::string::npos; at = text.find(piece, at + piece.size())) count++;
    return count;
}

std::string replaced(std::string text, const std::string &piece, const std::string &with) {
    for (size_t at = text.find(piece); at != std::string::npos; at = text.find(piece, at + with.size()))
        text.replace(at, piece.size(), with);
    return text;
}
} // namespace

TextProcessor stand_in_fixups(json *calls) {
    return [calls](const std::string &text, double confidence, const std::string &timestamp) -> vsg::Result<TextFix> {
        if (calls) calls->push_back({text, float_bits(confidence), timestamp});
        if (text.find("BOOM") != std::string::npos) return vsg::fail(vsg::Msg::None, "the fix-ups failed");
        TextFix fix;
        if (const size_t n = count_of(text, "teh"))
            fix.fixes_applied.emplace_back("teh\xE2\x86\x92the", static_cast<int64_t>(n));
        fix.text = replaced(text, "teh", "the");
        if (fix.text.find("  ") != std::string::npos) {
            fix.fixes_applied.emplace_back("two spaces", 1);
            fix.text = replaced(fix.text, "  ", " ");
        }
        for (const std::string &word : vsg::py::split(fix.text))
            if (word.starts_with("Zz")) fix.unknown_words.push_back(word);
        fix.was_modified = fix.text != text;
        return fix;
    };
}

vsg::Result<std::string> canned_answer(const json &answer) {
    if (answer.is_null() || answer.get<std::string>() == "!raise")
        return vsg::fail(vsg::Msg::None, "the model could not be asked");
    return answer.get<std::string>();
}

} // namespace unit

namespace {

using unit::picture;

json run(const json &track) {
    const int width = track["width"], height = track["height"];
    const bool pgs = track["pgs"];
    const KeepColours keep{track["keep"][0], track["keep"][1], track["keep"][2]};
    json calls = json::array();
    const TextProcessor fixups = unit::stand_in_fixups(&calls); // the reference script's stand-in for the fix-ups

    std::map<std::string, int64_t> verification = {
        {"clean", 0}, {"empty", 0}, {"paddle_empty", 0}, {"outside", 0}, {"bleed", 0}};
    std::map<std::string, int64_t> grouping = {{"bot", 0}, {"top", 0}, {"pos", 0}};
    json subs = json::array(), results = json::array();
    for (const json &sub : track["subs"]) {
        const RgbaImage image = picture(width, height, sub["rects"]);
        std::vector<vsg::subtitles::PgsObject> objects;
        if (!sub["objects"].is_null())
            for (const json &o : sub["objects"]) objects.push_back({o[0], o[1], o[2], o[3]});
        const Recogniser recogniser{[&](const RgbaImage &) { return unit::canned_answer(sub["spotting"]); },
                                    [&](const RgbaImage &) { return unit::canned_answer(sub["text_only"]); }};
        const auto reading = read_picture(image, sub["objects"].is_null() ? nullptr : &objects, recogniser);
        if (!reading) return {{"failed", reading.error().text}};

        for (const PixelCheck &check : reading->checks) verification[check.status]++;
        if (reading->recovered) verification["paddle_empty_recovered"]++;
        json check = nullptr, lines = nullptr, groups = nullptr, object_zones = nullptr;
        if (!reading->checks.empty()) {
            check = json::array({json::array({"status", reading->checks.back().status})});
            for (const auto &[key, value] : reading->checks.back().details) check.push_back({key, value});
        }
        if (!reading->lines.empty()) {
            lines = json::array(), groups = json::array();
            for (const Line &line : reading->lines)
                lines.push_back({line.line_id, {line.x1, line.y1, line.x2, line.y2}, line.text});
            for (const Region &region : reading->regions) {
                json ids = json::array();
                for (const Line &line : region.lines) ids.push_back(line.line_id);
                groups.push_back({region.zone,
                                  region.lines.size(),
                                  ids,
                                  {region.left_x(), region.top_y(), region.right_x(), region.bot_y()},
                                  float_bits(vsg::py::round_digits(region.confidence, 3)),
                                  region.reasons});
                grouping[region.zone]++;
            }
            if (!sub["objects"].is_null()) {
                object_zones = json::array();
                for (const auto &o : objects)
                    object_zones.push_back({o.pgs_x, o.pgs_y, o.obj_w, o.obj_h, pgs_object_zone(o, width, height)});
            }
        }
        subs.push_back({{"check", check}, {"lines", lines}, {"grouping", groups}, {"objects", object_zones}});

        vsg::subtitles::ImageSubtitle subtitle;
        subtitle.index = sub["index"];
        subtitle.start_ms = sub["start_ms"];
        subtitle.end_ms = sub["end_ms"];
        subtitle.is_forced = sub["forced"];
        for (const OcrResult &r : results_of(*reading, subtitle, image, pgs, keep, fixups))
            results.push_back({r.index,
                               float_bits(r.start_ms),
                               float_bits(r.end_ms),
                               r.text,
                               float_bits(r.confidence),
                               r.raw_ocr_text,
                               r.fixes_applied,
                               r.unknown_words,
                               r.x,
                               r.y,
                               r.width,
                               r.height,
                               r.frame_width,
                               r.frame_height,
                               r.is_forced,
                               r.subtitle_colors,
                               r.dominant_color,
                               r.zone,
                               r.pos_x,
                               r.pos_y});
    }
    return {{"subs", subs},
            {"results", results},
            {"verification_counts", verification},
            {"grouping_counts", grouping},
            {"fixup_calls", calls}};
}

// One case of tests/data/ocr_output.json: results into a track, as its JSON form and as an ASS file.
json run_output(const json &c) {
    std::vector<OcrResult> results;
    for (const json &r : c["results"]) {
        OcrResult result;
        result.index = r[0];
        result.start_ms = r[1];
        result.end_ms = r[2];
        result.text = r[3];
        result.confidence = r[4];
        result.raw_ocr_text = r[5];
        for (const json &fix : r[6])
            result.fixes_applied.emplace_back(fix[0].get<std::string>(), fix[1].get<int64_t>());
        result.unknown_words = r[7].get<std::vector<std::string>>();
        result.x = r[8], result.y = r[9], result.width = r[10], result.height = r[11];
        result.frame_width = r[12], result.frame_height = r[13];
        result.is_forced = r[14];
        result.subtitle_colors = r[15].get<std::vector<std::vector<int>>>();
        result.dominant_color = r[16].get<std::vector<int>>();
        result.zone = r[17];
        result.pos_x = r[18], result.pos_y = r[19];
        results.push_back(std::move(result));
    }
    const json &s = c["source"];
    const TrackSource source{s["source_file"],
                             s["engine"],
                             s["language"],
                             s["source_format"],
                             {s["source_resolution"][0], s["source_resolution"][1]},
                             {s["output_resolution"][0], s["output_resolution"][1]}};
    OutputConfig config;
    config.font_size = c["config"]["font_size"];
    config.font_name = c["config"]["font_name"];
    config.preserve_positions = c["config"]["preserve_positions"];
    FontWidths widths;
    if (!c["widths"].is_null()) {
        for (const json &entry : c["widths"]["advances"])
            widths.advances[static_cast<char32_t>(entry[0].get<uint32_t>())] = entry[1].get<int64_t>();
        widths.height_units = c["widths"]["height_units"];
    }
    std::vector<std::pair<std::string, int64_t>> checks;
    for (const json &entry : c["pixel_verification"])
        checks.emplace_back(entry[0].get<std::string>(), entry[1].get<int64_t>());
    const vsg::subtitles::Data data =
        track_from_results(results, source, config, c["widths"].is_null() ? nullptr : &widths, checks);
    const auto ass = vsg::subtitles::ass_bytes(data);
    std::string hex;
    if (ass)
        for (const unsigned char byte : *ass)
            hex += "0123456789abcdef"[byte >> 4], hex += "0123456789abcdef"[byte & 15];
    return {{"json", vsg::subtitles::json_text(data)},
            {"ass", ass ? json(hex) : json(nullptr)},
            {"events", data.events.size()}};
}

} // namespace

int run_ocr_output_cases(const char *path) {
    std::ifstream in(path);
    const json file = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    for (const json &c : file["cases"]) std::printf("%s\n", run_output(c).dump().c_str());
    return 0;
}

int run_ocr_cases(const char *path) {
    std::ifstream in(path);
    const json file = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    for (const json &track : file["tracks"]) std::printf("%s\n", run(track).dump().c_str());
    return 0;
}
