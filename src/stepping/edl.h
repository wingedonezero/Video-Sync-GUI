// From the groups of delays to the edit list: where one group ends and the
// next begins (a transition zone), a small group the settings threw out
// given back when a chapter mark says there is a real part there, and, once
// the place to cut in each zone is known, the list of pieces with their
// delays. Port of python/vsg_core/correction/stepping/edl_builder.py and of
// the few rules beside it in run.py (which group the list starts from, the
// source's chapter marks).
//
// The log lines are the Python app's; they are added to `log`.

#ifndef VSG_STEPPING_EDL_H
#define VSG_STEPPING_EDL_H

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "stepping/types.h"

namespace vsg::stepping {

// The zones between neighbouring groups, in the order of time.
//
// valid_cluster_ids: the groups that passed the analysis' checks
// (Diagnosis::valid_clusters), in its order; a group the data does not have
// is passed over. Fewer than two leave nothing to do.
//
// Noise recovery (when it is on and there are both windows in no group and
// chapter marks): those windows are grouped by delay (within 5 ms of the
// group's running mean); the largest group of two or more whose mean place,
// brought to the source's time by the first group's delay, lies within 10 s
// of a chapter mark, and whose delay is 5 ms or more from the last group's,
// gives one more zone, from the last group's end to that group's first
// window. Only one is given back (it is the short last part of an episode
// as a rule), and it is put last whatever its place.
std::vector<TransitionZone> find_transition_zones(const SteppingData &data, std::span<const int64_t> valid_cluster_ids,
                                                  bool noise_recovery_enabled, std::span<const double> chapter_times,
                                                  std::vector<std::string> &log);

// The source's chapter marks from what `ffprobe -v error -show_chapters -of
// json` printed: each chapter's start in seconds. Nothing when there are
// none or the text cannot be read (noise recovery is then not tried).
std::vector<double> chapter_times_of(std::string_view ffprobe_json, std::vector<std::string> &log);

// The delay the edit list starts from: that of the group that begins first
// (of every group of the data, the checked and the others alike). Nothing
// when the data has no group.
struct Anchor {
    Ms delay{0};
    double raw = 0;
};
std::optional<Anchor> anchor_of(const SteppingData &data);

// A place to cut: from src2_time_s on (the source's own time) the delay is
// delay_after_ms.
struct Cut {
    double src2_time_s = 0;
    double delay_after_ms = 0;  // rounded to whole milliseconds for the entry's delay
    double delay_after_raw = 0; // the entry's delay with its fraction (the Python job hands over the same number)
};

// Places to cut from a file: {"cuts": [{"src2_time_s": 601.5,
// "delay_after_ms": 1159.9}, ...]} (what `vsg stepping edits` is given, and
// what the parts that find the places write).
Result<std::vector<Cut>> parse_cuts(std::string_view text);

// The edit list: an entry at 0 with the anchor's delay, then one for every
// cut, by time.
std::vector<Segment> build_segments(const Anchor &anchor, std::span<const Cut> cuts, std::vector<std::string> &log);

} // namespace vsg::stepping

#endif
