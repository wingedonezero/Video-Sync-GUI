// `vsg-unit font-files <request.json>`: reads font files through
// src/subtitles/font_file.h and prints what it found, one JSON object per
// line. tests/test_font_files.py compares that with what the Python app's
// readers (fontTools) found.
//
// The request: {"files": [paths], "full": true or false, "find": [[font name, folder], ...],
//               "scan": [folders]}
// For each file a line: its names, and its widths as the font's height
// units, how many characters it maps, and either every character with its
// width ("full") or the SHA-256 of them written "code:width" a line.
// Then one line with the file found for each name, and each folder's files
// in the order they are scanned.

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "media/hash.h"
#include "subtitles/font_file.h"

int run_font_cases(const char *path) {
    using nlohmann::json;
    using namespace vsg::subtitles;
    std::ifstream in(path);
    const json request = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    const bool full = request.value("full", false);
    for (const json &file : request["files"]) {
        const std::string font = file;
        const FontNames names = read_font_names(font);
        json widths = nullptr;
        if (const auto read = read_font_widths(font)) {
            widths = {{"height_units", read->height_units}, {"count", read->advances.size()}};
            if (full) {
                json all = json::array();
                for (const auto &[code, advance] : read->advances)
                    all.push_back({static_cast<uint32_t>(code), advance});
                widths["advances"] = all;
            } else {
                std::string text;
                for (const auto &[code, advance] : read->advances)
                    text += std::to_string(static_cast<uint32_t>(code)) + ":" + std::to_string(advance) + "\n";
                vsg::media::Sha256 sum;
                sum.update(std::span(reinterpret_cast<const uint8_t *>(text.data()), text.size()));
                widths["digest"] = sum.hex();
            }
        }
        std::printf("%s\n",
                    json{{"names",
                          {names.family_name, names.subfamily, names.full_name, names.postscript_name, names.is_valid}},
                         {"libass_name", names.libass_name()},
                         {"widths", widths}}
                        .dump(-1, ' ', false, json::error_handler_t::replace)
                        .c_str());
    }
    json found = json::array(), scans = json::array();
    if (request.contains("find"))
        for (const json &ask : request["find"]) {
            const auto file = find_font_file(ask[0].get<std::string>(), ask[1].get<std::string>());
            found.push_back(file ? json(*file) : json(nullptr));
        }
    if (request.contains("scan"))
        for (const json &folder : request["scan"]) {
            json files = json::array();
            for (const FontFile &font : scan_fonts(folder.get<std::string>(), true)) files.push_back(font.path);
            scans.push_back(files);
        }
    std::printf("%s\n", json{{"find", found}, {"scan", scans}}.dump().c_str());
    return 0;
}
