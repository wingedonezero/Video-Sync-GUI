#include "stepping/verify.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "base/npmath.h"
#include "base/pytext.h"
#include "stepping/edits.h"

namespace vsg::stepping {

namespace {

// Python's int() of a float: toward zero.
int64_t whole_part(double x) {
    if (!std::isfinite(x)) return 0;
    return static_cast<int64_t>(std::trunc(std::clamp(x, -9.0e18, 9.0e18)));
}

double energy(std::span<const double> w) {
    std::vector<double> squares(w.size());
    for (size_t i = 0; i < w.size(); ++i) squares[i] = w[i] * w[i];
    return np::sum(std::span<const double>(squares));
}

// _format_mark
std::string mark(double lag_ms, double conf_pct, double lag_tolerance_ms, double conf_threshold) {
    if (std::fabs(lag_ms) < lag_tolerance_ms && conf_pct > conf_threshold) return "✓";
    if (conf_pct > 10.0) return std::format("✗ {:+.0f}ms", lag_ms);
    return "~ low conf";
}

} // namespace

LagResult xcorr_lag(std::span<const double> w1, std::span<const double> w2, int64_t sample_rate,
                    double search_radius_s) {
    if (w1.empty() || w2.empty()) return {};
    const int64_t n1 = static_cast<int64_t>(w1.size()), n2 = static_cast<int64_t>(w2.size());
    const int64_t search = whole_part(search_radius_s * static_cast<double>(sample_rate));
    // scipy's correlate(w1, w2, "full"): entry k is the sum over n of w1[n + k - (len(w2) - 1)] * w2[n]
    const int64_t center = n2 - 1;
    const int64_t ss = std::max<int64_t>(0, center - search);
    const int64_t se = std::min<int64_t>(n1 + n2 - 1, center + search);
    if (ss >= se) return {};
    int64_t peak = ss;
    double peak_value = 0, peak_abs = -1;
    for (int64_t k = ss; k < se; ++k) {
        const int64_t lag = k - center;
        const int64_t from = std::max<int64_t>(0, -lag), to = std::min<int64_t>(n2, n1 - lag);
        double sum = 0;
        for (int64_t n = from; n < to; ++n) sum += w1[static_cast<size_t>(n + lag)] * w2[static_cast<size_t>(n)];
        if (std::fabs(sum) > peak_abs) { // (the first of the largest)
            peak_abs = std::fabs(sum);
            peak_value = sum;
            peak = k;
        }
    }
    LagResult out;
    out.lag_ms = static_cast<double>(peak - center) / static_cast<double>(sample_rate) * 1000.0;
    out.conf_pct = std::fabs(peak_value) / (std::sqrt(energy(w1) * energy(w2)) + 1e-10) * 100.0;
    return out;
}

std::optional<WindowCheck> check_window(std::span<const float> ref_pcm, std::span<const int32_t> src2_pcm,
                                        int64_t sample_rate, double src2_time_s, double offset_ms, double window_s,
                                        double lag_tolerance_ms, double conf_threshold) {
    const double rate = static_cast<double>(sample_rate);
    const int64_t win = whole_part(window_s * rate);
    const int64_t s1 = whole_part((src2_time_s + offset_ms / 1000.0) * rate);
    const int64_t s2 = whole_part(src2_time_s * rate);
    if (s1 < 0 || s1 + win > static_cast<int64_t>(ref_pcm.size())) return std::nullopt;
    if (s2 < 0 || s2 + win > static_cast<int64_t>(src2_pcm.size())) return std::nullopt;
    std::vector<double> w1(static_cast<size_t>(win)), w2(static_cast<size_t>(win));
    for (int64_t i = 0; i < win; ++i) {
        w1[static_cast<size_t>(i)] = static_cast<double>(ref_pcm[static_cast<size_t>(s1 + i)]);
        w2[static_cast<size_t>(i)] = static_cast<double>(src2_pcm[static_cast<size_t>(s2 + i)]);
    }
    const LagResult found = xcorr_lag(w1, w2, sample_rate);
    return WindowCheck{src2_time_s, found.lag_ms, found.conf_pct,
                       std::fabs(found.lag_ms) < lag_tolerance_ms && found.conf_pct > conf_threshold};
}

std::vector<SpliceIssue> verify_splice_points(std::span<const float> ref_pcm, std::span<const int32_t> src2_pcm,
                                              int64_t sample_rate, std::span<const SplicePoint> points,
                                              std::vector<std::string> &log, const VerifySettings &settings) {
    std::vector<double> offsets = settings.check_offsets_s;
    std::sort(offsets.begin(), offsets.end());
    std::vector<SpliceIssue> issues;
    for (size_t idx = 0; idx < points.size(); ++idx) {
        const SplicePoint &sp = points[idx];
        const double edit_s = sp.src2_time_s;
        log.push_back(std::format("  [Verify] Transition {} @ {:.3f}s:", idx + 1, edit_s));

        // one side: its windows, each with its line; those that fail
        const auto side = [&](bool before, double delay_ms) {
            std::vector<std::string> failed;
            log.push_back(std::format("    {} edit (offset {:+.0f}ms):", before ? "BEFORE" : "AFTER", delay_ms));
            for (const double dt : offsets) {
                if (before ? dt >= 0 : dt <= 0) continue;
                const auto result = check_window(ref_pcm, src2_pcm, sample_rate, edit_s + dt, delay_ms,
                                                 settings.window_s, settings.lag_tolerance_ms, settings.conf_threshold);
                if (!result) continue;
                log.push_back(std::format(
                    "      {:.1f}s: lag={:>+6.1f}ms conf={:>4.0f}% {}", result->time_s, result->lag_ms,
                    result->conf_pct,
                    mark(result->lag_ms, result->conf_pct, settings.lag_tolerance_ms, settings.conf_threshold)));
                if (!result->passed && result->conf_pct > 10.0)
                    failed.push_back(std::format("{} {:.1f}s: lag {:+.0f}ms (conf {:.0f}%)",
                                                 before ? "BEFORE" : "AFTER", result->time_s, result->lag_ms,
                                                 result->conf_pct));
            }
            return failed;
        };
        const std::vector<std::string> before_failures = side(true, sp.delay_before_ms);
        const std::vector<std::string> after_failures = side(false, sp.delay_after_ms);
        if (before_failures.empty() && after_failures.empty()) continue;
        SpliceIssue issue;
        issue.transition_index = static_cast<int64_t>(idx) + 1;
        issue.src2_time_s = edit_s;
        issue.before_failures = static_cast<int64_t>(before_failures.size());
        issue.after_failures = static_cast<int64_t>(after_failures.size());
        issue.details = before_failures;
        issue.details.insert(issue.details.end(), after_failures.begin(), after_failures.end());
        issues.push_back(std::move(issue));
    }
    return issues;
}

std::vector<QualityNote> report_splice_issues(std::span<const SpliceIssue> issues, std::vector<std::string> &log) {
    std::vector<QualityNote> notes;
    if (issues.empty()) {
        log.push_back("  [Verify] All transitions match Source 1 timeline ✓");
        return notes;
    }
    for (const SpliceIssue &issue : issues) {
        QualityNote note;
        note.issue_type = "boundary_mismatch";
        note.severity = issue.before_failures + issue.after_failures >= 3 ? "high" : "medium";
        note.message =
            std::format("Transition {} @ {:.3f}s: {} BEFORE window(s) and {} AFTER window(s) failed Source 1 "
                        "match (see [Verify] log lines)",
                        issue.transition_index, issue.src2_time_s, issue.before_failures, issue.after_failures);
        note.segment_index = issue.transition_index;
        note.expected_silence_at = issue.src2_time_s;
        log.push_back(std::format("  [Verify] ⚠ {}", note.message));
        for (const std::string &detail : issue.details) log.push_back(std::format("    - {}", detail));
        notes.push_back(std::move(note));
    }
    return notes;
}

VerificationRun run_splice_verification(const SourceOneAudio &source1, std::span<const int32_t> src2_pcm,
                                        int64_t src2_sr, std::span<const SplicePoint> points,
                                        std::vector<std::string> &log) {
    VerificationRun run;
    if (!source1.has_stream) {
        log.push_back("  [Verify] Source 1 audio stream not found — skipping verification");
        return run;
    }
    log.push_back(
        std::format("[SteppingCorrection] Verifying each splice against Source 1 (decoding {})...", source1.file_name));
    const auto ref = source1.decode();
    if (!ref) {
        log.push_back(std::format("  [Verify] Source 1 decode failed: {} — skipping verification", ref.error().text));
        return run;
    }
    // (the two must be at one sample rate for a lag in samples to mean a time)
    if (src2_sr != source1.sample_rate) {
        log.push_back(std::format("  [Verify] sample rate mismatch ({} vs {}) — skipping verification", src2_sr,
                                  source1.sample_rate));
        return run;
    }
    run.checked = true;
    run.issues = verify_splice_points(*ref, src2_pcm, source1.sample_rate, points, log);
    run.notes = report_splice_issues(run.issues, log);
    return run;
}

Result<std::vector<int32_t>> assemble_check_samples(std::span<const Segment> edl, std::span<const int32_t> pcm,
                                                    int64_t sample_rate, const std::string &output_name,
                                                    std::vector<std::string> &log) {
    log.push_back(std::format("  [Assembly] QA track from {} segment(s) -> {}", edl.size(), output_name));
    const auto edits = edl_to_edits(edl, sample_rate, 0.0, log);
    if (!edits) {
        log.push_back(std::format("  [Assembly] ERROR: {}", edits.error().text));
        return std::unexpected(edits.error());
    }
    return render_edits(pcm, 1, edits->ops);
}

std::vector<std::string> qa_encode_command(const std::string &ffmpeg, const std::string &raw_path,
                                           const std::string &out_path, int64_t sample_rate, int64_t channels,
                                           const std::string &channel_layout) {
    return {ffmpeg,
            "-y",
            "-v",
            "error",
            "-nostdin",
            "-f",
            "s32le",
            "-ar",
            std::to_string(sample_rate),
            "-ac",
            std::to_string(channels),
            "-channel_layout",
            channel_layout,
            "-i",
            raw_path,
            "-map_metadata",
            "-1",
            "-map_metadata:s:a",
            "-1",
            "-fflags",
            "+bitexact",
            "-c:a",
            "flac",
            out_path};
}

QaOutcome evaluate_qa(std::span<const analysis::WindowResult> results, int64_t base_delay_ms, double qa_min_pct,
                      bool skip_mode, std::vector<std::string> &log) {
    QaOutcome out;
    std::vector<double> delays;
    for (const analysis::WindowResult &r : results)
        if (r.accepted) delays.push_back(static_cast<double>(r.delay.value));
    out.accepted = static_cast<int64_t>(delays.size());
    out.total = static_cast<int64_t>(results.size());
    // (at least 10 windows, however short the file)
    const int64_t qa_min = std::max<int64_t>(10, whole_part(static_cast<double>(out.total) * qa_min_pct / 100.0));
    if (out.accepted < qa_min) {
        const double actual_pct =
            out.total > 0 ? static_cast<double>(out.accepted) / static_cast<double>(out.total) * 100 : 0.0;
        log.push_back(std::format("  [QA] FAILED: Not enough confident windows ({}/{} = {:.1f}%, need {:.0f}%)",
                                  out.accepted, out.total, actual_pct, qa_min_pct));
        out.reason = "insufficient_accepted";
        return out;
    }
    out.median_delay = np::median(delays);
    out.std_dev = np::std(std::span<const double>(delays));
    const double tol = skip_mode ? 100 : 20;
    if (std::fabs(out.median_delay - static_cast<double>(base_delay_ms)) > tol) {
        log.push_back(std::format("  [QA] FAILED: Median delay {:.1f}ms ≠ base {}ms (tolerance ±{:.0f}ms)",
                                  out.median_delay, base_delay_ms, tol));
        out.reason = "median_mismatch";
        return out;
    }
    const double std_limit = skip_mode ? 500 : 15;
    if (out.std_dev > std_limit) {
        log.push_back(std::format("  [QA] FAILED: Unstable (std = {:.1f}ms)", out.std_dev));
        out.reason = "unstable";
        return out;
    }
    log.push_back(std::format("  [QA] PASSED - median={:.1f}ms, std={:.1f}ms, {} windows", out.median_delay,
                              out.std_dev, out.accepted));
    out.passed = true;
    return out;
}

} // namespace vsg::stepping
