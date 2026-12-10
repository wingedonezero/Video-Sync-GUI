// How another release's picture lies on Source 1's, for the picture map
// (picture_map.h): how much larger or smaller it is across and up and down,
// how far it is moved, and how its brightness reads against Source 1's. Two
// releases of one programme are seldom cut out of the master alike, and the
// map compares them point by point: a picture half a point off reads as a
// difference in time wherever something moves slowly.
//
// The app's own; the research version it is held to is lay.py and the lines
// round it in frames_first.py (~/Desktop/Makemkv/Tests/Intelaced/picture_map_v1).
//
// It is measured on stills: stored frames of Source 1 round which neither
// video's picture changes, with the other video's frame opposite each. On
// every pair of stills, at 24 spots, how far the other picture is from ours is
// found to a fraction of a point (phase correlation); a straight line through
// all the spots' answers (those that do not agree left out) says how much the
// picture is stretched and moved. That is done from the picture as it is and
// from a first guess made on whole pictures (ECC), and the one that leaves
// less over is kept.
//
// The pictures come in as 720 x 480 brightness values (the app brings both
// videos to that size); this file decodes nothing. The only file of the
// module that includes OpenCV.

#ifndef VSG_ANALYSIS_PICTURE_LAY_H
#define VSG_ANALYSIS_PICTURE_LAY_H

#include <cstdint>
#include <string>
#include <vector>

namespace vsg::analysis {

constexpr int kLayWidth = 720;
constexpr int kLayHeight = 480;

// Which stored frames of Source 1 the laying is measured on, at most 90: frames round which neither video's
// picture changes much, spread evenly over the whole video, in the order of the video.
// change / other_change: how much each frame differs from the one before; base: the other video's frame opposite.
std::vector<int64_t> lay_stills(const std::vector<float> &change, const std::vector<float> &other_change,
                                const std::vector<int64_t> &base);

// One pair of stills, rows from the top, kLayWidth * kLayHeight values each.
struct StillPair {
    std::vector<float> ours;
    std::vector<float> theirs;
};

// Source 1's point (x, y) shows the other picture's point (scale_x * x + shift_x, scale_y * y + shift_y), and
// the other picture's brightness b reads gain * b + offset.
struct PictureLay {
    double scale_x = 1, scale_y = 1, shift_x = 0, shift_y = 0;
    double gain = 1, offset = 0;
    bool whole = false; // not stretched, and moved by whole points: the picture can be moved as it is
    int64_t stills = 0; // how many pairs it was measured on (those with something to see)
};
PictureLay lay_pictures(const std::vector<StillPair> &pairs, std::vector<std::string> &log);

} // namespace vsg::analysis

#endif
