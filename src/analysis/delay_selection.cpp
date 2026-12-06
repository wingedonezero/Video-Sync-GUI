#include "analysis/delay_selection.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <utility>

#include "base/pytext.h"

namespace vsg::analysis {

namespace {

// Python's collections.Counter over the delays: counts in the order each
// value was first seen, which is what decides a tie for the most common.
class Counts {
  public:
    void add(int64_t value) {
        for (auto &[seen, count] : items_)
            if (seen == value) {
                count++;
                return;
            }
        items_.emplace_back(value, 1);
    }
    // The most common value and its count; the first seen wins a tie.
    std::pair<int64_t, int64_t> top() const {
        std::pair<int64_t, int64_t> best = items_.front();
        for (const auto &item : items_)
            if (item.second > best.second) best = item;
        return best;
    }
    int64_t of(int64_t value) const {
        for (const auto &[seen, count] : items_)
            if (seen == value) return count;
        return 0;
    }
    const std::vector<std::pair<int64_t, int64_t>> &items() const { return items_; }

    // As Python prints a dict: {-1001: 5, -1000: 3}
    std::string text() const {
        std::string out = "{";
        for (const auto &[value, count] : items_)
            out += std::format("{}{}: {}", out.size() > 1 ? ", " : "", value, count);
        return out + "}";
    }

