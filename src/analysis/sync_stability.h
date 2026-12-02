// How steady a run's delays are. Port of the Python app's
// python/vsg_core/analysis/sync_stability.py.
//
// Even when every window rounds to the same whole millisecond, the delays
// as measured may wander. This looks at their spread (over the whole run, or
// inside each group of a stepped run) and names the windows that stand out;
// the result goes to the job's report.

#ifndef VSG_ANALYSIS_SYNC_STABILITY_H
#define VSG_ANALYSIS_SYNC_STABILITY_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "analysis/delay_selection.h"
#include "analysis/diagnosis.h"
#include "analysis/note.h"

namespace vsg::analysis {

// The settings the check reads, under the Python app's names and defaults.
struct StabilitySettings {
    bool sync_stability_enabled = true;
    double sync_stability_variance_threshold = 1.0; // ms between the lowest and the highest delay; 0: any at all
    int64_t sync_stability_min_windows = 3;
    std::string sync_stability_outlier_mode = "threshold"; // or "any": every window that differs from the first
    double sync_stability_outlier_threshold = 1.0;         // ms from the mean
};

// A window that stands out.
struct StabilityOutlier {
    std::optional<int64_t> cluster_id; // stepped runs
    int64_t chunk_index = 0;           // among the accepted windows, from 1
    std::optional<double> time_s;      // runs without steps
    double delay_ms = 0;
    double deviation_ms = 0;
};

// A group of a stepped run with windows that stand out.
struct ClusterIssue {
    int64_t cluster_id = 0;
    double mean_delay = 0;
    double variance = 0;
    int64_t outlier_count = 0;
};

// The record for the report. Rounded values are to four decimals.
struct SyncStability {
    std::string source;
    bool variance_detected = false;
    std::optional<std::string> reason; // "insufficient_chunks": nothing else but chunk_count is filled in
    double max_variance_ms = 0;
    std::optional<double> std_dev_ms, mean_delay_ms, min_delay_ms, max_delay_ms; // runs without steps
    int64_t chunk_count = 0;
    int64_t outlier_count = 0;
    std::vector<StabilityOutlier> outliers; // the first ten
    int64_t cluster_count = 0;
    bool is_stepping = false;
    std::vector<ClusterIssue> cluster_issues; // stepped runs
};

struct StabilityResult {
    std::optional<SyncStability> stability; // empty: switched off, or too few windows
    std::vector<Note> log;
};

// stepping_clusters: the groups of a stepped run (Diagnosis::cluster_details);
// with fewer than two the run is looked at as a whole.
StabilityResult analyze_sync_stability(std::span<const WindowResult> results, std::string_view source_key,
                                       const StabilitySettings &settings,
                                       std::span<const ClusterDiagnostic> stepping_clusters = {});

} // namespace vsg::analysis

#endif
