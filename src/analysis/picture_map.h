// The picture map: on which half of which stored frame of Source 1 every frame
// of another release's video begins. It is what puts that release's subtitles
// on an interlaced or telecined Source 1 (a DVD, a 1080i disc), where the
// frame matcher of video-verified sync (frame_match.h) is not used.
//
// The app's own (no Python file behind it). It was worked out as scripts on
// the maintainer's real discs and encodes; the version held to here is the one
// in ~/Desktop/Makemkv/Tests/Intelaced/picture_map_v1 (run.py), whose numbers
// this file reproduces.
//
// How it works. A stored frame of Source 1 is two halves (its two fields),
// shown one after the other, each for 1/59.94 s; a frame with the repeat flag
// shows a third. A film picture on such a disc is two or three halves long and
// can lie in two stored frames. So Source 1 is laid out as its halves in the
// order they play, and the other video's frames, in their order, are crossed
// off against them: each frame takes the halves in a row that show its
// picture, no half belongs to two frames, and nothing goes back. What a frame
// should take is what it lasts in its own file (2 halves at 29.97, 2 and 3 in
// turn at 23.976); one more or fewer costs, a frame left out costs.
//
// It is done twice. The first crossing off finds the file's own clear changes
// of picture and how far the two videos are apart at each; the second leans
// to that distance where the pictures do not say (stills), within how far the
// file's own changes stray from each other. Then one distance for the whole
// file is found (to a quarter of a half), and the crossing off is done once
// more, held within one stored frame of it. A file whose rough distance has
// parts (one release has frames the other has not) is not held to one
// distance: its crossing off may go on at any later frame where a part begins.
//
// What this module does not do: read a video or compare two pictures. It is
// handed the table of differences (every stored frame of Source 1, each of its
// two halves, against the frames of the other video near it: the GPU worker's
// compare task makes it), both videos' frame times, how much each frame of the
// other video differs from the one before, and how Source 1 stores its frames.
// So it runs and is checked without a video and without a GPU.
//
// The length of a half is 1001/60000 s: Source 1 is taken to be at 29.97
// frames a second (NTSC). A PAL source is not handled yet.

