// Where a stepped source's delay against Source 1 really changes, found in
// the audio itself (the app's own; the Python app has no such step).
//
// The analysis says that the delay changes and between which two of its
// windows, but its windows are many seconds long, so the time it reports
// is late by up to about half a window. Here the stretch round that time
// is gone through millisecond by millisecond: the few milliseconds of the
// source's audio round each one are held against Source 1's at the delay
// before the step and at the delay after it (both known from the
// analysis). A millisecond is sure of one of them when the audio is alike
// there and clearly less alike at the other; where the source is quiet it
// says nothing, for silence fits anywhere.
//
// The seam is what lies between the last millisecond sure of "before" and
// the first sure of "after": the edit of the correction has to fall there.
// Nothing is pieced together of windows side by side: every millisecond
// has its own look, and the looks overlap.

#ifndef VSG_STEPPING_SEAM_H
#define VSG_STEPPING_SEAM_H

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "stepping/types.h"

namespace vsg::stepping {

struct SeamSettings {
    double before_s = 25.0;  // how far before the analysis' stretch the scan begins
    double after_s = 8.0;    // and how far after it it ends
    double look_ms = 10.0;   // the audio round a millisecond that is compared
    double alike = 0.9;      // how alike (1: the same signal) the audio must be at a delay to be at it
    double margin = 0.15;    // and how much less alike at the other delay
    double quiet_db = -70.0; // a look quieter than this (RMS) says nothing
};

struct Seam {
    int64_t index = 0; // from 1, the analysis' stretches in order
    double delay_before_ms = 0;
    double delay_after_ms = 0;
    bool found = false;
    std::string reason;       // when not found: "audio_short", "no_before", "no_after"
    double before_end_s = 0;  // the source's own time: surely at the delay before up to here
    double after_start_s = 0; // and surely at the delay after from here
    double quiet_ms = 0;      // how much of what lies between is quiet
    double loudest_db = 0;    // the loudest look between (RMS); -inf-like low when nothing lies between
    int64_t stray = 0;        // milliseconds sure of the wrong side of the seam
};

// ref: Source 1's audio, src: the source's; both one channel at `rate`,
// each from its file's start. The zones are the analysis' (Source 1's
// time). What is found is also said in `log`.
std::vector<Seam> find_seams(std::span<const float> ref, std::span<const float> src, int64_t rate,
                             std::span<const TransitionZone> zones, std::vector<std::string> &log,
                             const SeamSettings &settings = {});

} // namespace vsg::stepping

#endif
