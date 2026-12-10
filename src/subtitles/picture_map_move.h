// A track's lines moved onto an interlaced or telecined Source 1 by the picture
// map (src/analysis/picture_map.h): the third way of moving a track, beside
// one delay and a whole-frame shift (sync.h).
//
// Only times change. Each start and each end of a line that is no comment is
// looked up by itself: the frame of the other video that is on screen from
// that time, the half of a stored frame of Source 1 the map says that frame
// begins on, and a time written inside that half. Text, style, order and the
// number of lines are never touched; that is checked after the move.
//
// The time written is final. It is a whole number of the file's own unit
// (10 ms for ASS, 1 ms for SRT) inside the half: after the half before it has
// begun, at or before the half's own time, and as far before that as the
// line's time was before its frame in its own file (so a fade is as far on at
// the same picture), though never out of the half. A player that shows every
// half by itself (deinterlacing) then shows the line first on that half; one
// that shows whole stored frames, on the first frame that is all of the new
// picture. No rounding may follow: the file is written without a frame grid.
//
// A time the map does not cover (after the other video's last frame, or a
// frame that has no half of Source 1) takes the map's one distance instead,
// and the line is named in what comes back.

#ifndef VSG_SUBTITLES_PICTURE_MAP_MOVE_H
#define VSG_SUBTITLES_PICTURE_MAP_MOVE_H

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "subtitles/data.h"

namespace vsg::subtitles {

// The map as plain numbers (what analysis/picture_map_file.h writes).
struct PictureTimes {
    std::vector<double> half_time_s;  // per half of Source 1 as it plays
    std::vector<int64_t> half_frame;  // its stored frame
    std::vector<double> other_time_s; // per frame of the other video
    std::vector<int64_t> first_half;  // the half of Source 1 it begins on
    double distance_ms = 0;           // the other video's time less Source 1's, for the whole file
};

// Where one time of a line went.
struct MovedTime {
    double from_ms = 0, to_ms = 0;
    bool placed = false;              // by the map (else by the one distance)
    int64_t other_frame = -1;         // the other video's frame on screen from that time
    int64_t half = -1;                // the half of Source 1, as it plays
    int64_t frame = -1;               // its stored frame
    int64_t half_of_frame = 0;        // 0: the frame's first half shown, 1: its second, 2: its first shown again
    int64_t from_distance_halves = 0; // how many halves from where the one distance alone puts it
};

struct MovedLine {
    int64_t line = 0; // its place among the track's lines
    MovedTime start, end;
    int64_t longer_by_halves = 0; // its length on Source 1 less its own, in halves
    std::vector<std::string> flags;
};

struct PictureMapMove {
    std::vector<MovedLine> lines; // every line that is no comment
    int64_t moved = 0;
    int64_t not_placed = 0;      // times the map did not cover
    int64_t read_back_wrong = 0; // times that do not come out on the half given (must be 0)
    int64_t other_changes = 0;   // anything but a time that differs after the move (must be 0)
};

// unit_ms: what the file the track is written to can hold (10 for ASS, 1 for SRT).
PictureMapMove move_by_picture_map(Data &data, const PictureTimes &map, int64_t unit_ms);

// The move as a report (JSON): every line that was moved, with where its start and its end went. `data` is the
// track after the move; `about` goes in as it is (which map, which file).
std::string picture_map_report(const PictureMapMove &moved, const Data &data, const PictureTimes &map, int64_t unit_ms,
                               const std::vector<std::pair<std::string, std::string>> &about);

// The same for a person to read: what was found (`about`, a line each), the counts, the lines to look at, and
// every line with where its start and its end went.
std::string picture_map_report_text(const PictureMapMove &moved, const Data &data, const PictureTimes &map,
                                    int64_t unit_ms, const std::string &title,
                                    const std::vector<std::pair<std::string, std::string>> &about);

} // namespace vsg::subtitles

#endif
