// `vsg-unit romaji <request.json>`: the romaji rules (src/ocr/romaji.h) on
// texts and on made OCR folders. tests/test_romaji.py compares what is
// printed, and the list files written, with what the Python app's code
// gave (tests/reference/gen_romaji.py).
//
// The request: {"convert": [texts],
//               "builds": [OCR folders, each with or without a JMdict_e.gz],
//               "status": [OCR folders]}
// One JSON object is printed: for every text what it is in Latin letters
// and the word that makes; for every build what the JMdict file reads as,
// the build's answer and progress, and what the Romaji tab shows after it;
// for every status folder what the tab shows once the window is opened.

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "ocr/dict_edit.h"
#include "ocr/romaji.h"

namespace {

using nlohmann::json;
using namespace vsg::ocr;

json labels(const RomajiStatus &status) {
    return {{"status", status.status},  {"button", status.button}, {"words", status.word_count},
            {"path", status.list_path}, {"cache", status.cache},   {"config", status.validation},
            {"state", status.state}};
}

} // namespace

int run_romaji_cases(const char *path) {
    std::ifstream in(path);
    const json request = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    json out = {{"convert", json::array()}, {"builds", json::array()}, {"status", json::array()}};
    for (const json &text : request["convert"]) {
        const std::string romaji = kana_to_romaji(text.get<std::string>());
        const auto word = romaji_word(romaji);
        out["convert"].push_back({romaji, word ? json(*word) : json(nullptr)});
    }
    for (const json &folder : request["builds"]) {
        const std::string ocr = folder;
        json one;
        const auto read = read_jmdict(jmdict_path(ocr));
        if (read)
            one["read"] = {{"words", read->words}, {"entries", read->entries}};
        else
            one["read"] = {{"error", {vsg::number(read.error().code), read.error().text}}};
        json progress = json::array();
        const RomajiBuilt built =
            build_romaji_list(ocr, [&](const std::string &status, int64_t current, int64_t total) {
                progress.push_back({status, current, total});
            });
        one["ok"] = built.ok;
        one["message"] = built.message;
        one["progress"] = progress;
        one["labels"] = labels(dict_view(ocr).romaji);
        out["builds"].push_back(std::move(one));
    }
    for (const json &folder : request["status"])
        out["status"].push_back(labels(dict_view(folder.get<std::string>()).romaji));
    std::printf("%s\n", out.dump().c_str());
    return 0;
}
