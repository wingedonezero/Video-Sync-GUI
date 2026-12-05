// `vsg-unit attachment-plan <cases.json>`: the rules for which font files a
// job attaches and under which names (src/mux/attachments.h), on plain data.
// tests/test_attachments.py holds the answers to what the rules say.
//
// The request: {"cases": [[{"name", "source", "sha256", "bytes", "faces":
// [...], "font"}, ...], ...]}. One JSON object a case is printed.

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "mux/attachments.h"

int run_attachment_cases(const char *path) {
    using nlohmann::json;
    std::ifstream in(path);
    const json request = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    for (const json &one : request["cases"]) {
        std::vector<vsg::mux::FontCandidate> candidates;
        for (const json &given : one) {
            vsg::mux::FontCandidate font;
            font.name = given.value("name", "");
            font.path = "/work/" + std::to_string(candidates.size());
            font.source = given.value("source", "");
            font.sha256 = given.value("sha256", "");
            font.bytes = given.value("bytes", int64_t{0});
            font.faces = given.value("faces", std::vector<std::string>());
            font.font = given.value("font", "");
            candidates.push_back(std::move(font));
        }
        const vsg::mux::AttachmentPlan plan = vsg::mux::plan_attachments(candidates);
        json attached = json::array(), same = json::array();
        for (const vsg::mux::Attached &a : plan.attached) attached.push_back({a.candidate, a.name});
        for (const vsg::mux::SameFont &s : plan.same_font)
            same.push_back(
                {s.font, s.first_name, s.first_source, s.first_bytes, s.second_name, s.second_source, s.second_bytes});
        std::printf("%s\n", json{{"attached", attached}, {"same_font", same}, {"log", plan.log}}.dump().c_str());
    }
    return 0;
}
