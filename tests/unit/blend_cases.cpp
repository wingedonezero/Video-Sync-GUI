// `vsg-unit blend`: runs media::blend_mask (src/media/subtitle_draw.h) on the
// cases given on standard input (a JSON list: a plane filled with one value,
// a piece put on it at a place) and prints each plane afterwards.
// tests/test_sub_frame.py checks the cutting of a piece that hangs over the
// picture's edge with it.

#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include <json.hpp>

#include "media/subtitle_draw.h"

int run_blend_cases() {
    using nlohmann::json;
    const json cases =
        json::parse(std::string(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>()));
    json out = json::array();
    for (const json &c : cases) {
        const int width = c["width"], height = c["height"];
        std::vector<uint8_t> plane(static_cast<size_t>(width) * static_cast<size_t>(height), c["fill"].get<uint8_t>());
        const std::vector<uint8_t> mask = c["mask"].get<std::vector<uint8_t>>();
        vsg::media::blend_mask(plane, width, height, c["value"].get<uint8_t>(), c["opacity"].get<uint8_t>(),
                               mask.data(), c["stride"], c["w"], c["h"], c["x"], c["y"]);
        out.push_back(plane);
    }
    std::cout << out.dump() << "\n";
    return 0;
}
