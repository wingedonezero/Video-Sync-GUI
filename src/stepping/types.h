// What stepping correction works with. A source is "stepped" when its delay
// against Source 1 is not one number but changes at a few places (a few
// frames more or fewer between two parts of an episode). The analysis finds
// that (analysis/diagnosis.h); the correction cuts the source's audio at
// those places and puts each piece at its own delay.
//
// Port of the types of python/vsg_core/correction/stepping/types.py that the
// first part needs (the analysis' data kept, the places where the delay
// changes, the edit list); the others come with the parts that fill them.
//
// Two time lines are spoken of: Source 1's ("ref") and the stepped source's
// own ("src2"). timeline.h goes from one to the other.

#ifndef VSG_STEPPING_TYPES_H
#define VSG_STEPPING_TYPES_H

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "analysis/delay_selection.h"
#include "analysis/diagnosis.h"
#include "base/types.h"

namespace vsg::stepping {

// One entry of the edit list: from start_s on (the source's own time), the
// source's delay is this. (Python: AudioSegment; its drift rate, which only
// the disconnected drift correction set, is not carried.)
struct Segment {
    double start_s = 0;
    double end_s = 0;     // the Python app sets it to start_s and reads it nowhere
    Ms delay{0};          // the delay rounded to whole milliseconds
    double delay_raw = 0; // the delay with its fraction: what the audio and the subtitles are moved by
};

// What the analysis found of a stepped source, as it is kept for the
// correction: every window's result and the groups of delays.
struct SteppingData {
    std::string source_key; // "Source 2"
    int64_t track_id = 0;   // the track that was correlated
    std::vector<analysis::WindowResult> windows;
    std::vector<analysis::ClusterDiagnostic> clusters;
    std::vector<std::pair<double, double>> noise_points; // (place in s, delay in ms) of windows in no group
};

// The stretch of Source 1's time between the last window of one group and
// the first of the next: the delay changes somewhere in it.
struct TransitionZone {
    double ref_start_s = 0;
    double ref_end_s = 0;
    double delay_before_ms = 0;
    double delay_after_ms = 0;
    double correction_ms = 0; // delay_after - delay_before
};

} // namespace vsg::stepping

#endif
