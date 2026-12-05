// `vsg-unit ocr-dict-edit <request.json>`: the OCR dictionary editor's rules
// (src/ocr/dict_edit.h) run on made OCR folders: the folder as the window
// shows it when it is opened, then a case's steps one after another, with
// the message boxes each answers with and what the window shows after it.
// tests/test_ocr_dict_edit.py compares that, and the folder's files after
// every step, with what the Python app's own window did.
//
// The request: {"filters": [texts typed into a word list's filter],
//               "cases": [{"ocr": the OCR folder, "outside": the folder a
//                          step's file is in, "snap": where the two folders
//                          are copied to after the opening (0) and after
//                          every step (1, 2, ...), "steps": [...]}]}
// One JSON object a case is printed.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "base/pytext.h"
#include "ocr/dict_edit.h"

namespace {

using nlohmann::json;
using namespace vsg::ocr;
namespace fs = std::filesystem;

json rules_json(const std::string &folder) {
    json labels = json::object(), rows = json::array();
    for (const char *filter : {"user", "se", "all"}) labels[filter] = rules_view(folder, filter).count;
    for (const RuleRow &row : rules_view(folder, "all").rows)
        rows.push_back({{"user", row.user},
                        {"cells", {row.source, row.pattern, row.replacement, row.type, row.gated, row.description}},
                        {"form",
                         {{"pattern", row.form.pattern},
                          {"replacement", row.form.replacement},
                          {"type", row.form.type ? json(*row.form.type) : json(nullptr)},
                          {"gated", row.form.gated},
                          {"description", row.form.description}}},
                        {"can_change", row.user}});
    return {{"labels", labels}, {"rows", rows}};
}

json words_json(const std::string &folder, PlainList list, const json &filters) {
    json filtered = json::array();
    std::vector<std::string> texts = {""};
    for (const json &filter : filters) texts.push_back(filter.get<std::string>());
    for (const std::string &text : texts) {
        const WordsView view = words_view(folder, list, text);
        json shown = json::array();
        for (size_t i = 0; i < view.shown.size(); ++i)
            if (view.shown[i]) shown.push_back(i);
        filtered.push_back({{"filter", text}, {"stats", view.stats}, {"shown", shown}});
    }
    return {{"words", plain_words(folder, list)}, {"filtered", filtered}};
}

json view_json(const std::string &folder, const json &filters) {
    const DictView view = dict_view(folder, {"all", "", ""});
    json files = json::array(), lists = json::array();
    for (const SeFileRow &file : view.se.files) files.push_back({file.file, file.type, file.status});
    for (const ListRow &row : view.lists.rows)
        lists.push_back({{"cells", {row.order, row.name, row.source, row.words}},
                         {"validates", row.validates},
                         {"protects", row.protects},
                         {"accept", row.accept}});
    return {{"rules", rules_json(folder)},
            {"user", words_json(folder, PlainList::User, filters)},
            {"names", words_json(folder, PlainList::Names, filters)},
            {"se",
             {{"folder", view.se.folder},
              {"types",
               {{"ocr_fix", view.se.types.ocr_fix_enabled},
                {"names", view.se.types.names_enabled},
                {"no_break", view.se.types.no_break_enabled},
                {"spell_words", view.se.types.spell_words_enabled},
                {"interjections", view.se.types.interjections_enabled},
                {"word_split", view.se.types.word_split_enabled}}},
              {"files", files},
              {"stats", view.se.stats}}},
            {"lists", {{"rows", lists}, {"status", view.lists.status}}}};
}

void snap(const std::string &into, size_t number, const std::string &ocr, const std::string &outside) {
    const fs::path place = fs::path(into) / std::to_string(number);
    fs::create_directories(place);
    fs::copy(ocr, place / "ocr", fs::copy_options::recursive);
    fs::copy(outside, place / "outside", fs::copy_options::recursive);
}

} // namespace

int run_ocr_dict_edit_cases(const char *path) {
    std::ifstream in(path);
    const json request = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    for (const json &one : request["cases"]) {
        const std::string ocr = one["ocr"], outside = one["outside"], snaps = one["snap"];
        json out = {{"opened", view_json(ocr, request["filters"])}, {"steps", json::array()}};
        snap(snaps, 0, ocr, outside);
        size_t number = 0;
        for (json step : one["steps"]) {
            // a step's file is in the case's folder for such files
            if (step.contains("file")) step["file"] = vsg::py::path_join(outside, step["file"].get<std::string>());
            const auto said = apply_dict_step(ocr, step.dump());
            json answer;
            if (said) {
                answer["messages"] = json::array();
                for (const DictMessage &message : *said)
                    answer["messages"].push_back({message.kind, message.title, message.text});
            } else {
                answer["error"] = {vsg::number(said.error().code), said.error().text};
            }
            snap(snaps, ++number, ocr, outside);
            answer["view"] = view_json(ocr, request["filters"]);
            out["steps"].push_back(std::move(answer));
        }
        std::printf("%s\n", out.dump().c_str());
    }
    return 0;
}
