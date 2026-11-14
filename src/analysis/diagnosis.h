// What kind of sync problem a run's results show. Port of the Python app's
// python/vsg_core/analysis/drift_detection.py (diagnose_audio_issue).
//
// One delay for the whole file is the ordinary case. Two others are looked
// for:
//   - drift: the delay grows steadily (a straight line over time), as when
//     one source runs a little faster. PAL drift is the particular rate of
//     film sped up to 25 frames per second;
//   - stepping: the delays fall into groups (dbscan.h), each a stretch of
//     the file with its own delay, as when something was cut or added
//     between two releases. Each group is checked for size, length and
//     match quality before stepping is accepted.
//
// The line through the delays is fitted with the plain formulas for a
// straight line and its fit (sums taken in order). The Python app has numpy
// solve the same problem through LAPACK, whose last digits depend on the
// machine's maths library; the two differ in digits far past those logged.

#ifndef VSG_ANALYSIS_DIAGNOSIS_H
#define VSG_ANALYSIS_DIAGNOSIS_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "analysis/delay_selection.h"
#include "analysis/note.h"

namespace vsg::analysis {

// The settings the diagnosis reads, under the Python app's names and defaults.
struct DiagnosisSettings {
    double detection_dbscan_epsilon_ms = 20.0;
    double detection_dbscan_min_samples_pct = 1.5;
    double dense_window_s = 10.0;
    double drift_detection_r2_threshold = 0.90;
    double drift_detection_r2_threshold_lossless = 0.95;
    double drift_detection_slope_threshold_lossy = 0.7;
    double drift_detection_slope_threshold_lossless = 0.2;
    std::string stepping_correction_mode = "full"; // full, filtered, strict, disabled
    std::string stepping_quality_mode = "normal";  // strict, normal, lenient, custom
    double stepping_min_cluster_percentage = 5.0;  // these four: the "custom" quality mode
    double stepping_min_cluster_duration_s = 20.0;
    double stepping_min_match_quality_pct = 85.0;
    int64_t stepping_min_total_clusters = 2;
    std::string stepping_filtered_fallback = "nearest"; // nearest, interpolate, uniform, skip, reject
    bool stepping_diagnostics_verbose = true;
};

struct ValidationCheck {
    bool passed = false;
    double value = 0;
    double threshold = 0;
    std::string label;
};

// One group of delays against the quality thresholds.
struct ClusterValidation {
    bool valid = false;
    ValidationCheck percentage, duration, match_quality; // in the order they are logged
    int64_t passed_count = 0;
    int64_t total_checks = 3;
    int64_t cluster_size = 0;
    double cluster_percentage = 0;
    double cluster_duration_s = 0;
    double avg_match_quality = 0;
    double min_match_quality = 0;
    double time_start = 0, time_end = 0; // first window's place to the last one's plus a window
};

// What a group is made of.
struct ClusterDiagnostic {
    int64_t cluster_id = 0;
    double mean_delay_ms = 0;
    double std_delay_ms = 0;
    int64_t chunk_count = 0;
    std::vector<int64_t> chunk_numbers; // the accepted windows in it, counted from 1
    std::vector<double> raw_delays;
    double time_start = 0, time_end = 0; // its first and last window's place
    double mean_match_pct = 0;
    double min_match_pct = 0;
};

enum class DiagnosisKind { Uniform, PalDrift, LinearDrift, Stepping };
const char *diagnosis_name(DiagnosisKind kind); // "UNIFORM", "PAL_DRIFT", "LINEAR_DRIFT", "STEPPING"

// Groups by label, in the order the labels first appear among the windows
// (the Python app's dict order), each with its accepted windows' numbers
// from 0.
using ClusterMembers = std::vector<std::pair<int64_t, std::vector<int64_t>>>;

struct Diagnosis {
    DiagnosisKind kind = DiagnosisKind::Uniform;
    double rate = 0; // drift: ms of delay gained per second
    // stepping:
    int64_t cluster_count = 0;
    std::vector<ClusterDiagnostic> cluster_details; // by rising delay
    ClusterMembers valid_clusters, invalid_clusters;
    std::vector<std::pair<int64_t, ClusterValidation>> validation_results;
    std::string correction_mode = "full";
    std::optional<std::string> fallback_mode;
    std::vector<std::pair<double, double>> noise_points; // (place in s, delay in ms) of windows in no group
    std::vector<Note> log;
};

// framerate: the reference video's average frames per second (0 when not
// known). codec_id: the codec of the audio track being synced, for how
// strict the drift test is (lossless codecs get tighter limits).
Diagnosis diagnose_audio_issue(std::span<const WindowResult> results, const DiagnosisSettings &settings, double framerate,
                               std::string_view codec_id);

// The straight line through (x, y) by least squares: slope and intercept.
struct Line {
    double slope = 0;
    double intercept = 0;
};
Line fit_line(std::span<const double> x, std::span<const double> y);
// How well two series go together: their correlation, -1 to 1 (not a
// number when one of them does not vary), and its square.
double correlation(std::span<const double> a, std::span<const double> b);
double r_squared(std::span<const double> a, std::span<const double> b);

} // namespace vsg::analysis

#endif
