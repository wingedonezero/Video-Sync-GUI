// The picture map as a file (JSON): everything a later step needs to put a
// subtitle of the other video on Source 1 without matching the videos again,
// and everything a person needs to see what was found.
//
//   {"version": 1, "source1": "...", "other": "...",
//    "half_seconds": 0.0166833,            how long one half of a stored frame of Source 1 is shown
//    "lay": {...}, "distance_ms": ..., "held_to_distance": true, "strays_halves": ..., "parts": [[first, last]],
//    "clear_changes": N, "frames_with_two_halves": N,
//    "half_time": [...],                   per half of Source 1 as it plays: its time, seconds
//    "half_frame": [...],                  its stored frame
//    "half_shows": [...],                  the other video's frame it shows
//    "other_time": [...],                  per frame of the other video: its time, seconds
//    "first_half": [...]}                  the half of Source 1 it begins on

#ifndef VSG_ANALYSIS_PICTURE_MAP_FILE_H
#define VSG_ANALYSIS_PICTURE_MAP_FILE_H

#include <string>
#include <vector>

#include "analysis/picture_lay.h"
#include "analysis/picture_map.h"
#include "base/error.h"

namespace vsg::analysis {

std::string picture_map_file(const std::string &source1, const std::string &other, const PictureLay &lay,
                             const PictureMap &map, const std::vector<double> &other_times);

// The file read back: what is needed to put a subtitle on the map.
struct PictureMapRead {
    std::string source1, other;
    std::vector<double> half_time;
    std::vector<int64_t> half_frame;
    std::vector<double> other_time;
    std::vector<int64_t> first_half;
    double distance_ms = 0;
    bool knows_sharp = false;          // the file says where the other video's picture changes sharply
    std::vector<int64_t> sharp_frames; // those frames of the other video, in order
};
Result<PictureMapRead> read_picture_map_file(const std::string &text);

} // namespace vsg::analysis

#endif
