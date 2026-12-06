// Where in a seam the correction's edit goes (the app's own).
//
// The seam (stepping/seam.h) is the stretch of the source in which its
// delay changes. The edit has to fall inside it, and at a place where
// every track that gets the edit is quiet, the tracks of other languages
// too: an edit made in a silence is not heard, one made in sound is.
//
//   - Silence is put in (the delay grows): at the middle of the longest
//     stretch of the seam that is quiet in every track.
//   - Audio is taken out (the delay falls): the stretch taken out begins
//     at the edit's place and is as long as the fall; both its ends must
//     be quiet in every track and it must lie inside the seam. Of the
//     places that do, the one whose ends lie deepest in quiet is taken.
//
// A seam with no such place is not placed: the correction then fails for
// the source (the maintainer's ruling, 2026-12-06: a case to look at, not
// an edit made in sound), and what was heard in each track is said.

#ifndef VSG_STEPPING_PLACE_H
#define VSG_STEPPING_PLACE_H

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "stepping/seam.h"
#include "stepping/types.h"

namespace vsg::stepping {

struct PlaceSettings {
    double look_ms = 10.0;   // the audio round a millisecond whose level is taken
    double quiet_db = -70.0; // quiet: its level (RMS) is this or under
};

// One of the source's audio tracks: one channel, at the rate the seams
// were found at, from the file's start.
struct PlaceTrack {
    std::string label;
    std::span<const float> samples;
};

struct Placement {
    int64_t index = 0; // the seam's
    bool placed = false;
    std::string reason;       // when not: "no_seam", "no_quiet_place", "seam_too_short"
    double src_time_s = 0;    // the edit's place in the source's own time
    double correction_ms = 0; // over 0: that much silence put in; under 0: that much audio taken out from there on
    double quiet_from_s = 0;  // the quiet stretch (of every track) the place lies in
    double quiet_to_s = 0;
    // each track's quietest level in the seam (for a seam that is not placed: how far from quiet it was)
    std::vector<std::pair<std::string, double>> quietest_db;
};

// The placements as the places a correction is made of (what the edit list, the checks and a cuts file take).
// Only of placements that are all placed.
std::vector<SplicePoint> splice_points_of(std::span<const Seam> seams, std::span<const Placement> placements);

std::vector<Placement> place_edits(std::span<const Seam> seams, std::span<const PlaceTrack> tracks, int64_t rate,
                                   std::vector<std::string> &log, const PlaceSettings &settings = {});

} // namespace vsg::stepping

#endif
