#include "analysis/picture_map_file.h"

#include <json.hpp>

#include "base/msg.h"

namespace vsg::analysis {

std::string picture_map_file(const std::string &source1, const std::string &other, const PictureLay &lay,
                             const PictureMap &map, const std::vector<double> &other_times) {
    nlohmann::json parts = nlohmann::json::array();
    for (const auto &[first, last] : map.halves.parts) parts.push_back({first, last});
    const nlohmann::json out = {
        {"version", 1},
        {"source1", source1},
        {"other", other},
        {"half_seconds", 1001.0 / 60000.0},
        {"lay",
         {{"scale_x", lay.scale_x},
          {"scale_y", lay.scale_y},
          {"shift_x", lay.shift_x},
          {"shift_y", lay.shift_y},
          {"gain", lay.gain},
          {"offset", lay.offset},
          {"whole", lay.whole},
          {"stills", lay.stills}}},
        {"distance_ms", map.distance.seconds * 1000.0},
        {"distances_alike", map.distance.alike},
        {"distance_next_best_more", map.distance.next_best_more},
        {"held_to_distance", map.held_to_distance},
        {"strays_halves", map.strays_halves},
        {"parts", parts},
        {"clear_changes", map.changes.frame.size()},
        {"frames_with_two_halves", map.frames_with_two_halves},
        {"half_time", map.halves.time},
        {"half_frame", map.halves.frame},
        {"half_shows", map.shown},
        {"other_time", other_times},
        {"first_half", map.first_half},
        {"other_sharp", map.sharp_frames},
    };
    return out.dump();
}

Result<PictureMapRead> read_picture_map_file(const std::string &text) {
    const nlohmann::json file = nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false);
    PictureMapRead out;
    try {
        if (file.is_discarded() || file.at("version").get<int>() != 1)
            return fail(Msg::PictureMapFailed, "this is no picture map of a kind this version reads");
        out.source1 = file.at("source1").get<std::string>();
        out.other = file.at("other").get<std::string>();
        out.half_time = file.at("half_time").get<std::vector<double>>();
        out.half_frame = file.at("half_frame").get<std::vector<int64_t>>();
        out.other_time = file.at("other_time").get<std::vector<double>>();
        out.first_half = file.at("first_half").get<std::vector<int64_t>>();
        out.distance_ms = file.at("distance_ms").get<double>();
        // (a map written before 2026-12-10 does not say)
        out.knows_sharp = file.contains("other_sharp");
        if (out.knows_sharp) out.sharp_frames = file.at("other_sharp").get<std::vector<int64_t>>();
    } catch (const nlohmann::json::exception &e) {
        return fail(Msg::PictureMapFailed, std::string("the picture map cannot be read: ") + e.what());
    }
    if (out.half_time.size() != out.half_frame.size() || out.other_time.size() != out.first_half.size() ||
        out.half_time.empty())
        return fail(Msg::PictureMapFailed, "the picture map's lists do not have the lengths they should");
    return out;
}

} // namespace vsg::analysis
