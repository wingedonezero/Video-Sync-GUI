// `vsg-unit chapters <cases.json>`: runs the chapter rules (src/mux/chapters.h)
// on the questions and files of tests/data/chapters.json and prints what each
// gave, one JSON value per line. tests/test_chapters.py compares that with
// what the Python app's chapter code gave.

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <json.hpp>

#include "mux/chapters.h"

namespace {

using nlohmann::json;
using namespace vsg;
using namespace vsg::mux;

json keyframes_json(const std::optional<KeyframeTimes> &found) {
    if (!found) return nullptr;
    json times = json::array();
    for (const Ns time : found->times) times.push_back(time.value);
    return {{"times_ns", std::move(times)}, {"unit_ns", found->unit_ns ? json(*found->unit_ns) : json(nullptr)}};
}

json ask(const json &c) {
    const std::string op = c["op"];
    if (op == "parse") {
        const auto time = parse_chapter_time(c["text"].get<std::string>());
        return time ? json(time->value) : json(nullptr);
    }
    if (op == "format") {
        const Ns ns(c["ns"].get<int64_t>());
        return json::array({chapter_time(ns), chapter_time_for_log(ns), chapter_delta_for_log(ns)});
    }
    std::vector<std::string> log;
    if (op == "keyframes") {
        // (no answer at all is the tool runner's matter: the step says so)
        if (c["answer"].is_null())
            return {{"out", nullptr}, {"log", json::array({"[WARN] ffprobe for keyframes produced no output."})}};
        const auto found = parse_keyframes(c["answer"].get<std::string>(), log);
        return {{"out", keyframes_json(found)}, {"log", log}};
    }
    if (op == "duration") {
        if (c["answer"].is_null())
            return {{"out", nullptr}, {"log", json::array({"[WARN] ffprobe for duration produced no output."})}};
        const auto found = parse_format_duration(c["answer"].get<std::string>(), log);
        return {{"out", found ? json(found->value) : json(nullptr)}, {"log", log}};
    }
    return {{"error", "no such op: " + op}};
}

json process(const json &c, const json &data) {
    const json &how = c["how"];
    std::vector<std::string> log;
    ChapterWork work;
    work.settings.snap = how.value("snap", false);
    work.settings.snap_mode = how.value("snap_mode", "previous");
    work.settings.snap_threshold_ms = how.value("threshold", 250);
    work.settings.snap_starts_only = how.value("starts_only", true);
    work.settings.rename = how.value("rename", false);
    work.shift = Ms(how.value("shift", 0));
    work.donor_offset = Ns(how.value("donor", int64_t{0}));
    work.pin_first_to_zero = how.value("pin", false);
    work.log = [&log](const std::string &line) { log.push_back(line); };
    const json &keys = data["keys"][c["keys"].get<std::string>()],
               &length = data["lengths"][c["length"].get<std::string>()];
    work.keyframes = [&]() -> std::optional<KeyframeTimes> {
        if (keys.is_null()) {
            log.push_back("[WARN] ffprobe for keyframes produced no output.");
            return std::nullopt;
        }
        return parse_keyframes(keys.get<std::string>(), log);
    };
    work.duration = [&]() -> std::optional<Ns> {
        if (length.is_null()) {
            log.push_back("[WARN] ffprobe for duration produced no output.");
            return std::nullopt;
        }
        return parse_format_duration(length.get<std::string>(), log);
    };
    const auto done = process_chapters(data["files"][c["file"].get<std::string>()].get<std::string>(), work);
    if (!done) return {{"out", nullptr}, {"log", log}, {"pinned_from", nullptr}, {"error", done.error().text}};
    return {{"out", done->xml},
            {"log", log},
            {"pinned_from", done->pinned_from ? json(done->pinned_from->value) : json(nullptr)}};
}

} // namespace

int run_chapters_cases(const char *path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
    for (const json &c : data["ask"]) std::printf("%s\n", ask(c).dump(-1, ' ', true).c_str());
    for (const json &c : data["cases"]) std::printf("%s\n", process(c, data).dump(-1, ' ', true).c_str());
    return 0;
}
