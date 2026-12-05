// The correlation run over a whole file: which windows of the two signals
// are compared, which of them are skipped as silence, and what the delays
// the GPU worker measures become. Port of the Python app's
// python/vsg_core/analysis/correlation/dense.py, dense_runner.py and run.py.
//
// A window of 10 s is taken every 2 s across the file (both from settings).
// A window in which either signal is silent is skipped. For the others the
// GPU worker (vsg-gpu correlate, src/gpu/correlate.h) gives a delay and a
// confidence per method; this module rounds the delay to whole milliseconds
// and marks the window accepted when the confidence reaches the threshold.
//
// The work is split in two around the worker, so that everything here runs
// without a GPU: plan_job says which windows to correlate and with which
// methods, finish_job takes the worker's values. The log lines of both, one
// after the other, are the Python app's.

#ifndef VSG_ANALYSIS_DENSE_H
#define VSG_ANALYSIS_DENSE_H

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "analysis/delay_selection.h"
#include "analysis/note.h"
#include "base/error.h"

namespace vsg::analysis {

// The correlation methods, in the order the Python app lists them.
enum class Method { Scc, GccPhat, Onset, GccScot, GccWhiten, Spectrogram };
inline constexpr int kMethodCount = 6;

// The name shown in settings and logs ("Phase Correlation (GCC-PHAT)").
const char *method_name(Method method);
// The name the GPU worker knows it by ("gcc_phat").
const char *method_id(Method method);

// The settings a run reads, under the Python app's names and defaults.
struct CorrelationSettings {
    double dense_window_s = 10.0;
    double dense_hop_s = 2.0;
    double dense_silence_threshold_db = -60.0;
    std::string correlation_method = "Phase Correlation (GCC-PHAT)";
    std::string correlation_method_source_separated = "Phase Correlation (GCC-PHAT)";
    double dense_outlier_threshold_ms = 50.0;      // the summary: how far from the median counts as an outlier
    double detection_dbscan_epsilon_ms = 20.0;     // the summary's groups of delays (dbscan.h)
    double detection_dbscan_min_samples_pct = 1.5; // ... and how many windows, in percent, make a group
    bool audio_peak_fit = false;                   // SCC only
    // which methods a multi-method run uses, by Method
    bool multi_corr[kMethodCount] = {true, true, false, false, false, false};
};

// Where the windows are, in samples.
struct WindowPlan {
    int64_t rate = 0;
    int64_t window_samples = 0;
    int64_t hop_samples = 0;
    int64_t scan_start = 0; // the first window starts here
    int64_t scan_end = 0;   // no window reaches past this
    int64_t total_positions = 0;
    int64_t samples = 0; // the shorter signal's length
};

// The windows for two signals of these lengths: window_s long, every hop_s,
// between start_pct and end_pct of the shorter one. AnalysisInputInvalid for
// a window or a hop of no samples, or a start before the file's.
Result<WindowPlan> plan_windows(int64_t ref_samples, int64_t tgt_samples, int64_t rate, double window_s, double hop_s,
                                double start_pct, double end_pct);

// The level numpy gives for sqrt(mean(samples * samples)), worked out in
// 32-bit floats as there.
float rms(std::span<const float> samples);

// A window is silent when its level in dB (20 log10 of the rms; -120 below
// an rms of 1e-12) is under the threshold. The Python app takes that log in
// 32 bits with numpy's own routine, which is not exact and differs between
// CPUs; here it is the exact log of the same rms, in 64 bits.
double level_db(std::span<const float> samples);
bool is_silent(std::span<const float> samples, double threshold_db);

// The windows where neither signal is silent, and how many were skipped.
struct ActiveWindows {
    std::vector<int64_t> starts; // first sample of each
    int64_t silent = 0;
};
ActiveWindows find_active_windows(std::span<const float> ref, std::span<const float> tgt, const WindowPlan &plan,
                                  double threshold_db);

// What the worker measured for the active windows, one value per window.
struct MethodValues {
    std::vector<double> delay_ms;
    std::vector<double> confidence; // not a number is possible; such a window is not accepted
};

// One result per active window: the delay rounded to whole milliseconds (a
// half to the even one), the window's middle as its place in the file, and
// accepted when the confidence is at least min_match.
std::vector<WindowResult> window_results(const WindowPlan &plan, std::span<const int64_t> starts,
                                         const MethodValues &values, double min_match);

// The summary the Python app logs after a method's pass over the file: what
// kind of result it is at a glance, how much of the file it covers, how the
// windows agree, the spread of the delays and of the confidence, the most
// common delays, and, when the delays fall into groups (a step in the
// audio), the groups and where one gives way to the next.
struct SummarySettings {
    double outlier_threshold_ms = 50.0;
    double dbscan_epsilon_ms = 20.0;
    double dbscan_min_samples_pct = 1.5;
};
std::vector<Note> dense_summary(std::span<const WindowResult> results, int64_t silence_count,
                                std::string_view method_name, double file_duration_s, double scan_start_s,
                                double scan_end_s, const SummarySettings &settings);

// The line the Python app logs every 5 s of a long run:
// "  [ 42.0%] 300/714 (60/s, ETA 7s)".
Note dense_progress_line(int64_t done, int64_t total, double elapsed_s);

// What to ask the worker for.
struct JobPlan {
    std::vector<Method> methods; // one, or every enabled one of a multi-method run
    bool multi = false;
    bool scc_peak_fit = false;
    WindowPlan windows;
    ActiveWindows active;
    double window_s = 0, hop_s = 0, start_pct = 0, end_pct = 0; // as asked, for the log
    SummarySettings summary;
    std::vector<Note> log; // the lines up to the correlation itself
};

// source_separated: the method comes from the setting for separated audio.
// multi_corr: run every enabled method (falls back to the single one when
// none is enabled). AnalysisInputInvalid for a method name not known, and as
// plan_windows.
Result<JobPlan> plan_job(std::span<const float> ref, std::span<const float> tgt, int64_t rate,
                         const CorrelationSettings &settings, bool source_separated, bool multi_corr, double start_pct,
                         double end_pct);

struct JobResult {
    Method selected = Method::GccPhat;                // whose results the delay is chosen from: the first
    std::vector<std::vector<WindowResult>> by_method; // in the order of the plan's methods
    std::vector<Note> log;                            // the lines after the correlation
};

// values: one entry per method of the plan. elapsed_s: how long the run
// took, for the log.
JobResult finish_job(const JobPlan &plan, std::span<const MethodValues> values, double min_match, double elapsed_s);

} // namespace vsg::analysis

#endif
