#include "analysis/diagnosis.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "analysis/dbscan.h"
#include "base/npmath.h"
#include "base/pytext.h"

namespace vsg::analysis {

namespace {

Note info(std::string text) {
    return {LogLevel::Info, Msg::None, std::move(text)};
}

struct Thresholds {
    double min_cluster_percentage, min_cluster_duration_s, min_match_quality_pct;
    int64_t min_total_clusters;
};

// _get_quality_thresholds: the presets, or the settings' own four values.
Thresholds quality_thresholds(const DiagnosisSettings &s) {
    if (s.stepping_quality_mode == "custom")
        return {s.stepping_min_cluster_percentage, s.stepping_min_cluster_duration_s, s.stepping_min_match_quality_pct,
                s.stepping_min_total_clusters};
    if (s.stepping_quality_mode == "strict") return {10.0, 30.0, 90.0, 2};
    if (s.stepping_quality_mode == "lenient") return {3.0, 10.0, 75.0, 2};
    return {5.0, 20.0, 85.0, 2}; // "normal", and any name not known
}

// _validate_cluster
ClusterValidation validate_cluster(const std::vector<int64_t> &members, std::span<const WindowResult *const> accepted,
                                   const Thresholds &thresholds, double window_s) {
    ClusterValidation v;
    v.cluster_size = static_cast<int64_t>(members.size());
    const int64_t total = static_cast<int64_t>(accepted.size());
    v.cluster_percentage = total > 0 ? py::int_true_divide(v.cluster_size, total) * 100.0 : 0.0;
    std::vector<double> matches;
    double first = 0, last = 0;
    for (size_t k = 0; k < members.size(); k++) {
        const WindowResult &r = *accepted[static_cast<size_t>(members[k])];
        first = k == 0 ? r.start_s : std::min(first, r.start_s);
        last = k == 0 ? r.start_s : std::max(last, r.start_s);
        matches.push_back(r.match_pct);
    }
    v.cluster_duration_s = (last - first) + window_s;
    v.avg_match_quality = np::mean(matches);
    v.min_match_quality = *std::min_element(matches.begin(), matches.end());
    v.percentage = {v.cluster_percentage >= thresholds.min_cluster_percentage, v.cluster_percentage,
                    thresholds.min_cluster_percentage, "Cluster size"};
    v.duration = {v.cluster_duration_s >= thresholds.min_cluster_duration_s, v.cluster_duration_s,
                  thresholds.min_cluster_duration_s, "Duration"};
    v.match_quality = {v.avg_match_quality >= thresholds.min_match_quality_pct, v.avg_match_quality,
                       thresholds.min_match_quality_pct, "Match quality"};
    v.passed_count = v.percentage.passed + v.duration.passed + v.match_quality.passed;
    v.valid = v.passed_count == 3;
    v.time_start = first;
    v.time_end = last + window_s;
    return v;
}

// _format_chunk_range: "1-3,5-25,30"
std::string chunk_range(const std::vector<int64_t> &numbers) {
    std::string out;
    for (size_t i = 0; i < numbers.size();) {
        size_t j = i;
        while (j + 1 < numbers.size() && numbers[j + 1] == numbers[j] + 1) j++;
        out += std::format("{}{}", out.empty() ? "" : ",", numbers[i]);
        if (j > i) out += std::format("-{}", numbers[j]);
        i = j + 1;
    }
    return out;
}

// _analyze_transition_patterns
void transition_patterns(const std::vector<ClusterDiagnostic> &clusters, std::vector<Note> &log) {
    if (clusters.size() < 2) return;
    std::vector<double> jumps, sizes;
    for (size_t i = 1; i < clusters.size(); i++) {
        jumps.push_back(clusters[i].mean_delay_ms - clusters[i - 1].mean_delay_ms);
        sizes.push_back(std::fabs(jumps.back()));
    }
    const bool all_up = std::ranges::all_of(jumps, [](double j) { return j > 0; });
    const bool all_down = std::ranges::all_of(jumps, [](double j) { return j < 0; });
    const double mean_jump = np::mean(sizes);
    const bool consistent = std::ranges::all_of(sizes, [&](double j) { return std::fabs(j - mean_jump) < 50; });
    log.push_back(info("[Transition Analysis]:"));
    log.push_back(info(all_up     ? "  → All delays INCREASE (accumulating lag = missing content)"
                       : all_down ? "  → All delays DECREASE (accumulating lead = extra content)"
                                  : "  → Mixed pattern (some increases, some decreases)"));
    if (consistent && jumps.size() > 1) {
        log.push_back(info(std::format("  → Consistent jump size: ~{:.0f}ms per transition", mean_jump)));
        log.push_back(info("  → Likely cause: Regular reel changes or commercial breaks"));
    } else {
        std::string list;
        for (double j : jumps) list += std::format("{}{:+.0f}ms", list.empty() ? "" : ", ", j);
        log.push_back(info(std::format("  → Variable jump sizes: {}", list)));
        log.push_back(info("  → Likely cause: Scene-specific edits or variable content changes"));
    }
    const auto low = std::ranges::count_if(clusters, [](const ClusterDiagnostic &c) { return c.min_match_pct < 70; });
    if (low > 0) {
        log.push_back(info(std::format("  ⚠ {} clusters have chunks with match < 70%", low)));
        log.push_back(info("  → Possible silence sections or content mismatches at transitions"));
    }
}

// _build_cluster_diagnostics: what each group is made of, by rising delay.
std::vector<ClusterDiagnostic> cluster_diagnostics(std::span<const WindowResult *const> accepted,
                                                   ClusterMembers members, bool verbose, std::vector<Note> &log) {
    std::ranges::sort(members, {}, [](const auto &m) { return m.first; });
    std::vector<ClusterDiagnostic> clusters;
    for (const auto &[label, indices] : members) {
        ClusterDiagnostic c;
        c.cluster_id = label;
        std::vector<double> matches;
        for (size_t k = 0; k < indices.size(); k++) {
            const WindowResult &r = *accepted[static_cast<size_t>(indices[k])];
            c.raw_delays.push_back(r.raw_delay_ms);
            c.time_start = k == 0 ? r.start_s : std::min(c.time_start, r.start_s);
            c.time_end = k == 0 ? r.start_s : std::max(c.time_end, r.start_s);
            c.chunk_numbers.push_back(indices[k] + 1);
            matches.push_back(r.match_pct);
        }
        std::ranges::sort(c.chunk_numbers);
        c.mean_delay_ms = np::mean(c.raw_delays);
        c.std_delay_ms = np::std(c.raw_delays);
        c.chunk_count = static_cast<int64_t>(indices.size());
        c.mean_match_pct = np::mean(matches);
        c.min_match_pct = *std::min_element(matches.begin(), matches.end());
        clusters.push_back(std::move(c));
    }
    std::ranges::stable_sort(clusters, {}, [](const ClusterDiagnostic &c) { return c.mean_delay_ms; });
    if (verbose && !clusters.empty()) {
        log.push_back(info("[Cluster Diagnostics] Detailed composition:"));
        for (size_t i = 0; i < clusters.size(); i++) {
            const ClusterDiagnostic &c = clusters[i];
            std::string jump;
            if (i > 0) {
                const double by = c.mean_delay_ms - clusters[i - 1].mean_delay_ms;
                jump = std::format(" [{}{:+.0f}ms jump]", by > 0 ? "↑" : "↓", std::fabs(by));
            }
            log.push_back(info(std::format(
                "  Cluster {}: delay={:+.0f}±{:.1f}ms, chunks {} (@{:.1f}s - @{:.1f}s), match={:.1f}% (min={:.1f}%){}",
                i + 1, c.mean_delay_ms, c.std_delay_ms, chunk_range(c.chunk_numbers), c.time_start, c.time_end,
                c.mean_match_pct, c.min_match_pct, jump)));
        }
        transition_patterns(clusters, log);
    }
    return clusters;
}

} // namespace

const char *diagnosis_name(DiagnosisKind kind) {
    switch (kind) {
    case DiagnosisKind::Uniform: return "UNIFORM";
    case DiagnosisKind::PalDrift: return "PAL_DRIFT";
    case DiagnosisKind::LinearDrift: return "LINEAR_DRIFT";
    case DiagnosisKind::Stepping: return "STEPPING";
    }
    return "";
}

Line fit_line(std::span<const double> x, std::span<const double> y) {
    const double n = static_cast<double>(x.size());
    double sum_x = 0, sum_y = 0;
    for (size_t i = 0; i < x.size(); i++) sum_x += x[i], sum_y += y[i];
    const double mean_x = sum_x / n, mean_y = sum_y / n;
    double sxy = 0, sxx = 0;
    for (size_t i = 0; i < x.size(); i++) {
        sxy += (x[i] - mean_x) * (y[i] - mean_y);
        sxx += (x[i] - mean_x) * (x[i] - mean_x);
    }
    if (sxx == 0) return {0.0, mean_y}; // every point at one place: no line to speak of
    const double slope = sxy / sxx;
    return {slope, mean_y - slope * mean_x};
}

double r_squared(std::span<const double> a, std::span<const double> b) {
    const double r = correlation(a, b);
    return r * r;
}

double correlation(std::span<const double> a, std::span<const double> b) {
    const double n = static_cast<double>(a.size());
    double sum_a = 0, sum_b = 0;
    for (size_t i = 0; i < a.size(); i++) sum_a += a[i], sum_b += b[i];
    const double mean_a = sum_a / n, mean_b = sum_b / n;
    double sab = 0, saa = 0, sbb = 0;
    for (size_t i = 0; i < a.size(); i++) {
        sab += (a[i] - mean_a) * (b[i] - mean_b);
        saa += (a[i] - mean_a) * (a[i] - mean_a);
        sbb += (b[i] - mean_b) * (b[i] - mean_b);
    }
    const double r = sab / std::sqrt(saa * sbb);
    return r > 1.0 ? 1.0 : r < -1.0 ? -1.0 : r; // (numpy keeps it within -1 and 1; not a number stays that)
}

Diagnosis diagnose_audio_issue(std::span<const WindowResult> results, const DiagnosisSettings &settings,
                               double framerate, std::string_view codec_id) {
    Diagnosis out;
    std::vector<const WindowResult *> accepted;
    for (const WindowResult &r : results)
        if (r.accepted) accepted.push_back(&r);
    const size_t n = accepted.size();
    if (n < 6) return out;
    std::vector<double> times, delays;
    for (const WindowResult *r : accepted) times.push_back(r->start_s), delays.push_back(r->raw_delay_ms);

    // Test 1: film sped up to 25 frames a second gains 40.9 ms every second.
    if (std::fabs(framerate - 25.0) < 0.1) {
        const double slope = fit_line(times, delays).slope;
        if (std::fabs(slope - 40.9) < 5.0) {
            out.log.push_back(info(
                std::format("[PAL Drift Detected] Framerate is ~25fps and audio drift rate is {:.2f} ms/s.", slope)));
            out.kind = DiagnosisKind::PalDrift;
            out.rate = slope;
            return out;
        }
    }

    // Test 2: do the delays fall into groups?
    const double epsilon_ms = settings.detection_dbscan_epsilon_ms,
                 min_samples_pct = settings.detection_dbscan_min_samples_pct;
    const int64_t min_samples =
        std::max<int64_t>(2, static_cast<int64_t>(static_cast<double>(n) * min_samples_pct / 100.0));
    out.log.push_back(info(std::format("[DBSCAN] eps={:.0f}ms, min_samples={} ({:.1f}% of {} windows)", epsilon_ms,
                                       min_samples, min_samples_pct, n)));
    const std::vector<int64_t> labels = dbscan(delays, epsilon_ms, min_samples);
    ClusterMembers members;
    for (size_t i = 0; i < n; i++) {
        if (labels[i] == kNoise) {
            out.noise_points.emplace_back(times[i], delays[i]);
            continue;
        }
        auto found = std::ranges::find(members, labels[i], [](const auto &m) { return m.first; });
        if (found == members.end()) found = members.insert(members.end(), {labels[i], {}});
        found->second.push_back(static_cast<int64_t>(i));
    }
    if (members.size() > 1) {
        const std::string &correction_mode = settings.stepping_correction_mode;
        if (correction_mode == "disabled") {
            out.noise_points.clear();
            out.log.push_back(info(std::format(
                "[Stepping] Found {} timing clusters, but stepping correction is disabled.", members.size())));
            return out;
        }
        const Thresholds thresholds = quality_thresholds(settings);
        out.log.push_back(info(std::format("[Stepping Detection] Found {} timing clusters", members.size())));
        out.log.push_back(info(std::format("[Stepping] Correction mode: {}, Quality mode: {}", correction_mode,
                                           settings.stepping_quality_mode)));
        ClusterMembers valid, invalid;
        std::vector<std::pair<int64_t, ClusterValidation>> validations;
        for (const auto &[label, indices] : members) {
            validations.emplace_back(label, validate_cluster(indices, accepted, thresholds, settings.dense_window_s));
            (validations.back().second.valid ? valid : invalid).emplace_back(label, indices);
        }

        out.log.push_back(info(std::format("[Quality Validation - Mode: {}]", settings.stepping_quality_mode)));
        ClusterMembers by_label = members;
        std::ranges::sort(by_label, {}, [](const auto &m) { return m.first; });
        for (const auto &[label, indices] : by_label) {
            const ClusterValidation &v =
                std::ranges::find(validations, label, [](const auto &p) { return p.first; })->second;
            std::vector<double> own;
            for (int64_t i : indices) own.push_back(delays[static_cast<size_t>(i)]);
            out.log.push_back(info(std::format("  Cluster {} (@{:.1f}s - {:.1f}s): {:+.0f}ms", label + 1, v.time_start,
                                               v.time_end, np::mean(own))));
            for (const ValidationCheck *check : {&v.percentage, &v.duration, &v.match_quality}) {
                const char *unit = check == &v.duration ? "s" : "%";
                out.log.push_back(info(std::format("    {} {}: {:.1f}{} (need {:.1f}{}+)", check->passed ? "✓" : "✗",
                                                   check->label, check->value, unit, check->threshold, unit)));
            }
            out.log.push_back(info(std::format("    → STATUS: {} ({}/{} checks passed)",
                                               v.valid ? "ACCEPTED" : "FILTERED OUT", v.passed_count, v.total_checks)));
        }
        std::vector<ClusterDiagnostic> details =
            cluster_diagnostics(accepted, members, settings.stepping_diagnostics_verbose, out.log);

        auto uniform = [&] {
            out.noise_points.clear();
            return std::move(out);
        };
        auto stepping = [&](int64_t count) {
            out.kind = DiagnosisKind::Stepping;
            out.cluster_count = count;
            out.cluster_details = std::move(details);
            return std::move(out);
        };
        auto with_validation = [&] {
            out.valid_clusters = valid;
            out.invalid_clusters = invalid;
            out.validation_results = validations;
            out.correction_mode = correction_mode;
        };
        if (correction_mode == "full" || correction_mode == "strict") {
            // every group has to pass
            if (!invalid.empty()) {
                out.log.push_back(info(std::format("[Stepping Rejected] {}/{} clusters failed validation in '{}' mode.",
                                                   invalid.size(), members.size(), correction_mode)));
                out.log.push_back(
                    info("  → Treating as uniform delay. Switch to 'filtered' mode to use valid clusters only."));
                return uniform();
            }
            if (static_cast<int64_t>(valid.size()) < thresholds.min_total_clusters) {
                out.log.push_back(info(std::format("[Stepping Rejected] Only {} clusters (need {}+).", valid.size(),
                                                   thresholds.min_total_clusters)));
                return uniform();
            }
            out.log.push_back(
                info(std::format("[Stepping Accepted] All {} clusters passed validation.", valid.size())));
            with_validation();
            return stepping(static_cast<int64_t>(valid.size()));
        }
        if (correction_mode == "filtered") {
            // the groups that pass are used, the others set aside
            if (static_cast<int64_t>(valid.size()) < thresholds.min_total_clusters) {
                out.log.push_back(info(std::format("[Filtered Stepping Rejected] Only {} valid clusters (need {}+).",
                                                   valid.size(), thresholds.min_total_clusters)));
                return uniform();
            }
            const std::string &fallback = settings.stepping_filtered_fallback;
            if (fallback == "reject" && !invalid.empty()) {
                out.log.push_back(info(
                    std::format("[Filtered Stepping Rejected] Fallback mode is 'reject' and {} clusters were filtered.",
                                invalid.size())));
                return uniform();
            }
            out.log.push_back(info(std::format("[Filtered Stepping Accepted] Using {}/{} valid clusters (filtered {}).",
                                               valid.size(), members.size(), invalid.size())));
            if (!invalid.empty())
                out.log.push_back(info(std::format("  → Filtered regions will use fallback mode: '{}'", fallback)));
            with_validation();
            out.fallback_mode = fallback;
            return stepping(static_cast<int64_t>(valid.size()));
        }
        // A mode not known: the old rule, by the smallest group's share alone.
        size_t smallest = members[0].second.size();
        for (const auto &m : members) smallest = std::min(smallest, m.second.size());
        const double smallest_pct =
            py::int_true_divide(static_cast<int64_t>(smallest), static_cast<int64_t>(n)) * 100.0;
        if (smallest_pct >= settings.stepping_min_cluster_percentage)
            return stepping(static_cast<int64_t>(members.size()));
        return uniform();
    }
    out.noise_points.clear();

    // Test 3: a steady drift of any rate, judged more strictly for lossless audio.
    const Line line = fit_line(times, delays);
    const std::string codec = py::lower_ascii(codec_id);
    const bool lossless = codec.find("pcm") != std::string::npos || codec.find("flac") != std::string::npos ||
                          codec.find("truehd") != std::string::npos;
    const double slope_threshold =
        lossless ? settings.drift_detection_slope_threshold_lossless : settings.drift_detection_slope_threshold_lossy;
    const double r2_threshold =
        lossless ? settings.drift_detection_r2_threshold_lossless : settings.drift_detection_r2_threshold;
    out.log.push_back(info(std::format("[DriftDiagnosis] Codec: {} (lossless={}). Using R²>{:.2f}, slope>{:.1f} ms/s.",
                                       codec, lossless ? "True" : "False", r2_threshold, slope_threshold)));
    if (std::fabs(line.slope) > slope_threshold) {
        std::vector<double> predicted;
        for (double t : times) predicted.push_back(line.slope * t + line.intercept);
        const double fit = r_squared(delays, predicted);
        if (fit > r2_threshold) {
            out.log.push_back(info(std::format(
                "[Linear Drift Detected] Delays fit a straight line with R-squared={:.3f} and slope={:.2f} ms/s.", fit,
                line.slope)));
            out.kind = DiagnosisKind::LinearDrift;
            out.rate = line.slope;
        }
    }
    return out;
}

} // namespace vsg::analysis