#ifndef VSG_ANALYSIS_PICTURE_MAP_H
#define VSG_ANALYSIS_PICTURE_MAP_H

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vsg::analysis {

// The numbers the crossing off was settled with on the real pairs (frozen
// 2026-12-08; cross_set.json and cross3.py of the research version).
struct PictureMapSettings {
    double half_more_or_less = 5.0; // a frame taking one half more or fewer than it lasts in its file
    double same_length_twice = 3.0; // two frames in a row taking 2 (or 3) halves where they take 2 and 3 in turn
    double frame_left_out = 20.0;   // a frame of the other video with no half of Source 1
    double pull_to_distance = 0.2;  // second pass: a half away from the changes' distance, within their reach
    double past_the_reach = 10.0;   // second pass: a half further than the changes stray
    double past_one_frame = 30.0;   // last pass: a half more than one stored frame from the one distance
};

// What the module is handed.
struct PictureTable {
    int64_t reach = 10; // each stored frame is held against base - reach .. base + reach
    // frames * (2 * reach + 1) * 2 numbers: frame, then which of the other video's frames, then the half as
    // stored (0: the even rows, the top field). Not a number where there was no such frame.
    std::vector<float> differences;
    std::vector<int64_t> base;         // per stored frame of Source 1: the other video's frame opposite it
    std::vector<double> times;         // per stored frame of Source 1, seconds
    std::vector<double> other_times;   // per frame of the other video, seconds
    std::vector<float> other_change;   // per frame of the other video: how much it differs from the one before
    std::vector<uint8_t> top_first;    // per stored frame of Source 1; empty: all top first
    std::vector<uint8_t> repeat_first; // per stored frame: its first half is shown again; empty: none
};

// Where the two videos roughly lie against each other, before anything is compared point by point: every 6th
// stored frame of Source 1 is held, as a small picture, against the other video's frame at 720 offsets in time
// (15 s either way, 0.0417 s apart). The plan says which pictures those are; the GPU worker's compare task
// measures them ("rough").
struct RoughPlan {
    std::vector<double> offsets;   // seconds
    std::vector<int64_t> frames;   // the stored frames of Source 1 that are held up
    std::vector<int32_t> opposite; // frames * offsets: the other video's frame, below 0 where there is none
};
RoughPlan rough_plan(const std::vector<double> &times, const std::vector<double> &other_times);

// From the plan's measured differences (frames * offsets numbers): for every stored frame of Source 1 the
// other video's frame opposite it. One offset is followed through the file; it changes only where another
// fits clearly better for good (a part: one release has frames the other has not), and never goes back.
std::vector<int64_t> rough_opposite(const RoughPlan &plan, const std::vector<float> &differences,
                                    const std::vector<double> &times, const std::vector<double> &other_times,
                                    std::vector<std::string> &log);

// Source 1 as its halves in the order they play.
struct PlayedHalves {
    int64_t span = 0;                 // 2 * reach + 1
    std::vector<double> cost;         // halves * span: how badly the half fits frame first_frame + column
    std::vector<double> lowest;       // per half: its smallest difference
    std::vector<int64_t> first_frame; // per half: the other video's frame of column 0
    std::vector<int64_t> frame;       // per half: its stored frame of Source 1
    std::vector<double> time;         // per half, seconds
    std::vector<double> lasts;        // per frame of the other video: how many halves it lasts in its own file
    std::vector<std::pair<int64_t, int64_t>> parts; // stored frames between which the rough distance jumps
    std::vector<uint8_t> in_part;                   // per half: near such a place
};
PlayedHalves played_halves(const PictureTable &table);

// The crossing off itself: for every half, the frame of the other video it shows. `cost` is halves.cost or
// that with something added.
std::vector<int64_t> cross_off(const PlayedHalves &halves, const std::vector<double> &cost, double more_or_less,
                               double same_twice, double left_out);

// The first half that shows each frame of the other video (or a later frame).
std::vector<int64_t> first_halves(const std::vector<int64_t> &shown, int64_t other_frames);

// The other video's clear changes of picture that the crossing off put on a half of their own.
struct ClearChanges {
    std::vector<int64_t> frame;   // of the other video
    std::vector<int64_t> half;    // of Source 1
    std::vector<double> distance; // the other video's time less Source 1's, seconds (to the ms)
};

struct CrossedOff {
    std::vector<int64_t> shown; // per half: the other video's frame
    double strays_halves = 0;   // how far the changes' distances stray from their neighbours' (97 of 100)
    double cost_factor = 1;     // what the file's own counting made of the costs
    ClearChanges changes;
};
// Crossed off, then again steadied by its own changes. `cost` as in cross_off.
// how: which crossing off it is, for its line ("free", "held to one distance")
CrossedOff cross_off_twice(const PlayedHalves &halves, const PictureTable &table, const std::vector<double> &cost,
                           const PictureMapSettings &settings, std::string_view how, std::vector<std::string> &log);

// One distance for the whole file: at every distance tried (a quarter of a half apart, 40 halves either way of
// the rough one) the sum over all halves of how badly the frame on screen at (the half's time + distance) fits.
// Times are whole numbers here (1/240000 s), and a frame that begins exactly at a time is on screen then.
struct OneDistance {
    double seconds = 0;
    int64_t alike = 1;         // how many distances next to each other fit exactly alike (the middle one is taken)
    double next_best_more = 0; // how much more the nearest distance outside those costs
};
OneDistance one_distance(const PlayedHalves &halves, const PictureTable &table);

// The whole of it.
struct PictureMap {
    std::vector<int64_t> first_half; // per frame of the other video: the half of Source 1 it begins on
    std::vector<int64_t> shown;      // per half: the other video's frame
    PlayedHalves halves;
    OneDistance distance;
    bool held_to_distance = false; // false when the file has parts
    int64_t frames_with_two_halves = 0;
    double strays_halves = 0;
    ClearChanges changes;
    // The other video's frames whose picture differs sharply from the one before (a change of scene, a hard
    // flash): by its own pictures alone, wherever they went on Source 1. A line that ends on one must end there.
    std::vector<int64_t> sharp_frames;
};
PictureMap map_pictures(const PictureTable &table, const PictureMapSettings &settings, std::vector<std::string> &log);

} // namespace vsg::analysis

#endif
