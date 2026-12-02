#include "analysis/dense.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string_view>
#include <utility>

#include "base/crmath.h"
#include "base/npmath.h"
#include "base/pytext.h"

namespace vsg::analysis {

namespace {

Note info(std::string text) {
    return {LogLevel::Info, Msg::None, std::move(text)};
}

std::unexpected<Error> invalid(std::string text) {
    return fail(Msg::AnalysisInputInvalid, std::move(text));
}

// int(round(x)): a half to the even neighbour. Empty when Python raises
// (not a number, infinite) or the value is beyond any real sample count.
bool rounded(double x, int64_t &out) {
    if (!std::isfinite(x) || std::fabs(x) >= 4e18) return false;
    out = py::round_half_even(x);
    return true;
}

// Python's floor division of two whole numbers, b above 0.
int64_t floor_div(int64_t a, int64_t b) {
    return a / b - ((a % b != 0 && a < 0) ? 1 : 0);
}

const std::string kRule(70, '=');

float rms_with(std::span<const float> samples, std::vector<float> &squares) {
    squares.resize(samples.size());
    for (size_t i = 0; i < samples.size(); i++) squares[i] = samples[i] * samples[i];
    // numpy.mean of 32-bit values: its sum, in 32 bits, over the count as a 32-bit value
    const float mean = np::sum(std::span<const float>(squares)) / static_cast<float>(samples.size());
    return std::sqrt(mean);
}

double level_of(float level) {
    // (numpy compares the 32-bit level with 1e-12 brought to 32 bits)
    if (level < static_cast<float>(1e-12)) return -120.0;
    return 20.0 * cr::log10(static_cast<double>(level));
}

// The three lines that open one method's pass.
void add_header(std::vector<Note> &log, Method method, const JobPlan &plan) {
    const WindowPlan &w = plan.windows;
    log.push_back(info(std::format("[Dense Correlation] {}", method_name(method))));
    log.push_back(
        info(std::format("  Window: {}s, Hop: {}s, Range: {:.0f}%-{:.0f}% ({:.1f}s - {:.1f}s)",
                         py::repr_float(plan.window_s), py::repr_float(plan.hop_s), plan.start_pct, plan.end_pct,
                         py::int_true_divide(w.scan_start, w.rate), py::int_true_divide(w.scan_end, w.rate))));
    log.push_back(info(std::format("  Total windows: {}", w.total_positions)));
}

Result<Method> resolve_method(const CorrelationSettings &settings, bool source_separated) {
    const std::string &name =
        source_separated ? settings.correlation_method_source_separated : settings.correlation_method;
    if (name.find("Standard Correlation") != std::string::npos || name.find("SCC") != std::string::npos)
        return Method::Scc;
    for (int m = 0; m < kMethodCount; m++)
        if (name == method_name(static_cast<Method>(m))) return static_cast<Method>(m);
    return invalid(std::format("unknown correlation method {}", py::repr_str(name)));
}

} // namespace

const char *method_name(Method method) {
    switch (method) {
    case Method::Scc: return "Standard Correlation (SCC)";
    case Method::GccPhat: return "Phase Correlation (GCC-PHAT)";
    case Method::Onset: return "Onset Detection";
    case Method::GccScot: return "GCC-SCOT";
    case Method::GccWhiten: return "Whitened Cross-Correlation";
    case Method::Spectrogram: return "Spectrogram Correlation";
    }
    return "";
}

const char *method_id(Method method) {
    switch (method) {
    case Method::Scc: return "scc";
    case Method::GccPhat: return "gcc_phat";
    case Method::Onset: return "onset";
    case Method::GccScot: return "gcc_scot";
    case Method::GccWhiten: return "gcc_whiten";
    case Method::Spectrogram: return "spectrogram";
    }
    return "";
}

Result<WindowPlan> plan_windows(int64_t ref_samples, int64_t tgt_samples, int64_t rate, double window_s, double hop_s,
                                double start_pct, double end_pct) {
    if (rate <= 0 || ref_samples < 0 || tgt_samples < 0)
        return invalid("the audio's length or sample rate is not valid");
    WindowPlan plan;
    plan.rate = rate;
    const double sr = static_cast<double>(rate);
    if (!rounded(window_s * sr, plan.window_samples) || !rounded(hop_s * sr, plan.hop_samples))
        return invalid("the window or the hop is not a number of samples");
    const int64_t min_len = std::min(ref_samples, tgt_samples);
    const double duration_s = py::int_true_divide(min_len, rate);
    if (!rounded(duration_s * (start_pct / 100.0) * sr, plan.scan_start) ||
        !rounded(duration_s * (end_pct / 100.0) * sr, plan.scan_end))
        return invalid("the scan range is not a number of samples");
    plan.scan_end = std::min(plan.scan_end, min_len);
    // The Python app divides by a hop of nothing, and reads odd pieces of the
    // audio for the other two; none is a run anyone meant.
    if (plan.window_samples <= 0) return invalid("the correlation window is shorter than one sample");
    if (plan.hop_samples <= 0) return invalid("the step between windows is shorter than one sample");
    if (plan.scan_start < 0) return invalid("the scan range starts before the audio");
    plan.samples = min_len;
    plan.total_positions =
        std::max<int64_t>(0, floor_div(plan.scan_end - plan.scan_start - plan.window_samples, plan.hop_samples) + 1);
    return plan;
}

float rms(std::span<const float> samples) {
    std::vector<float> squares;
    return rms_with(samples, squares);
}

double level_db(std::span<const float> samples) {
    return level_of(rms(samples));
}

bool is_silent(std::span<const float> samples, double threshold_db) {
    return level_db(samples) < threshold_db;
}

ActiveWindows find_active_windows(std::span<const float> ref, std::span<const float> tgt, const WindowPlan &plan,
                                  double threshold_db) {
    ActiveWindows out;
    std::vector<float> squares;
    const size_t window = static_cast<size_t>(plan.window_samples);
    for (int64_t pos = plan.scan_start; pos + plan.window_samples <= plan.scan_end; pos += plan.hop_samples) {
        const size_t at = static_cast<size_t>(pos);
        const bool silent = level_of(rms_with(ref.subspan(at, window), squares)) < threshold_db ||
                            level_of(rms_with(tgt.subspan(at, window), squares)) < threshold_db;
        if (silent)
            out.silent++;
        else
            out.starts.push_back(pos);
    }
    return out;
}

std::vector<WindowResult> window_results(const WindowPlan &plan, std::span<const int64_t> starts,
                                         const MethodValues &values, double min_match) {
    std::vector<WindowResult> out;
    out.reserve(starts.size());
    const double half_window = py::int_true_divide(plan.window_samples, 2);
    for (size_t i = 0; i < starts.size(); i++) {
        WindowResult r;
        r.raw_delay_ms = values.delay_ms[i];
        r.delay = Ms{py::round_half_even(r.raw_delay_ms)};
        r.match_pct = values.confidence[i];
        r.start_s = (static_cast<double>(starts[i]) + half_window) / static_cast<double>(plan.rate);
        r.accepted = r.match_pct >= min_match;
        out.push_back(r);
    }
    return out;
}

Note dense_progress_line(int64_t done, int64_t total, double elapsed_s) {
    const double pct = total > 0 ? py::int_true_divide(done, total) * 100 : 100.0;
    const double rate = elapsed_s > 0 ? static_cast<double>(done) / elapsed_s : 0.0;
    const double eta = rate > 0 ? static_cast<double>(total - done) / rate : 0.0;
    return info(std::format("  [{:5.1f}%] {}/{} ({:.0f}/s, ETA {:.0f}s)", pct, done, total, rate, eta));
}

Result<JobPlan> plan_job(std::span<const float> ref, std::span<const float> tgt, int64_t rate,
                         const CorrelationSettings &settings, bool source_separated, bool multi_corr, double start_pct,
                         double end_pct) {
    JobPlan plan;
    plan.window_s = settings.dense_window_s;
    plan.hop_s = settings.dense_hop_s;
    plan.start_pct = start_pct;
    plan.end_pct = end_pct;
    plan.scc_peak_fit = settings.audio_peak_fit;
    plan.summary = {settings.dense_outlier_threshold_ms, settings.detection_dbscan_epsilon_ms,
                    settings.detection_dbscan_min_samples_pct};
    if (multi_corr) {
        for (int m = 0; m < kMethodCount; m++)
            if (settings.multi_corr[m]) plan.methods.push_back(static_cast<Method>(m));
        if (plan.methods.empty())
            plan.log.push_back(info("[MULTI-CORRELATION] No methods enabled, falling back to single method"));
        else
            plan.multi = true;
    }
    if (!plan.multi) {
        const auto method = resolve_method(settings, source_separated);
        if (!method) return std::unexpected(method.error());
        plan.methods = {*method};
    }
    const auto windows = plan_windows(static_cast<int64_t>(ref.size()), static_cast<int64_t>(tgt.size()), rate,
                                      plan.window_s, plan.hop_s, start_pct, end_pct);
    if (!windows) return std::unexpected(windows.error());
    plan.windows = *windows;
    plan.active = find_active_windows(ref, tgt, plan.windows, settings.dense_silence_threshold_db);
    if (plan.multi)
        plan.log.push_back(
            info(std::format("\n[MULTI-CORRELATION] Running {} methods (dense sliding window)", plan.methods.size())));
    else
        add_header(plan.log, plan.methods[0], plan);
    return plan;
}

JobResult finish_job(const JobPlan &plan, std::span<const MethodValues> values, double min_match, double elapsed_s) {
    JobResult out;
    out.selected = plan.methods[0];
    const int64_t active = static_cast<int64_t>(plan.active.starts.size());
    const int64_t windows = active + plan.active.silent;
    const Note done = info(std::format("  Done: {} active + {} silence = {} windows in {:.1f}s ({:.0f} windows/s)",
                                       active, plan.active.silent, windows, elapsed_s,
                                       static_cast<double>(windows) / std::max(elapsed_s, 0.001)));
    for (size_t m = 0; m < plan.methods.size(); m++) {
        if (plan.multi) {
            out.log.push_back(info("\n" + kRule));
            out.log.push_back(info(std::format("  MULTI-CORRELATION: {}", method_name(plan.methods[m]))));
            out.log.push_back(info(kRule));
            add_header(out.log, plan.methods[m], plan);
        }
        out.by_method.push_back(window_results(plan.windows, plan.active.starts, values[m], min_match));
        out.log.push_back(done);
        const WindowPlan &w = plan.windows;
        std::vector<Note> summary =
            dense_summary(out.by_method.back(), plan.active.silent, method_name(plan.methods[m]),
                          py::int_true_divide(w.samples, w.rate), py::int_true_divide(w.scan_start, w.rate),
                          py::int_true_divide(w.scan_end, w.rate), plan.summary);
        out.log.insert(out.log.end(), summary.begin(), summary.end());
    }
    if (!plan.multi) return out;

    // How the methods compare, one line each.
    out.log.push_back(info("\n" + kRule));
    out.log.push_back(info("  MULTI-CORRELATION SUMMARY (Dense)"));
    out.log.push_back(info(kRule));
    for (size_t m = 0; m < plan.methods.size(); m++) {
        std::vector<double> delays, matches;
        for (const WindowResult &r : out.by_method[m]) {
            if (!r.accepted) continue;
            delays.push_back(r.raw_delay_ms);
            matches.push_back(r.match_pct);
        }
        const char *name = method_name(plan.methods[m]);
        if (delays.empty()) {
            out.log.push_back(info(std::format("  {}: NO ACCEPTED WINDOWS", name)));
            continue;
        }
        const double median = np::median(delays);
        int64_t outliers = 0;
        for (double d : delays) outliers += std::fabs(d - median) > 50.0 ? 1 : 0;
        out.log.push_back(
            info(std::format("  {}: {:+.3f}ms median | std={:.3f}ms | conf={:.1f}% | accepted={}/{} | outliers={}",
                             name, median, np::std(delays), py::sum(matches) / static_cast<double>(matches.size()),
                             delays.size(), out.by_method[m].size(), outliers)));
    }
    out.log.push_back(info(kRule + "\n"));
    out.log.push_back(
        info(std::format("[MULTI-CORRELATION] Using '{}' results for delay calculation", method_name(out.selected))));
    return out;
}

} // namespace vsg::analysis
