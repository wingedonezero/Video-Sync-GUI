// `vsg-unit image-subs <file>`: an image subtitle track (.idx/.sub or .sup)
// read through src/subtitles/vobsub.h or pgs.h. Prints one JSON object: what
// the track is, what could not be read, and for every subtitle its times,
// place and size, with the SHA-256 of its picture's bytes (R, G, B, A, row
// after row). tests/test_image_subs.py compares that with what the Python
// app's parsers gave.

#include <cstdio>
#include <string>

#include <json.hpp>

#include "base/pytext.h"
#include "media/hash.h"
#include "subtitles/pgs.h"
#include "subtitles/vobsub.h"

int image_subs_file(const char *path) {
    using nlohmann::json;
    using namespace vsg::subtitles;
    const std::string name = vsg::py::path_name(path);
    const std::string suffix = vsg::py::lower_ascii(name.substr(vsg::py::path_stem(path).size()));
    const ImageParse parsed = suffix == ".sup" ? parse_pgs(path) : parse_vobsub(path);
    json subtitles = json::array();
    for (const ImageSubtitle &sub : parsed.subtitles) {
        const RgbaImage image = sub.image();
        vsg::media::Sha256 sum;
        sum.update(image.pixels);
        json objects = nullptr;
        if (!sub.pgs_objects.empty()) {
            objects = json::array();
            for (const PgsObject &o : sub.pgs_objects) objects.push_back({o.pgs_x, o.pgs_y, o.obj_w, o.obj_h});
        }
        json palette = nullptr;
        if (!sub.palette.empty()) {
            palette = json::array();
            for (const Rgba &c : sub.palette) palette.push_back({c[0], c[1], c[2], c[3]});
        }
        subtitles.push_back({sub.index, sub.start_ms, sub.end_ms, sub.x, sub.y, sub.width, sub.height, sub.frame_width, sub.frame_height, sub.is_forced,
                             image.width, image.height, sum.hex(), objects, palette});
    }
    std::printf("%s\n", json{{"format", parsed.format},
                             {"frame_size", {parsed.frame_width, parsed.frame_height}},
                             {"language", parsed.language},
                             {"entry_count", parsed.entry_count},
                             {"normalize", {parsed.normalize_total, parsed.normalized_to_full_frame, parsed.normalize_clamped}},
                             {"errors", parsed.errors},
                             {"warnings", parsed.warnings},
                             {"success", parsed.success()},
                             {"subtitles", subtitles}}
                                .dump()
                                .c_str());
    return 0;
}
