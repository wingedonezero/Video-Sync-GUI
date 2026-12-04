#include "stepping/edl.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>

#include <json.hpp>

#include "base/npmath.h"
#include "base/pytext.h"

namespace vsg::stepping {

namespace {

using analysis::ClusterDiagnostic;

// _recover_noise_clusters
void recover_noise_clusters(std::span<const std::pair<double, double>> noise_points,
                            std::span<const double> chapter_times, const ClusterDiagnostic &first,
                            const ClusterDiagnostic &last, std::vector<TransitionZone> &zones,
                            std::vector<std::string> &log) {
    const double last_delay = last.mean_delay_ms;
    const double last_end = last.time_end;

    // The windows by rising delay, each joined to the group before it when
    // it is within 5 ms of that group's mean so far.
    std::vector<std::pair<double, double>> sorted(noise_points.begin(), noise_points.end());
    std::stable_sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) { return a.second < b.second; });
    std::vector<std::vector<std::pair<double, double>>> groups;
    const double grouping_tol_ms = 5.0;
    for (const auto &point : sorted) {
        if (!groups.empty()) {
            double sum = 0; // (Python's sum(): one after the other, from 0)
            for (const auto &p : groups.back()) sum += p.second;
            const double cur_mean = sum / static_cast<double>(groups.back().size());
            if (std::fabs(point.second - cur_mean) <= grouping_tol_ms) {
                groups.back().push_back(point);
                continue;
            }
        }
        groups.push_back({point});
    }
    // the largest first; those of one size stay in their order
    std::stable_sort(groups.begin(), groups.end(), [](const auto &a, const auto &b) { return a.size() > b.size(); });

    const double anchor_delay = first.mean_delay_ms;
    for (const auto &group : groups) {
        if (group.size() < 2) continue;
        std::vector<double> times, delays;
        for (const auto &[t, d] : group) times.push_back(t), delays.push_back(d);
        const double avg_delay = np::mean(delays);
        const double avg_time = np::mean(times);
        // (to the source's time, near enough, by the first group's delay)
        const double avg_time_src2 = avg_time - anchor_delay / 1000.0;

        std::optional<double> near_chapter;
        for (const double chapter : chapter_times) {
            if (std::fabs(chapter - avg_time_src2) < 10.0) {
                near_chapter = chapter;
                break;
            }
        }
        if (!near_chapter) continue;

        const double jump_ms = avg_delay - last_delay;
        if (std::fabs(jump_ms) < 5) continue;

        const double min_t = *std::min_element(times.begin(), times.end());
        zones.push_back({last_end, min_t, last_delay, avg_delay, jump_ms});
        log.push_back(std::format("[EDL Builder] RECOVERED Transition (from {} noise points): ref [{:.1f}s - {:.1f}s]  "
                                  "delay {:+.3f}ms → {:+.3f}ms  correction {:+.3f}ms  (near chapter {:.1f}s)",
                                  group.size(), last_end, min_t, last_delay, avg_delay, jump_ms, *near_chapter));
        break; // only one is given back
    }
}

} // namespace

std::vector<TransitionZone> find_transition_zones(const SteppingData &data, std::span<const int64_t> valid_cluster_ids,
                                                  bool noise_recovery_enabled, std::span<const double> chapter_times,
                                                  std::vector<std::string> &log) {
    if (valid_cluster_ids.empty()) {
        log.push_back("[EDL Builder] No valid clusters — nothing to build");
        return {};
    }

    // by id (of two groups with one id the later one counts, as in a Python dict)
    std::map<int64_t, const ClusterDiagnostic *> cluster_map;
    for (const ClusterDiagnostic &c : data.clusters) cluster_map[c.cluster_id] = &c;

    std::vector<const ClusterDiagnostic *> valid;
    for (const int64_t id : valid_cluster_ids)
        if (const auto found = cluster_map.find(id); found != cluster_map.end()) valid.push_back(found->second);
    std::stable_sort(valid.begin(), valid.end(), [](const ClusterDiagnostic *a, const ClusterDiagnostic *b) {
        return a->time_start < b->time_start;
    });

    if (valid.size() < 2) {
        log.push_back("[EDL Builder] Only one valid cluster — no transitions to build");
        return {};
    }

    std::vector<TransitionZone> zones;
    for (size_t i = 0; i + 1 < valid.size(); ++i) {
        const ClusterDiagnostic &before = *valid[i], &after = *valid[i + 1];
        const double correction = after.mean_delay_ms - before.mean_delay_ms;
        const TransitionZone zone{before.time_end, after.time_start, before.mean_delay_ms, after.mean_delay_ms,
                                  correction};
        zones.push_back(zone);
        log.push_back(std::format("[EDL Builder] Transition {}: ref [{:.1f}s - {:.1f}s]  delay {:+.0f}ms → {:+.0f}ms  "
                                  "correction {:+.0f}ms",
                                  i + 1, zone.ref_start_s, zone.ref_end_s, before.mean_delay_ms, after.mean_delay_ms,
                                  correction));
    }

    if (noise_recovery_enabled && !data.noise_points.empty() && !chapter_times.empty())
        recover_noise_clusters(data.noise_points, chapter_times, *valid.front(), *valid.back(), zones, log);

    log.push_back(std::format("[EDL Builder] Found {} transition zone(s)", zones.size()));
    return zones;
}

