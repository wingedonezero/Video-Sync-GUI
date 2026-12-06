#include "stepping/seam.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace vsg::stepping {
namespace {

// Sums of a product over any run of samples, from running totals.
struct Totals {
    std::vector<double> sum; // sum[i]: the first i products
    double over(int64_t from, int64_t to) const {
        return sum[static_cast<size_t>(to)] - sum[static_cast<size_t>(from)];
    }
};

std::string clock(double s) {
    const int64_t minutes = static_cast<int64_t>(s / 60);
    return std::format("{}:{:06.3f}", minutes, s - static_cast<double>(minutes) * 60);
}

} // namespace

std::vector<Seam> find_seams(std::span<const float> ref, std::span<const float> src, int64_t rate,
                             std::span<const TransitionZone> zones, std::vector<std::string> &log,
                             const SeamSettings &settings) {
    std::vector<Seam> seams;
    const double r = static_cast<double>(rate);
    const int64_t look = std::max<int64_t>(2, std::llround(settings.look_ms * r / 1000));
    const int64_t step = std::max<int64_t>(1, rate / 1000);
    int64_t index = 0;
    for (const TransitionZone &zone : zones) {
        Seam seam;
        seam.index = ++index;
        seam.delay_before_ms = zone.delay_before_ms;
        seam.delay_after_ms = zone.delay_after_ms;
        // the source's sample i is Source 1's sample i + shift
        const int64_t shift_before = std::llround(zone.delay_before_ms * r / 1000);
        const int64_t shift_after = std::llround(zone.delay_after_ms * r / 1000);
        // the stretch of the source that is gone through (the zone is in Source 1's time)
        int64_t first = std::llround((zone.ref_start_s - zone.delay_before_ms / 1000 - settings.before_s) * r);
        int64_t end = std::llround((zone.ref_end_s - zone.delay_after_ms / 1000 + settings.after_s) * r);
        first = std::max<int64_t>({first, 0, -shift_before, -shift_after});
        end = std::min<int64_t>({end, static_cast<int64_t>(src.size()), static_cast<int64_t>(ref.size()) - shift_before,
                                 static_cast<int64_t>(ref.size()) - shift_after});
        const int64_t count = end - first;
        if (count < look * 4) {
            seam.reason = "audio_short";
            log.push_back(std::format("[Seam] Transition {}: the audio does not reach the place.", seam.index));
            seams.push_back(seam);
            continue;
        }
        // running totals of the source's own energy and, for each delay, Source 1's and the two multiplied
        Totals yy, xx_b, xy_b, xx_a, xy_a;
        for (Totals *t : {&yy, &xx_b, &xy_b, &xx_a, &xy_a}) t->sum.assign(static_cast<size_t>(count) + 1, 0.0);
        for (int64_t i = 0; i < count; i++) {
            const size_t at = static_cast<size_t>(i);
            const double y = src[static_cast<size_t>(first + i)];
            const double xb = ref[static_cast<size_t>(first + i + shift_before)];
            const double xa = ref[static_cast<size_t>(first + i + shift_after)];
            yy.sum[at + 1] = yy.sum[at] + y * y;
            xx_b.sum[at + 1] = xx_b.sum[at] + xb * xb;
            xy_b.sum[at + 1] = xy_b.sum[at] + xb * y;
            xx_a.sum[at + 1] = xx_a.sum[at] + xa * xa;
            xy_a.sum[at + 1] = xy_a.sum[at] + xa * y;
        }
        // every millisecond: 'b' sure of the delay before, 'a' of the delay after, 'q' quiet, '?' neither
        std::vector<char> kind;
        std::vector<double> level;
        for (int64_t from = 0; from + look <= count; from += step) {
            const int64_t to = from + look;
            const double energy = yy.over(from, to);
            const double db = 10 * std::log10(energy / static_cast<double>(look) + 1e-30);
            level.push_back(db);
            if (db <= settings.quiet_db) {
                kind.push_back('q');
                continue;
            }
            const auto likeness = [&](const Totals &xy, const Totals &xx) {
                const double under = std::sqrt(xx.over(from, to) * energy);
                return under > 0 ? xy.over(from, to) / under : 0.0;
            };
            const double before = likeness(xy_b, xx_b), after = likeness(xy_a, xx_a);
            kind.push_back(before >= settings.alike && after <= before - settings.margin  ? 'b'
                           : after >= settings.alike && before <= after - settings.margin ? 'a'
                                                                                          : '?');
        }
        const int64_t looks = static_cast<int64_t>(kind.size());
        const int64_t all_b = std::count(kind.begin(), kind.end(), 'b'),
                      all_a = std::count(kind.begin(), kind.end(), 'a');
        if (all_b == 0 || all_a == 0) {
            seam.reason = all_b == 0 ? "no_before" : "no_after";
            log.push_back(std::format("[Seam] Transition {}: no audio at the delay {} it ({:+.3f}ms) between {} and {} "
                                      "of the source.",
                                      seam.index, all_b == 0 ? "before" : "after",
                                      all_b == 0 ? zone.delay_before_ms : zone.delay_after_ms,
                                      clock(static_cast<double>(first) / r), clock(static_cast<double>(end) / r)));
            seams.push_back(seam);
            continue;
        }
        // the place that parts them best: the most 'b' before it and 'a' after it
        int64_t cut = 0, best = -1, b_so_far = 0, a_so_far = 0;
        for (int64_t i = 0; i <= looks; i++) {
            const int64_t right = b_so_far + (all_a - a_so_far);
            if (right > best) {
                best = right;
                cut = i;
            }
            if (i < looks) {
                b_so_far += kind[static_cast<size_t>(i)] == 'b';
                a_so_far += kind[static_cast<size_t>(i)] == 'a';
            }
        }
        seam.stray = all_b + all_a - best;
        int64_t last_b = cut - 1, first_a = cut;
        while (last_b >= 0 && kind[static_cast<size_t>(last_b)] != 'b') last_b--;
        while (first_a < looks && kind[static_cast<size_t>(first_a)] != 'a') first_a++;
        if (last_b < 0 || first_a >= looks) {
            seam.reason = last_b < 0 ? "no_before" : "no_after";
            log.push_back(
                std::format("[Seam] Transition {}: the two delays do not come one after the other there.", seam.index));
            seams.push_back(seam);
            continue;
        }
        seam.found = true;
        // a look covers `look` samples from its first: "before" holds to the end of its last look, "after" from
        // the start of its first
        seam.before_end_s = static_cast<double>(first + last_b * step + look) / r;
        seam.after_start_s = static_cast<double>(first + first_a * step) / r;
        seam.loudest_db = -200.0;
        int64_t quiet = 0;
        for (int64_t i = last_b + 1; i < first_a; i++) {
            quiet += kind[static_cast<size_t>(i)] == 'q';
            seam.loudest_db = std::max(seam.loudest_db, level[static_cast<size_t>(i)]);
        }
        const double between_ms = std::max(0.0, (seam.after_start_s - seam.before_end_s) * 1000);
        // (the looks overlap: the quiet ones between cover a little more than what lies between)
        seam.quiet_ms = std::min(between_ms, static_cast<double>(quiet * step) * 1000 / r);
        log.push_back(std::format("[Seam] Transition {} ({:+.3f}ms -> {:+.3f}ms): at the delay before up to {}, at the "
                                  "delay after from {} of the source",
                                  seam.index, zone.delay_before_ms, zone.delay_after_ms, clock(seam.before_end_s),
                                  clock(seam.after_start_s)));
        log.push_back(
            first_a - last_b <= 1 || between_ms <= 0
                ? std::string("[Seam]   nothing lies between: the change is at that place")
                : std::format("[Seam]   {:.0f} ms between, {:.0f} ms of it quiet (under {:.0f} dB), the loudest "
                              "there {:.1f} dB",
                              between_ms, seam.quiet_ms, settings.quiet_db, seam.loudest_db));
        if (seam.stray > 0)
            log.push_back(std::format("[Seam]   {} ms of audio are at the wrong delay for their side", seam.stray));
        seams.push_back(seam);
    }
    return seams;
}

} // namespace vsg::stepping
