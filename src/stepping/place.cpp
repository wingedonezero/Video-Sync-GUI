#include "stepping/place.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace vsg::stepping {
namespace {

std::string clock(double s) {
    const int64_t minutes = static_cast<int64_t>(s / 60);
    return std::format("{}:{:06.3f}", minutes, s - static_cast<double>(minutes) * 60);
}

// The level (dB, RMS) of the `look` samples round sample `centre`.
double level_at(std::span<const float> samples, int64_t centre, int64_t look) {
    const int64_t from = std::max<int64_t>(0, centre - look / 2);
    const int64_t to = std::min<int64_t>(static_cast<int64_t>(samples.size()), from + look);
    if (to <= from) return -200.0; // (past the track's end: nothing is heard there)
    double energy = 0;
    for (int64_t i = from; i < to; i++) {
        const double v = samples[static_cast<size_t>(i)];
        energy += v * v;
    }
    return 10 * std::log10(energy / static_cast<double>(to - from) + 1e-30);
}

} // namespace

std::vector<SplicePoint> splice_points_of(std::span<const Seam> seams, std::span<const Placement> placements) {
    std::vector<SplicePoint> points;
    for (const Placement &p : placements) {
        const auto seam = std::find_if(seams.begin(), seams.end(), [&](const Seam &s) { return s.index == p.index; });
        if (seam == seams.end() || !p.placed) continue;
        SplicePoint point;
        point.src2_time_s = p.src_time_s;
        point.ref_time_s = p.src_time_s + seam->delay_before_ms / 1000;
        point.delay_before_ms = seam->delay_before_ms;
        point.delay_after_ms = seam->delay_after_ms;
        point.correction_ms = p.correction_ms;
        SilenceZone zone;
        zone.start_s = p.quiet_from_s;
        zone.end_s = p.quiet_to_s;
        zone.center_s = (p.quiet_from_s + p.quiet_to_s) / 2;
        zone.duration_ms = (p.quiet_to_s - p.quiet_from_s) * 1000;
        zone.avg_db = -70.0;
        zone.source = "seam";
        point.silence_zone = zone;
        // (what the final audit reads of a place: the silence it lies in, and that silence's length as its score)
        point.boundary.zone = zone;
        point.boundary.score = zone.duration_ms;
        points.push_back(std::move(point));
    }
    return points;
}

std::vector<Placement> place_edits(std::span<const Seam> seams, std::span<const PlaceTrack> tracks, int64_t rate,
                                   std::vector<std::string> &log, const PlaceSettings &settings) {
    std::vector<Placement> out;
    const double r = static_cast<double>(rate);
    const int64_t look = std::max<int64_t>(2, std::llround(settings.look_ms * r / 1000));
    const int64_t step = std::max<int64_t>(1, rate / 1000);
    // the tracks that are held to be quiet, by name, for the lines
    std::string names;
    for (const PlaceTrack &track : tracks) names += (names.empty() ? "" : ", ") + track.label;
    if (!tracks.empty())
        log.push_back(std::format("[Place] Every edit must fall where these are quiet (10 ms under {:.0f} dB): {}",
                                  settings.quiet_db, names));
    else
        log.push_back("[Place] No audio track of the source is corrected: the edits go into the middle of each seam.");
    for (const Seam &seam : seams) {
        Placement p;
        p.index = seam.index;
        p.correction_ms = seam.delay_after_ms - seam.delay_before_ms;
        if (!seam.found) {
            p.reason = "no_seam";
            log.push_back(std::format("[Place] Transition {}: no seam was found, nothing is placed.", seam.index));
            out.push_back(std::move(p));
            continue;
        }
        // every millisecond of the seam: is it quiet in every track
        const int64_t first = std::llround(seam.before_end_s * r);
        const int64_t count = std::max<int64_t>(0, std::llround(seam.after_start_s * r) - first) / step + 1;
        std::vector<char> quiet(static_cast<size_t>(count), 1);
        for (const PlaceTrack &track : tracks) {
            double least = 0;
            for (int64_t k = 0; k < count; k++) {
                const double db = level_at(track.samples, first + k * step, look);
                if (k == 0 || db < least) least = db;
                if (db > settings.quiet_db) quiet[static_cast<size_t>(k)] = 0;
            }
            p.quietest_db.emplace_back(track.label, least);
        }
        // how deep in quiet each millisecond lies: the milliseconds to the nearest that is not quiet (the seam's
        // ends count as not quiet: past them the audio is at one delay and is not to be touched)
        std::vector<int64_t> depth(static_cast<size_t>(count), 0);
        int64_t run = 0;
        for (int64_t k = 0; k < count; k++) {
            run = quiet[static_cast<size_t>(k)] ? run + 1 : 0;
            depth[static_cast<size_t>(k)] = run;
        }
        run = 0;
        for (int64_t k = count - 1; k >= 0; k--) {
            run = quiet[static_cast<size_t>(k)] ? run + 1 : 0;
            depth[static_cast<size_t>(k)] = std::min(depth[static_cast<size_t>(k)], run);
        }
        const int64_t cut = p.correction_ms < 0 ? std::llround(-p.correction_ms) : 0; // ms taken out
        int64_t best = -1, best_depth = 0;
        if (cut >= count) {
            p.reason = "seam_too_short";
        } else {
            for (int64_t k = 0; k + cut < count; k++) {
                const int64_t d = std::min(depth[static_cast<size_t>(k)], depth[static_cast<size_t>(k + cut)]);
                if (d > best_depth) best_depth = d, best = k;
            }
            if (best < 0) p.reason = "no_quiet_place";
        }
        if (best < 0) {
            std::string heard;
            for (const auto &[label, db] : p.quietest_db)
                heard += std::format("{}{} {:.1f} dB", heard.empty() ? "" : ", ", label, db);
            log.push_back(p.reason == "seam_too_short"
                              ? std::format("[Place] Transition {}: {:.0f} ms are to be taken out, the seam is {} ms: "
                                            "not placed.",
                                            seam.index, -p.correction_ms, count - 1)
                              : std::format("[Place] Transition {}: no place in the seam ({} - {}) is quiet in every "
                                            "track: not placed. Each track's quietest there: {}",
                                            seam.index, clock(seam.before_end_s), clock(seam.after_start_s), heard));
            out.push_back(std::move(p));
            continue;
        }
        p.placed = true;
        p.src_time_s = static_cast<double>(first + best * step) / r;
        // the quiet stretch the place lies in
        int64_t from = best, to = best;
        while (from > 0 && quiet[static_cast<size_t>(from - 1)]) from--;
        while (to + 1 < count && quiet[static_cast<size_t>(to + 1)]) to++;
        p.quiet_from_s = static_cast<double>(first + from * step) / r;
        p.quiet_to_s = static_cast<double>(first + to * step) / r;
        const std::string in_what = tracks.empty() ? std::string("the seam") : names;
        log.push_back(cut > 0
                          ? std::format("[Place] Transition {}: {:.3f} ms taken out from {} of the source on; both "
                                        "ends {} ms deep in quiet in {}",
                                        seam.index, -p.correction_ms, clock(p.src_time_s), best_depth, in_what)
                          : std::format("[Place] Transition {}: {:.3f} ms of silence put in at {} of the source, {} "
                                        "ms deep in a stretch ({} - {}) that is quiet in {}",
                                        seam.index, p.correction_ms, clock(p.src_time_s), best_depth,
                                        clock(p.quiet_from_s), clock(p.quiet_to_s), in_what));
        out.push_back(std::move(p));
    }
    return out;
}

} // namespace vsg::stepping