  private:
    std::vector<std::pair<int64_t, int64_t>> items_;
};

bool near(int64_t a, int64_t b) {
    return std::llabs(a - b) <= 1;
}

double mean(const std::vector<double> &values) {
    return py::sum(values) / static_cast<double>(values.size());
}

Note info(std::string text) {
    return {LogLevel::Info, Msg::None, std::move(text)};
}

// What a group of windows is made of, for a line of the log: " (622 at -5063ms, 40 at -5064ms)", the most
// windows first; nothing when they all have one whole-millisecond delay.
std::string made_of(const std::vector<int64_t> &delays) {
    std::vector<std::pair<int64_t, int64_t>> counted; // delay, how many
    for (const int64_t delay : delays) {
        const auto at = std::find_if(counted.begin(), counted.end(), [&](const auto &c) { return c.first == delay; });
        if (at == counted.end())
            counted.emplace_back(delay, 1);
        else
            at->second++;
    }
    if (counted.size() < 2) return {};
    std::stable_sort(counted.begin(), counted.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
    std::string out = " (";
    for (size_t i = 0; i < counted.size(); i++)
        out += std::format("{}{} at {:+d}ms", i ? ", " : "", counted[i].second, counted[i].first);
    return out + ")";
}

// "the first N percent of the accepted windows", at least 3 of them
size_t early_count_of(size_t accepted, double pct) {
    return static_cast<size_t>(std::max<int64_t>(3, static_cast<int64_t>(static_cast<double>(accepted) * pct / 100.0)));
}

std::vector<WindowResult> accepted_of(std::span<const WindowResult> results) {
    std::vector<WindowResult> accepted;
    for (const WindowResult &r : results)
        if (r.accepted) accepted.push_back(r);
    return accepted;
}

struct EarlyCluster {
    std::optional<double> raw;
    std::optional<int64_t> rounded;
    std::vector<Note> log;
};

// The delay of the cluster that appears first in time, when it holds at least
// the minimum share of the early windows. Unlike "first stable" it need not
// be the most common one: on a file whose delay steps, the first stretch may
// be short and still be the right start.
EarlyCluster find_early_cluster_delay(const std::vector<WindowResult> &accepted, const DelaySettings &settings) {
    EarlyCluster out;
    const double early_pct = settings.early_cluster_early_pct;
    const double min_presence_pct = settings.early_cluster_min_presence_pct;
    if (accepted.size() < 3) return out;
    const size_t early_count = early_count_of(accepted.size(), early_pct);
    const size_t early_windows = std::min(early_count, accepted.size());

    Counts counts;
    for (size_t i = 0; i < early_windows; i++) counts.add(accepted[i].delay.value);

    struct Cluster {
        int64_t delay;
        std::vector<double> raw_values;
        std::vector<int64_t> delays; // its windows' whole-millisecond delays
        std::vector<size_t> windows; // which windows they are
        int64_t early_presence = 0;
        double presence_pct = 0;
        size_t first_window = 0;
    };
    std::vector<Cluster> qualifying;
    size_t below = 0; // values of the early region whose group is too thin there
    for (const auto &[delay_value, _] : counts.items()) {
        Cluster cluster{delay_value, {}, {}, {}, 0, 0, 0};
        for (size_t idx = 0; idx < accepted.size(); idx++) {
            if (!near(accepted[idx].delay.value, delay_value)) continue;
            if (cluster.raw_values.empty()) cluster.first_window = idx;
            cluster.raw_values.push_back(accepted[idx].raw_delay_ms);
            cluster.delays.push_back(accepted[idx].delay.value);
            cluster.windows.push_back(idx);
            if (idx < early_count) cluster.early_presence++;
        }
        cluster.presence_pct = static_cast<double>(cluster.early_presence) / static_cast<double>(early_windows) * 100;
        if (cluster.presence_pct >= min_presence_pct)
            qualifying.push_back(std::move(cluster));
        else
            below++;
    }
    if (qualifying.empty()) {
        out.log.push_back(
            info(std::format("[Early Cluster] No cluster met minimum presence ({:.1f}%) in first {} windows "
                             "({:.0f}% early region)",
                             min_presence_pct, early_windows, early_pct)));
        return out;
    }
    std::stable_sort(qualifying.begin(), qualifying.end(),
                     [](const Cluster &a, const Cluster &b) { return a.first_window < b.first_window; });
    const Cluster &winner = qualifying.front();
    const double raw_avg = mean(winner.raw_values);
    const int64_t rounded_avg = py::round_half_even(raw_avg);

    // What was looked at, what was there, what was taken (the app's own wording: the Python line names every
    // value of the early region a cluster, also two values a millisecond apart whose groups are the same
    // windows, and names the chosen one by a value that need not be the answer).
    out.log.push_back(info(std::format("[Early Cluster] Early region: first {} of {} accepted windows ({:.0f}%)",
                                       early_windows, accepted.size(), early_pct)));
    std::vector<bool> said(qualifying.size(), false);
    for (size_t a = 0; a < qualifying.size(); a++) {
        if (said[a]) continue;
        // values whose groups are the very same windows are one group under several names
        std::string names = std::format("{:+d}ms", qualifying[a].delay);
        size_t together = 1;
        for (size_t b = a + 1; b < qualifying.size(); b++)
            if (qualifying[b].windows == qualifying[a].windows) {
                names += std::format(" and {:+d}ms", qualifying[b].delay);
                said[b] = true;
                together++;
            }
        out.log.push_back(
            info(std::format("[Early Cluster]   {}{}: {}/{} early windows ({:.1f}%){}", names,
                             together > 1 ? ", one group (the same windows, within 1 ms of each other)" : "",
                             qualifying[a].early_presence, early_windows, qualifying[a].presence_pct,
                             a == 0 ? ", earliest: selected" : "")));
    }
    if (below > 0)
        out.log.push_back(info(std::format("[Early Cluster]   {} other value(s) there below the {:.1f}% needed", below,
                                           min_presence_pct)));
    out.log.push_back(info(std::format(
        "[Early Cluster]   Result: {} windows within 1 ms of {:+d}ms{}, average {:+.6f}ms, rounded to {:+d}ms",
        winner.raw_values.size(), winner.delay, made_of(winner.delays), raw_avg, rounded_avg)));
    out.raw = raw_avg;
    out.rounded = rounded_avg;
    return out;
}

void append(std::vector<Note> &to, const std::vector<Note> &from) {
    to.insert(to.end(), from.begin(), from.end());
}

} // namespace

FirstStable find_first_stable_segment_delay(std::span<const WindowResult> results, const DelaySettings &settings,
                                            std::optional<double> override_early_pct) {
    FirstStable out;
    const double early_pct = override_early_pct ? *override_early_pct : settings.first_stable_early_pct;
    const std::vector<WindowResult> accepted = accepted_of(results);
    if (accepted.size() < 3) return out;

    const size_t early_windows = std::min(early_count_of(accepted.size(), early_pct), accepted.size());
    Counts early_counts;
    for (size_t i = 0; i < early_windows; i++) early_counts.add(accepted[i].delay.value);
    const auto [top_delay, top_count] = early_counts.top();

    // The top delay must be that of at least 60 percent of the early windows.
    const double alone = static_cast<double>(top_count) / static_cast<double>(early_windows) * 100;
    double early_agreement = alone;
    int64_t with_neighbours = 0;
    if (early_agreement < 60.0) {
        // Its neighbours a millisecond either side count too (a delay that sits between two whole milliseconds).
        for (const auto &[delay, count] : early_counts.items())
            if (near(delay, top_delay)) with_neighbours += count;
        early_agreement = static_cast<double>(with_neighbours) / static_cast<double>(early_windows) * 100;
        if (early_agreement < 60.0) {
            out.log.push_back(
                info(std::format("[First Stable] No dominant delay in first {} windows ({:.0f}% early region) "
                                 "(best: {:+d}ms at {:.0f}% agreement)",
                                 early_windows, early_pct, top_delay, early_agreement)));
            return out;
        }
    }
    // Every raw value that matches this delay, over the whole file, for the most exact mean.
    std::vector<double> matching_raw;
    std::vector<int64_t> matching;
    for (const WindowResult &r : accepted)
        if (near(r.delay.value, top_delay)) {
            matching_raw.push_back(r.raw_delay_ms);
            matching.push_back(r.delay.value);
        }
    const double raw_avg = mean(matching_raw);
    const int64_t rounded_avg = py::round_half_even(raw_avg);
    out.log.push_back(info(std::format("[First Stable] Early region: first {} of {} accepted windows ({:.0f}%)",
                                       early_windows, accepted.size(), early_pct)));
    out.log.push_back(info(
        with_neighbours > 0
            ? std::format("[First Stable]   Most common there: {:+d}ms, {} of {} early windows ({:.0f}%); with its "
                          "neighbours within 1 ms: {} ({:.0f}%, needs 60%)",
                          top_delay, top_count, early_windows, alone, with_neighbours, early_agreement)
            : std::format("[First Stable]   Most common there: {:+d}ms, {} of {} early windows ({:.0f}%, needs 60%)",
                          top_delay, top_count, early_windows, early_agreement)));
    out.log.push_back(info(std::format("[First Stable]   Result: {} windows within 1 ms of it in the whole file{}, "
                                       "average {:+.6f}ms, rounded to {:+d}ms",
                                       matching_raw.size(), made_of(matching), raw_avg, rounded_avg)));
    out.raw = raw_avg;
    out.rounded = rounded_avg;
    return out;
}

Selected calculate_delay(std::span<const WindowResult> results, const DelaySettings &settings,
                         std::string_view delay_mode, std::string_view role_tag) {
    Selected out;
    const std::vector<WindowResult> accepted = accepted_of(results);
    const size_t total_windows = results.size();

    // The least number of accepted windows: a share of all of them, and 10 at the very least.
    const int64_t min_accepted = std::max<int64_t>(
        10, static_cast<int64_t>(static_cast<double>(total_windows) * settings.min_accepted_pct / 100.0));
    if (static_cast<int64_t>(accepted.size()) < min_accepted) {
        const double actual_pct =
            total_windows ? static_cast<double>(accepted.size()) / static_cast<double>(total_windows) * 100 : 0.0;
        out.log.push_back({LogLevel::Error, Msg::AnalysisTooFewWindows,
                           std::format("[ERROR] Analysis failed: Only {}/{} windows accepted ({:.1f}%, need {:.0f}%).",
                                       accepted.size(), total_windows, actual_pct, settings.min_accepted_pct)});
        return out;
    }

    Counts counts;
    std::vector<double> raw_delays;
    for (const WindowResult &r : accepted) {
        counts.add(r.delay.value);
        raw_delays.push_back(r.raw_delay_ms);
    }
    // The mean of the raw delays within 1 ms of the most common rounded one.
    auto mode_clustered = [&](int64_t &winner, double &winner_raw) {
        const int64_t mode_winner = counts.top().first;
        std::vector<double> cluster_raw;
        std::vector<int64_t> cluster;
        for (const WindowResult &r : accepted)
            if (near(r.delay.value, mode_winner)) {
                cluster_raw.push_back(r.raw_delay_ms);
                cluster.push_back(r.delay.value);
            }
        winner_raw = mean(cluster_raw);
        winner = py::round_half_even(winner_raw);
        out.log.push_back(info(std::format("[Delay Selection] Mode (Clustered): most common is {:+d}ms", mode_winner)));
        out.log.push_back(info(std::format("[Delay Selection]   Result: {} of {} accepted windows within 1 ms of it{}, "
                                           "average {:+.6f}ms, rounded to {:+d}ms",
                                           cluster_raw.size(), accepted.size(), made_of(cluster), winner_raw, winner)));
    };

    int64_t winner = 0;
    double winner_raw = 0;
    std::string method_label;
    if (delay_mode == "First Stable") {
        // (The Python app asks twice, once for the rounded value and once for the raw one, and so says its line
        // twice. Here it is said once.)
        const FirstStable stable = find_first_stable_segment_delay(results, settings);
        append(out.log, stable.log);
        if (!stable.rounded) {
            out.log.push_back({LogLevel::Warning, Msg::AnalysisSelectionFallback,
                               "[WARNING] No stable early region found, falling back to mode (clustered)."});
            mode_clustered(winner, winner_raw);
            method_label = "mode clustered (first stable fallback)";
        } else {
            winner = *stable.rounded;
            winner_raw = *stable.raw;
            method_label = "first stable";
        }
    } else if (delay_mode == "Mode (Early Cluster)") {
        const EarlyCluster early = find_early_cluster_delay(accepted, settings);
        append(out.log, early.log);
        if (!early.rounded) {
            out.log.push_back({LogLevel::Warning, Msg::AnalysisSelectionFallback,
                               "[WARNING] No qualifying early cluster found, falling back to mode (clustered)."});
            mode_clustered(winner, winner_raw);
            method_label = "mode clustered (early cluster fallback)";
        } else {
            winner = *early.rounded;
            winner_raw = *early.raw;
            method_label = "early cluster";
        }
    } else if (delay_mode == "Average") {
        const double raw_avg = mean(raw_delays);
        winner = py::round_half_even(raw_avg);
        winner_raw = raw_avg;
        out.log.push_back(
            info(std::format("[Delay Selection] Average of all {} accepted windows = {:+.6f}ms, rounded to {:+d}ms",
                             raw_delays.size(), raw_avg, winner)));
        method_label = "average";
    } else if (delay_mode == "Mode (Clustered)") {
        mode_clustered(winner, winner_raw);
        method_label = "mode (clustered)";
    } else { // "Mode (Most Common)", and any name not known
        winner = counts.top().first;
        std::vector<double> matching_raw;
        for (const WindowResult &r : accepted)
            if (r.delay.value == winner) matching_raw.push_back(r.raw_delay_ms);
        winner_raw = mean(matching_raw);
        out.log.push_back(info(std::format("[Delay Selection] Mode (Most Common): {:+d}ms, {} of {} accepted windows",
                                           winner, counts.of(winner), accepted.size())));
        out.log.push_back(
            info(std::format("[Delay Selection]   Result: average of those {} windows = {:+.6f}ms, delay {:+d}ms",
                             matching_raw.size(), winner_raw, winner)));
        method_label = "mode";
    }

    out.log.push_back(info(std::format("{} delay determined: {:+d}ms (raw: {:+.6f}ms) [{}]",
                                       py::capitalize_ascii(role_tag), winner, winner_raw, method_label)));
    out.delay = DelayCalculation{Ms(winner), winner_raw, method_label, static_cast<int64_t>(accepted.size()),
                                 static_cast<int64_t>(total_windows)};
    return out;
}

} // namespace vsg::analysis
