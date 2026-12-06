// The summary of one method's pass over a file. Port of _log_dense_summary,
// _classify_result, _log_cluster_analysis and _fmt_time in the Python app's
// python/vsg_core/analysis/correlation/dense.py.

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include "analysis/dbscan.h"
#include "analysis/dense.h"
#include "base/npmath.h"
#include "base/pytext.h"

namespace vsg::analysis {

namespace {

Note info(std::string text) {
    return {LogLevel::Info, Msg::None, std::move(text)};
}

std::string rule() {
    std::string out;
    for (int i = 0; i < 70; i++) out += "─";
    return out;
}

// Seconds as M:SS, or H:MM:SS from an hour up (Python's // and % for a
// time below zero: -5 s is "-1:55").
std::string fmt_time(double seconds) {
    const int64_t s = py::round_half_even(seconds);
    if (s < 3600) {
        const int64_t minutes = s / 60 - ((s % 60 != 0 && s < 0) ? 1 : 0);
        return std::format("{}:{:02d}", minutes, s - minutes * 60);
    }
    return std::format("{}:{:02d}:{:02d}", s / 3600, (s % 3600) / 60, s % 60);
}

// a / b * 100 for two counts
double percent_of(size_t a, size_t b) {
    return py::int_true_divide(static_cast<int64_t>(a), static_cast<int64_t>(b)) * 100;
}

// What kind of result this is, in one line.
std::string classify(double std_delay, double outlier_pct, double agreement_pct, size_t n_accepted, double inlier_std) {
    if (n_accepted < 20) return std::format("⚠ LOW DATA (only {} accepted windows)", n_accepted);
    if (agreement_pct >= 90 && inlier_std < 5.0)
        return std::format("UNIFORM ({:.1f}% agreement, std={:.3f}ms)", agreement_pct, inlier_std);
    if (agreement_pct >= 70 && inlier_std < 10.0)
        return std::format("UNIFORM ({:.1f}% agreement, std={:.3f}ms, minor noise)", agreement_pct, inlier_std);
    if (agreement_pct < 70 && std_delay > 50 && outlier_pct > 10)
        return std::format("STEPPING (std={:.0f}ms, {:.0f}% top agreement — see clusters)", std_delay, agreement_pct);
    if (outlier_pct > 30)
        return std::format("⚠ NOISY ({:.0f}% outliers, {:.0f}% agreement)", outlier_pct, agreement_pct);
    return std::format("MODERATE ({:.0f}% agreement, std={:.1f}ms)", agreement_pct, std_delay);
}

struct Cluster {
    double mean_delay = 0, std_delay = 0, pct = 0, t_start = 0, t_end = 0, mean_conf = 0;
    size_t count = 0;
};

// The groups the delays fall into, in order of their first appearance, and
// where one gives way to the next. Nothing for a run that is uniform.
// The distribution's delays again, in the order they come in the file (the app's own; the Python summary has
// no such block). The distribution says how much of the file each delay has; this says where. A stretch is a
// run of accepted windows, one after another in time, with the same whole-millisecond delay: exactly what the
// distribution counted, cut by time, nothing regrouped. Beside the rounded delay stands the stretch's mean as
// measured, which tells a real change of delay from one delay that lies at a rounding edge (-998.479 and
// -998.562 read -998ms and -999ms).
void delay_timeline(std::span<const WindowResult *const> accepted, std::vector<Note> &log) {
    const size_t n = accepted.size();
    if (n == 0) return;
    std::vector<size_t> by_time(n);
    for (size_t i = 0; i < n; i++) by_time[i] = i;
    std::stable_sort(by_time.begin(), by_time.end(),
                     [&](size_t a, size_t b) { return accepted[a]->start_s < accepted[b]->start_s; });
    struct Stretch {
        int64_t delay = 0;
        double from = 0, to = 0;
        std::vector<double> measured;
    };
    std::vector<Stretch> stretches;
    for (const size_t i : by_time) {
        const WindowResult &w = *accepted[i];
        if (stretches.empty() || stretches.back().delay != w.delay.value)
            stretches.push_back({w.delay.value, w.start_s, w.start_s, {}});
        stretches.back().to = w.start_s;
        stretches.back().measured.push_back(w.raw_delay_ms);
    }
    // (as the distribution names its top six: a file whose delay goes to and fro all through is not listed whole)
    constexpr size_t kMost = 60;
    log.push_back(info("  Delay timeline (in order):"));
    for (size_t i = 0; i < stretches.size() && i < kMost; i++) {
        const Stretch &s = stretches[i];
        const double pct = percent_of(s.measured.size(), n);
        std::string bar;
        for (int64_t b = 0; b < std::min<int64_t>(50, static_cast<int64_t>(pct / 2)); b++) bar += "█";
        log.push_back(info(std::format("    {:>7} - {:>7}  {:+6d}ms ({:+.3f}): {:5d} ({:5.1f}%) {}", fmt_time(s.from),
                                       fmt_time(s.to), s.delay, np::mean(s.measured), s.measured.size(), pct, bar)));
    }
    if (stretches.size() > kMost)
        log.push_back(info(std::format("    ... and {} more stretches", stretches.size() - kMost)));
}

void cluster_analysis(std::span<const WindowResult *const> accepted, std::span<const double> delays,
                      const SummarySettings &settings, std::vector<Note> &log) {
    const size_t n = accepted.size();
    if (n < 10 || np::std(delays) < 10.0) return;
    const int64_t min_samples =
        std::max<int64_t>(2, static_cast<int64_t>(static_cast<double>(n) * settings.dbscan_min_samples_pct / 100.0));
    const std::vector<int64_t> labels = dbscan(delays, settings.dbscan_epsilon_ms, min_samples);
    const int64_t groups = labels.empty() ? 0 : *std::max_element(labels.begin(), labels.end()) + 1;
    if (groups < 2) return;
    log.push_back(info(std::format("\n  Cluster Analysis ({} groups, {} noise points):", groups,
                                   std::count(labels.begin(), labels.end(), kNoise))));

    std::vector<Cluster> clusters;
    for (int64_t label = 0; label < groups; label++) {
        std::vector<double> own_delays, own_confs;
        Cluster c;
        for (size_t i = 0; i < n; i++) {
            if (labels[i] != label) continue;
            const double t = accepted[i]->start_s;
            c.t_start = own_delays.empty() ? t : std::min(c.t_start, t);
            c.t_end = own_delays.empty() ? t : std::max(c.t_end, t);
            own_delays.push_back(delays[i]);
            own_confs.push_back(accepted[i]->match_pct);
        }
        c.mean_delay = np::mean(own_delays);
        c.std_delay = np::std(own_delays);
        c.count = own_delays.size();
        c.pct = percent_of(c.count, n);
        c.mean_conf = np::mean(own_confs);
        clusters.push_back(c);
    }
    std::stable_sort(clusters.begin(), clusters.end(),
                     [](const Cluster &a, const Cluster &b) { return a.t_start < b.t_start; });
    for (size_t i = 0; i < clusters.size(); i++) {
        const Cluster &c = clusters[i];
        std::string jump;
        if (i > 0) {
            const double by = c.mean_delay - clusters[i - 1].mean_delay;
            jump = std::format("  [jump: {}{:.0f}ms]", by > 0 ? "+" : "", by);
        }
        log.push_back(
            info(std::format("    Cluster {}: {:+.1f}ms (std={:.1f}ms, n={}, {:.1f}%) @ {} - {} ({}) conf={:.1f}%{}",
                             i + 1, c.mean_delay, c.std_delay, c.count, c.pct, fmt_time(c.t_start), fmt_time(c.t_end),
                             fmt_time(c.t_end - c.t_start), c.mean_conf, jump)));
    }

    // Where the delay goes from one group to another, in order of time;
    // windows that belong to no group are passed over.
    log.push_back(info("\n  Transitions:"));
    std::vector<size_t> by_time(n);
    for (size_t i = 0; i < n; i++) by_time[i] = i;
    std::stable_sort(by_time.begin(), by_time.end(),
                     [&](size_t a, size_t b) { return accepted[a]->start_s < accepted[b]->start_s; });
    // (the Python app looks a window's label up by the first window equal to
    // it in every value; two windows of a run never are, their places differ)
    auto same = [](const WindowResult &a, const WindowResult &b) {
        return a.delay == b.delay && a.raw_delay_ms == b.raw_delay_ms && a.match_pct == b.match_pct &&
               a.start_s == b.start_s && a.accepted == b.accepted;
    };
    std::vector<int64_t> sorted_labels(n);
    for (size_t i = 0; i < n; i++) {
        size_t found = by_time[i];
        for (size_t j = 0; j < by_time[i]; j++)
            if (same(*accepted[j], *accepted[by_time[i]])) {
                found = j;
                break;
            }
        sorted_labels[i] = labels[found];
    }
    int64_t previous = kNoise;
    for (size_t i = 0; i < n; i++)
        if (sorted_labels[i] != kNoise) {
            previous = sorted_labels[i];
            break;
        }
    bool any = false;
    for (size_t i = 1; i < n; i++) {
        const int64_t current = sorted_labels[i];
        if (current == kNoise) continue;
        if (current != previous && previous != kNoise) {
            for (size_t j = i; j-- > 0;) {
                if (sorted_labels[j] != previous) continue;
                const WindowResult &before = *accepted[by_time[j]], &after = *accepted[by_time[i]];
                log.push_back(info(std::format("    {:+.1f}ms → {:+.1f}ms between {} and {}", before.raw_delay_ms,
                                               after.raw_delay_ms, fmt_time(before.start_s), fmt_time(after.start_s))));
                any = true;
                break;
            }
        }
        previous = current;
    }
    if (!any) log.push_back(info("    (no clean transitions detected)"));
}

} // namespace

std::vector<Note> dense_summary(std::span<const WindowResult> results, int64_t silence_count,
                                std::string_view method_name, double file_duration_s, double scan_start_s,
                                double scan_end_s, const SummarySettings &settings) {
    std::vector<Note> log;
    std::vector<const WindowResult *> accepted;
    for (const WindowResult &r : results)
        if (r.accepted) accepted.push_back(&r);
    const size_t total = results.size(), n = accepted.size();
    if (n == 0) {
        log.push_back(info(std::format("\n  [Summary] {}: NO ACCEPTED WINDOWS (all {} rejected)", method_name, total)));
        return log;
    }
    std::vector<double> delays, confs;
    for (const WindowResult *r : accepted) delays.push_back(r->raw_delay_ms), confs.push_back(r->match_pct);
    const double median = np::median(delays), mean = np::mean(delays), std_delay = np::std(delays);
    const auto [min_delay, max_delay] = std::minmax_element(delays.begin(), delays.end());

    // windows far from the median, and the rest without them
    std::vector<double> inliers;
    for (double d : delays)
        if (!(std::fabs(d - median) > settings.outlier_threshold_ms)) inliers.push_back(d);
    const size_t outlier_count = n - inliers.size();
    const double outlier_pct = percent_of(outlier_count, n);
    const double inlier_median = inliers.empty() ? median : np::median(inliers);
    const double inlier_std = inliers.size() > 1 ? np::std(inliers) : 0.0;

    // how many windows share each whole-millisecond delay, the most common
    // first (among equals: the one met first)
    std::vector<std::pair<int64_t, size_t>> counts;
    for (const WindowResult *r : accepted) {
        const auto found =
            std::find_if(counts.begin(), counts.end(), [&](const auto &c) { return c.first == r->delay.value; });
        if (found == counts.end())
            counts.emplace_back(r->delay.value, 1);
        else
            found->second++;
    }
    std::stable_sort(counts.begin(), counts.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
    const double agreement_pct = percent_of(counts[0].second, n);

    const double time_span_s = n > 1 ? accepted.back()->start_s - accepted.front()->start_s : 0.0;
    const double coverage_pct = file_duration_s > 0 ? time_span_s / file_duration_s * 100 : 0.0;

    log.push_back(info("\n" + rule()));
    log.push_back(info(std::format("  CORRELATION SUMMARY — {}", method_name)));
    log.push_back(info(rule()));
    log.push_back(
        info(std::format("  Result:      {}", classify(std_delay, outlier_pct, agreement_pct, n, inlier_std))));
    log.push_back(
        info(std::format("  Coverage:    {} - {} ({} analyzed, {:.0f}% of {})", fmt_time(scan_start_s),
                         fmt_time(scan_end_s), fmt_time(time_span_s), coverage_pct, fmt_time(file_duration_s))));
    log.push_back(info(std::format("  Windows:     {} accepted, {} rejected, {} silence ({} total)", n, total - n,
                                   silence_count, static_cast<int64_t>(total) + silence_count)));
    log.push_back(info(std::format("  Agreement:   {:.1f}% at {:+d}ms ({}/{} windows)", agreement_pct, counts[0].first,
                                   counts[0].second, n)));
    log.push_back(
        info(std::format("  Delay:       {:+.3f}ms median, {:+.3f}ms mean, {:.3f}ms std", median, mean, std_delay)));
    log.push_back(info(std::format("               [{:+.3f}, {:+.3f}]ms range", *min_delay, *max_delay)));
    if (outlier_count > 0)
        log.push_back(
            info(std::format("  Inliers:     {:+.3f}ms median, {:.3f}ms std ({} windows, excluding {} outliers)",
                             inlier_median, inlier_std, inliers.size(), outlier_count)));
    log.push_back(info(std::format("  Outliers:    {}/{} ({:.1f}%) >{:.0f}ms from median", outlier_count, n,
                                   outlier_pct, settings.outlier_threshold_ms)));

    size_t t90 = 0, t70 = 0, t50 = 0, low = 0;
    for (double c : confs) {
        t90 += c >= 90;
        t70 += c >= 70 && c < 90;
        t50 += c >= 50 && c < 70;
        low += c < 50;
    }
    log.push_back(info(std::format(
        "  Confidence:  ≥90%: {} ({:.0f}%) | 70-89%: {} ({:.0f}%) | 50-69%: {} ({:.0f}%) | <50%: {} ({:.0f}%)", t90,
        percent_of(t90, n), t70, percent_of(t70, n), t50, percent_of(t50, n), low, percent_of(low, n))));
    const auto [min_conf, max_conf] = std::minmax_element(confs.begin(), confs.end());
    log.push_back(info(
        std::format("               mean={:.1f}%, min={:.1f}%, max={:.1f}%", np::mean(confs), *min_conf, *max_conf)));

    const size_t top_n = std::min<size_t>(6, counts.size());
    log.push_back(info(std::format("  Delay distribution (top {}):", top_n)));
    for (size_t i = 0; i < top_n; i++) {
        const double pct = percent_of(counts[i].second, n);
        std::string bar;
        for (int64_t b = 0; b < std::min<int64_t>(50, static_cast<int64_t>(pct / 2)); b++) bar += "█";
        log.push_back(
            info(std::format("    {:+6d}ms: {:5d} ({:5.1f}%) {}", counts[i].first, counts[i].second, pct, bar)));
    }

    delay_timeline(accepted, log);
    cluster_analysis(accepted, delays, settings, log);
    log.push_back(info(rule()));
    return log;
}

} // namespace vsg::analysis