std::vector<double> chapter_times_of(std::string_view ffprobe_json, std::vector<std::string> &log) {
    using nlohmann::json;
    // (run.py's _extract_chapter_times: anything that goes wrong gives no chapter marks at all)
    if (ffprobe_json.empty()) return {};
    const json data = json::parse(ffprobe_json, nullptr, false);
    if (!data.is_object()) return {};
    const auto chapters = data.find("chapters");
    if (chapters == data.end() || chapters->is_null()) return {};
    if (!chapters->is_array()) return {};
    std::vector<double> times;
    for (const json &chapter : *chapters) {
        // (Python asks `"start_time" in c` of whatever c is: of a text, whether it holds those letters; of a
        // list, whether it has that text; and looks the key up in it next, which only a JSON object allows)
        if (chapter.is_string()) {
            if (chapter.get<std::string>().find("start_time") != std::string::npos) return {};
            continue;
        }
        if (chapter.is_array()) {
            if (std::find(chapter.begin(), chapter.end(), json("start_time")) != chapter.end()) return {};
            continue;
        }
        if (!chapter.is_object()) return {};
        const auto start = chapter.find("start_time");
        if (start == chapter.end()) continue;
        // float(...) of what ffprobe wrote: a text ("12.345000"), or a number
        std::optional<double> value;
        if (start->is_string())
            value = py::to_float(start->get<std::string>());
        else if (start->is_number() || start->is_boolean())
            value = start->is_boolean() ? (start->get<bool>() ? 1.0 : 0.0) : start->get<double>();
        if (!value) return {};
        times.push_back(*value);
    }
    if (!times.empty()) log.push_back(std::format("[SteppingCorrection] {} chapter markers found", times.size()));
    return times;
}

std::optional<Anchor> anchor_of(const SteppingData &data) {
    if (data.clusters.empty()) return std::nullopt;
    // min(clusters, key=...): the first of those that begin earliest
    const analysis::ClusterDiagnostic *first = &data.clusters.front();
    for (const analysis::ClusterDiagnostic &c : data.clusters)
        if (c.time_start < first->time_start) first = &c;
    return Anchor{Ms(py::round_half_even(first->mean_delay_ms)), first->mean_delay_ms};
}

Result<std::vector<Cut>> parse_cuts(std::string_view text) {
    using nlohmann::json;
    try {
        const json raw = json::parse(text);
        std::vector<Cut> cuts;
        for (const json &given : raw.at("cuts")) {
            const double delay = given.at("delay_after_ms").get<double>();
            cuts.push_back({given.at("src2_time_s").get<double>(), delay, delay});
        }
        return cuts;
    } catch (const json::exception &problem) {
        return fail(Msg::SteppingRequestInvalid, std::format("the cuts cannot be read: {}", problem.what()));
    }
}

std::vector<Segment> build_segments(const Anchor &anchor, std::span<const Cut> cuts, std::vector<std::string> &log) {
    std::vector<Segment> edl{{0.0, 0.0, anchor.delay, anchor.raw}};
    for (const Cut &cut : cuts)
        edl.push_back(
            {cut.src2_time_s, cut.src2_time_s, Ms(py::round_half_even(cut.delay_after_ms)), cut.delay_after_raw});
    std::stable_sort(edl.begin(), edl.end(), [](const Segment &a, const Segment &b) { return a.start_s < b.start_s; });

    log.push_back(std::format("[EDL Builder] Built EDL with {} segment(s):", edl.size()));
    for (size_t i = 0; i < edl.size(); ++i)
        log.push_back(std::format("  Segment {}: @{:.3f}s  delay={:+d}ms (raw {:.3f}ms)", i + 1, edl[i].start_s,
                                  edl[i].delay.value, edl[i].delay_raw));
    return edl;
}

} // namespace vsg::stepping
