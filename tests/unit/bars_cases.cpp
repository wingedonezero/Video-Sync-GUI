// `vsg-unit bars-drawn <request.json>`: the frames at which a subtitle script
// shows something in given parts of the picture, by
// media::SubtitleDrawer::frames_showing_in (the black-bar check's way: the
// renderer asked line by line, no frame drawn). tests/test_subtitle_bars.py
// holds it against FFmpeg drawing every frame.
//
// The request: {"script": path, "width", "height", "regions": [[x0, y0, x1, y1], ...],
//               "rate": [num, den], "duration": seconds}. Prints {"frames": [...]}.

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <json.hpp>

#include "media/subtitle_draw.h"

int run_bars_cases(const char *path) {
    using nlohmann::json;
    std::ifstream in(path);
    const json request = json::parse(std::string(std::istreambuf_iterator<char>(in), {}));
    std::ifstream file(request["script"].get<std::string>(), std::ios::binary);
    const std::string script{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    auto drawer = vsg::media::SubtitleDrawer::make(request["width"], request["height"], "");
    if (!drawer || !drawer->set_script(script)) {
        std::printf("%s\n", json{{"error", "the script cannot be drawn"}}.dump().c_str());
        return 1;
    }
    std::vector<vsg::media::SubtitleDrawer::Region> regions;
    for (const json &r : request["regions"]) regions.push_back({r[0], r[1], r[2], r[3]});
    const auto frames = drawer->frames_showing_in(regions, request["rate"][0], request["rate"][1], request["duration"]);
    if (!frames) {
        std::printf("%s\n", json{{"error", frames.error().text}}.dump().c_str());
        return 1;
    }
    std::printf("%s\n", json{{"frames", *frames}}.dump().c_str());
    return 0;
}
