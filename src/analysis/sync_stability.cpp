#include "analysis/sync_stability.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "base/pystats.h"
#include "base/pytext.h"

namespace vsg::analysis {

namespace {

Note info(std::string text) {
    return {LogLevel::Info, Msg::None, std::move(text)};
}

// more spread than allowed: any at all for a threshold of 0 or less
bool too_much(double variance, double threshold) {
    return threshold <= 0 ? variance > 0.0001 : variance > threshold;
}

} // namespace

StabilityResult analyze_sync_stability(std::span<const WindowResult> results, std::string_view source_key,
                                       const StabilitySettings &settings,
                                       std::span<const ClusterDiagnostic> stepping_clusters) {
    StabilityResult out;
    if (!settings.sync_stability_enabled) return out;
    std::vector<const WindowResult *> accepted;
    std::vector<double> raw_delays;
    for (const WindowResult &r : results)
        if (r.accepted) accepted.push_back(&r), raw_delays.push_back(r.raw_delay_ms);
    if (static_cast<int64_t>(accepted.size()) < settings.sync_stability_min_windows) {
        out.log.push_back(info(std::format("[Sync Stability] {}: Skipped - only {} windows (need {})", source_key,
                                           accepted.size(), settings.sync_stability_min_windows)));
        return out;
    }
    const bool any_mode = settings.sync_stability_outlier_mode == "any";
    const double variance_threshold = settings.sync_stability_variance_threshold;
    SyncStability s;
    s.source = std::string(source_key);
    s.chunk_count = static_cast<int64_t>(accepted.size());

    if (stepping_clusters.size() > 1) {
        // Each group on its own: the steps between groups are not unsteadiness.
        double max_variance = 0.0;
        std::vector<StabilityOutlier> all;
        for (const ClusterDiagnostic &cluster : stepping_clusters) {
            const std::vector<double> &delays = cluster.raw_delays;
            if (delays.size() < 2) continue;
            const double cluster_mean = pystats::mean(delays);
            const auto [low, high] = std::minmax_element(delays.begin(), delays.end());
            const double variance = *high - *low;
            max_variance = std::max(max_variance, variance);
            const double reference = any_mode ? delays[0] : cluster_mean;
            const double allowed = any_mode ? 0.0001 : settings.sync_stability_outlier_threshold;
            int64_t found = 0;
            for (size_t i = 0; i < delays.size(); i++) {
                if (!(std::fabs(delays[i] - reference) > allowed)) continue;
                StabilityOutlier o;
                o.cluster_id = cluster.cluster_id;
                o.chunk_index =
                    i < cluster.chunk_numbers.size() ? cluster.chunk_numbers[i] : static_cast<int64_t>(i) + 1;
                o.delay_ms = delays[i];
                o.deviation_ms = delays[i] - reference;
                all.push_back(o);
                found++;
            }
            if (found > 0) s.cluster_issues.push_back({cluster.cluster_id, cluster_mean, variance, found});
        }
        s.variance_detected = too_much(max_variance, variance_threshold);
        s.max_variance_ms = py::round_digits(max_variance, 4);
        s.outlier_count = static_cast<int64_t>(all.size());
        if (all.size() > 10) all.resize(10);
        s.outliers = std::move(all);
        s.cluster_count = static_cast<int64_t>(stepping_clusters.size());
        s.is_stepping = true;
        if (s.variance_detected) {
            out.log.push_back(info(std::format("[Sync Stability] {}: Variance within stepping clusters!", source_key)));
            out.log.push_back(info(std::format("  - Max intra-cluster variance: {:.4f}ms", max_variance)));
            out.log.push_back(info(std::format("  - {} cluster(s) with outliers", s.cluster_issues.size())));
        } else {
            out.log.push_back(
                info(std::format("[Sync Stability] {}: OK - clusters internally consistent", source_key)));
        }
        out.stability = std::move(s);
        return out;
    }

    // The run as a whole.
    if (raw_delays.size() < 2) {
        s.reason = "insufficient_chunks";
        out.stability = std::move(s);
        return out;
    }
    const double mean_delay = pystats::mean(raw_delays);
    const double std_delay = pystats::stdev(raw_delays);
    const auto [low, high] = std::minmax_element(raw_delays.begin(), raw_delays.end());
    const double min_delay = *low, max_delay = *high, max_variance = max_delay - min_delay;
    const double reference = any_mode ? raw_delays[0] : mean_delay;
    const double allowed = any_mode ? 0.0001 : settings.sync_stability_outlier_threshold;
    std::vector<StabilityOutlier> outliers;
    for (size_t i = 0; i < raw_delays.size(); i++) {
        if (!(std::fabs(raw_delays[i] - reference) > allowed)) continue;
        StabilityOutlier o;
        o.chunk_index = static_cast<int64_t>(i) + 1;
        o.time_s = accepted[i]->start_s;
        o.delay_ms = raw_delays[i];
        o.deviation_ms = raw_delays[i] - reference;
        outliers.push_back(o);
    }
    s.variance_detected = too_much(max_variance, variance_threshold);
    s.max_variance_ms = py::round_digits(max_variance, 4);
    s.std_dev_ms = py::round_digits(std_delay, 4);
    s.mean_delay_ms = py::round_digits(mean_delay, 4);
    s.min_delay_ms = py::round_digits(min_delay, 4);
    s.max_delay_ms = py::round_digits(max_delay, 4);
    s.outlier_count = static_cast<int64_t>(outliers.size());
    s.cluster_count = 1;
    if (s.variance_detected) {
        out.log.push_back(info(std::format("[Sync Stability] {}: Variance detected!", source_key)));
        out.log.push_back(info(std::format("  - Max variance: {:.4f}ms (threshold: {}ms)", max_variance,
                                           py::repr_float(variance_threshold))));
        out.log.push_back(info(std::format("  - Std dev: {:.4f}ms", std_delay)));
        out.log.push_back(info(std::format("  - Range: {:.4f}ms to {:.4f}ms", min_delay, max_delay)));
        if (!outliers.empty()) {
            out.log.push_back(info(std::format("  - Outliers: {} window(s)", outliers.size())));
            for (size_t i = 0; i < std::min<size_t>(3, outliers.size()); i++)
                out.log.push_back(info(std::format("    * Chunk {} (@{:.1f}s): {:.4f}ms (deviation: {:+.4f}ms)",
                                                   outliers[i].chunk_index, *outliers[i].time_s, outliers[i].delay_ms,
                                                   outliers[i].deviation_ms)));
        }
    } else {
        out.log.push_back(info(std::format("[Sync Stability] {}: OK - consistent results (variance: {:.4f}ms)",
                                           source_key, max_variance)));
    }
    if (outliers.size() > 10) outliers.resize(10);
    s.outliers = std::move(outliers);
    out.stability = std::move(s);
    return out;
}

} // namespace vsg::analysis
