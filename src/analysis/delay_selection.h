// Choosing one delay from the many a correlation run measures. Port of the
// Python app's python/vsg_core/analysis/delay_selection.py and of the two
// types it works with (python/vsg_core/analysis/types.py).
//
// A run gives one result per window of audio: the delay measured there, how
// good the match was, and whether it passed the threshold. The selection
// modes reduce the accepted ones to a single delay, both rounded to whole
// milliseconds (for mkvmerge) and unrounded (for subtitles, and for audio
// that takes the delay to the sample).
//
// The functions give their log lines back with the answer; nothing is logged
// from here.

#ifndef VSG_ANALYSIS_DELAY_SELECTION_H
#define VSG_ANALYSIS_DELAY_SELECTION_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base/log.h"
#include "base/msg.h"
#include "base/types.h"

namespace vsg::analysis {

// What correlating one window of audio gave. (Python: ChunkResult.)
struct WindowResult {
    Ms delay{0};             // the delay rounded to whole milliseconds
    double raw_delay_ms = 0; // the delay as measured
    double match_pct = 0;    // how good the match was, 0 to 100
    double start_s = 0;      // where in the file the window is, in seconds
    bool accepted = false;   // the match reached the threshold
};

// The delay chosen for a source.
struct DelayCalculation {
    Ms rounded{0};                // for mkvmerge
    double raw_ms = 0;            // unrounded
    std::string selection_method; // "mode", "average", "first stable", ...
    int64_t accepted_windows = 0;
    int64_t total_windows = 0;
};

// The settings the selection reads, with the Python app's defaults.
struct DelaySettings {
    double min_accepted_pct = 5.0;
    double first_stable_early_pct = 15.0;
    double early_cluster_early_pct = 15.0;
    double early_cluster_min_presence_pct = 10.0;
};

// A line for the log, with its level and, for a warning or an error, its number.
struct Note {
    LogLevel level = LogLevel::Info;
    Msg code = Msg::None;
    std::string text;
};

// The delay that rules the early part of the file: the most common rounded
// delay among the first early_pct percent of accepted windows, when at least
// 60 percent of them agree on it (within 1 ms); then the mean of every
// matching window's raw delay over the whole file. Empty when there is none.
struct FirstStable {
    std::optional<double> raw;
    std::optional<int64_t> rounded;
    std::vector<Note> log;
};
FirstStable find_first_stable_segment_delay(std::span<const WindowResult> results, const DelaySettings &settings,
                                            std::optional<double> override_early_pct = std::nullopt);

// The final delay by the mode chosen: "Mode (Most Common)" (also for any
// name not known), "Mode (Clustered)", "Mode (Early Cluster)", "First
// Stable", "Average". Empty when too few windows were accepted.
struct Selected {
    std::optional<DelayCalculation> delay;
    std::vector<Note> log;
};
Selected calculate_delay(std::span<const WindowResult> results, const DelaySettings &settings, std::string_view delay_mode,
                         std::string_view role_tag);

} // namespace vsg::analysis

#endif
