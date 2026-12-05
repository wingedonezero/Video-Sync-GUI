// `vsg-unit ocr-tools <cases.json>`: runs the XML reader (src/base/xml.h) and
// the spell checker (src/ocr/spell.h) on tests/data/ocr_tools.json and prints
// one JSON object: what each XML document read as, and what the machine's
// enchant answered. tests/test_ocr_tools.py compares that with what Python's
// ElementTree and pyenchant gave.

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "base/xml.h"
#include "ocr/spell.h"

namespace {

using nlohmann::json;
using namespace vsg;
using namespace vsg::ocr;

std::string unhex(const std::string &hex) {
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    return out;
}

json tree(const XmlElement &element) {
    json children = json::array();
    for (const XmlElement &child : element.children) children.push_back(tree(child));
    json attributes = json::array();
    for (const auto &[name, value] : element.attributes) attributes.push_back({name, value});
    return {element.tag, attributes, element.text, children};
}

json read(const json &c) {
    const auto root = parse_xml(unhex(c["hex"]));
    if (!root) return {{"error", root.error().text}};
    return {{"tree", tree(*root)}};
}

} // namespace

int run_ocr_tools_cases(const char *path) {
    std::ifstream in(path);
    const json file = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    json xml = json::array(), known = json::array(), spell = json::array(), exists = json::array();
    for (const json &c : file["xml"]) xml.push_back(read(c));
    for (const json &c : file["xml_known_differences"]) known.push_back(read(c));
    for (const json &c : file["spell"]) {
        const auto checker = SpellChecker::open(c["language"].get<std::string>());
        json got = {{"opened", checker != nullptr}};
        if (checker) {
            json before = json::array(), after = json::array(), suggestions = json::array();
            for (const json &word : c["words"]) before.push_back(checker->check(word.get<std::string>()));
            for (const json &word : c["session"]) checker->add_to_session(word.get<std::string>());
            for (const json &word : c["words"]) after.push_back(checker->check(word.get<std::string>()));
            for (const json &word : c["suggest"]) suggestions.push_back(checker->suggest(word.get<std::string>()));
            got["provider"] = checker->provider();
            got["before"] = before, got["after"] = after, got["suggest"] = suggestions;
        }
        spell.push_back(got);
    }
    for (const json &entry : file["exists"])
        exists.push_back({entry[0], SpellChecker::exists(entry[0].get<std::string>())});
    std::printf(
        "%s\n",
        json{{"xml", xml}, {"xml_known_differences", known}, {"spell", spell}, {"exists", exists}}.dump().c_str());
    return 0;
}
