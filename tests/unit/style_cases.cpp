// `vsg-unit style-ops <cases.json>`: runs src/subtitles/style_ops.h on the
// cases of tests/data/style_ops.json and prints what each gave, one JSON
// value per line. tests/test_style_ops.py compares that with what the Python
// app gave. A float is printed as its 8 bytes in hex.

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "subtitles/files.h"
#include "subtitles/style_ops.h"
#include "values.h"

namespace {

using nlohmann::json;
using namespace vsg::subtitles;
using unit::float_bits;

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

Size size_of(const json &j) {
    return {j[0].get<int64_t>(), j[1].get<int64_t>()};
}
std::optional<Size> optional_size(const json &j) {
    return j.is_null() ? std::nullopt : std::optional(size_of(j));
}
Ratio ratio_of(const json &j) {
    return {j[0].get<int64_t>(), j[1].get<int64_t>()};
}
std::optional<Ratio> optional_ratio(const json &j) {
    return j.is_null() ? std::nullopt : std::optional(ratio_of(j));
}

RescaleGeometry geometry_of(const json &a) {
    return rescale_geometry(size_of(a["play"]), size_of(a["target"]), optional_ratio(a["dar"]), ratio_of(a["sar"]),
                            optional_size(a["layout"]), optional_size(a["size"]), a["scaled"].get<bool>());
}

json optional_bits(const std::optional<double> &x) {
    return x ? json(float_bits(*x)) : json(nullptr);
}

// What a file operation gave: its result, the record it left on the track, the log, the file as written.
json done(const OperationResult &result, const Data &data, const std::vector<std::string> &log) {
    json record = nullptr;
    if (!data.operations.empty()) {
        const OperationRecord &r = data.operations.back();
        record = {r.operation, unit::fields_json(r.parameters), r.events_affected, r.styles_affected, r.summary};
    }
    const auto bytes = ass_bytes(data, "floor");
    return {{"result",
             {result.success, result.operation, result.events_affected, result.styles_affected, result.summary,
              unit::fields_json(result.details), result.error ? json(*result.error) : json(nullptr)}},
            {"record", record},
            {"log", log},
            {"ass", bytes ? json(hexed(*bytes)) : json{{"fails", true}}}};
}

json run(const json &c) {
    const std::string op = c["op"];
    if (op == "geometry") {
        const RescaleGeometry g = geometry_of(c);
        json factors = json::array();
        for (const char *tag : {"blur", "be", "bord", "ybord", "shad", "yshad", "xbord", "xshad", "fs", "fsp", "pbo",
                                "pos", "fscx", "", "BORD"})
            factors.push_back(optional_bits(g.size_factor(tag)));
        return {{"geometry",
                 {float_bits(g.scale_x), float_bits(g.scale_y), float_bits(g.offset_x), float_bits(g.offset_y),
                  float_bits(g.text_x), optional_bits(g.video_x), optional_bits(g.video_y), g.scaled_borders,
                  g.layout_res ? json{g.layout_res->first, g.layout_res->second} : json(nullptr)}},
                {"factors", factors},
                {"identity", g.is_identity()}};
    }
    if (op == "tags" || op == "effect") {
        const RescaleGeometry g = geometry_of(c["geometry"]);
        json out = json::array();
        for (const std::string text : c[op == "tags" ? "texts" : "effects"])
            out.push_back(op == "tags" ? scale_override_tags(text, g) : scale_effect(text, g));
        return out;
    }
    if (op == "drawing") {
        const std::vector<double> s = c["scale"];
        json out = json::array();
        for (const std::string drawing : c["drawings"]) out.push_back(scale_drawing(drawing, s[0], s[1], s[2], s[3]));
        return out;
    }
    if (op == "color") {
        json to_ass = json::array(), to_qt = json::array();
        for (const std::string color : c["colors"]) {
            const auto ass = qt_color_to_ass(color), qt = ass_color_to_qt(color);
            to_ass.push_back(ass ? json(*ass) : json{{"raises", true}});
            to_qt.push_back(qt ? json(*qt) : json{{"raises", true}});
        }
        return {{"to_ass", to_ass}, {"to_qt", to_qt}};
    }
    auto data = read_ass(unhex(c["ass"]), "in.ass");
    if (!data) return {{"fails", "read"}};
    std::vector<std::string> log;
    if (op == "rescale") {
        const auto result = apply_rescale(*data, size_of(c["target"]), log, optional_ratio(c["dar"]),
                                          ratio_of(c["sar"]), optional_size(c["size"]));
        if (!result) return {{"raises", true}};
        return done(*result, *data, log);
    }
    if (op == "patch") {
        std::vector<StylePatch> patches;
        for (const json &patch : c["patches"]) {
            Fields attributes;
            for (const json &pair : patch[1])
                attributes.emplace_back(pair[0].get<std::string>(), unit::value_of(pair[1]));
            patches.emplace_back(patch[0].get<std::string>(), std::move(attributes));
        }
        return done(apply_style_patch(*data, patches, log), *data, log);
    }
    if (op == "font") {
        std::vector<std::pair<std::string, std::string>> fonts;
        for (const json &pair : c["fonts"]) fonts.emplace_back(pair[0].get<std::string>(), pair[1].get<std::string>());
        return done(apply_font_replacement(*data, fonts, log), *data, log);
    }
    if (op == "size") return done(apply_size_multiplier(*data, c["multiplier"], log), *data, log);
    if (op == "filter")
        return done(apply_style_filter(*data, c["styles"], c["mode"], c["forced_include"], c["forced_exclude"], log),
                    *data, log);
    return {{"unknown", op}};
}

} // namespace

int run_style_cases(const char *path) {
    std::ifstream in(path);
    const json file = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    for (const json &c : file["cases"]) std::printf("%s\n", run(c).dump().c_str());
    return 0;
}
