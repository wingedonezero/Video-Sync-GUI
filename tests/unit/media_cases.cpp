// `vsg-unit frame-index <video> <index file> [<timecodes out>]`: a video's
// frame index read through src/media/frame_index.h. Prints one JSON object
// (the track, the counts, the time base, whether the index was built now),
// and with a third argument writes the frame times as ffms2's own
// "timecodes" file would hold them, so the file can be compared byte for
// byte with the one the Python app's VapourSynth plugin writes.

#include <cstdio>
#include <format>
#include <string>

#include <json.hpp>

#include "base/pytext.h"
#include "media/frame_index.h"

int frame_index_file(const char *video, const char *index_path, const char *timecodes_out) {
    using nlohmann::json;
    const auto index = vsg::media::read_frame_index(video, index_path);
    if (!index) {
        std::printf("%s\n", json{{"fails", vsg::number(index.error().code)}, {"text", index.error().text}}.dump().c_str());
        return 0;
    }
    const std::vector<double> times = vsg::media::frame_times_ms(*index);
    if (timecodes_out) {
        std::FILE *out = std::fopen(timecodes_out, "w");
        if (!out) return 1;
        std::fputs("# timecode format v2\n", out);
        // (two decimals of a number that has at most two is the number itself)
        for (const double time : times) std::fputs(std::format("{:.2f}\n", time).c_str(), out);
        std::fclose(out);
    }
    json first = json::array();
    for (size_t i = 0; i < times.size() && i < 5; i++) first.push_back(vsg::py::repr_float(times[i]));
    std::printf("%s\n", json{{"track", index->track},
                             {"frames", index->pts.size()},
                             {"source_frames", index->source_frames},
                             {"time_base", {index->time_base_num, index->time_base_den}},
                             {"built", index->built},
                             {"rebuilt", index->rebuilt},
                             {"first_times", first}}
                                .dump()
                                .c_str());
    return 0;
}
