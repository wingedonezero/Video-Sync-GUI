#include "analysis/picture_map.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <numeric>

namespace vsg::analysis {

namespace {

constexpr double kHalf = 1001.0 / 60000.0; // seconds one half of a stored frame is shown
constexpr double kNone = 1e18;             // no way to this place
constexpr double kNoPicture = 1e9;         // the smallest difference of a half that was held against nothing
constexpr int64_t kMostHalves = 6;         // a frame is not followed over more halves than this
constexpr double kCostCap = 30.0;

const double kNaN = std::numeric_limits<double>::quiet_NaN();

// numpy.median: the middle value, or the mean of the two middle ones.
double median(std::vector<double> values) {
    if (values.empty()) return kNaN;
    std::sort(values.begin(), values.end());
    const size_t n = values.size();
    return n % 2 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

// numpy.percentile, its default ("linear") way.
double percentile(std::vector<double> values, double percent) {
    if (values.empty()) return kNaN;
    std::sort(values.begin(), values.end());
    const double place = static_cast<double>(values.size() - 1) * percent / 100.0;
    const auto below = static_cast<size_t>(std::floor(place));
    const size_t above = std::min(below + 1, values.size() - 1);
    const double t = place - static_cast<double>(below);
    const double a = values[below], b = values[above];
    return t >= 0.5 ? b - (b - a) * (1.0 - t) : a + (b - a) * t;
}

// The first place in a rising row where `value` could go before its equals.
int64_t place_left(const std::vector<double> &row, double value) {
    return std::lower_bound(row.begin(), row.end(), value) - row.begin();
}

// Times as whole numbers, so that "which frame is on screen at this time" never hangs on a last digit: one tick
// is 1/240000 s. A millisecond is 240 ticks, one half of a stored frame 4004, a quarter of it 1001: a frame
// time of whole milliseconds (what a Matroska file holds), a half's time and every distance tried are exact.
// (A time that is no whole number of ticks is taken to the nearest: 4 millionths of a second.)
constexpr int64_t kTicksPerSecond = 240000;
constexpr int64_t kHalfTicks = 4004;
constexpr int64_t kMsTicks = 240;
int64_t ticks(double seconds) {
    return std::llround(seconds * static_cast<double>(kTicksPerSecond));
}
std::vector<int64_t> ticks_of(const std::vector<double> &seconds) {
    std::vector<int64_t> out(seconds.size());
    for (size_t i = 0; i < seconds.size(); i++) out[i] = ticks(seconds[i]);
    return out;
}
// The frame on screen at a time: the last one that has begun. A frame that begins exactly then is on screen.
// -1: none has begun.
int64_t on_screen(const std::vector<int64_t> &starts, int64_t at) {
    return (std::upper_bound(starts.begin(), starts.end(), at) - starts.begin()) - 1;
}

// The time each frame of the other video ends: the next one's, and for the last as long as the one before it.
std::vector<double> ends_of(const std::vector<double> &times) {
    std::vector<double> ends(times.size());
    const size_t m = times.size();
    for (size_t i = 0; i + 1 < m; i++) ends[i] = times[i + 1];
    if (m >= 2) ends[m - 1] = 2 * times[m - 1] - times[m - 2];
    return ends;
}

} // namespace

// The rough offsets: 720 of them, 0.0417 s (10008 ticks) apart, from -15 s; and how far ahead of a frame's own
// time the other video is asked (4 ms: frame times of the two files are rounded apart).
constexpr int64_t kRoughOffsets = 720, kRoughStep = 10008, kRoughFirst = -15 * kTicksPerSecond;
constexpr int64_t kRoughLead = 4 * kMsTicks;

RoughPlan rough_plan(const std::vector<double> &times, const std::vector<double> &other_times) {
    RoughPlan plan;
    for (int64_t q = 0; q < kRoughOffsets; q++)
        plan.offsets.push_back(static_cast<double>(kRoughFirst + q * kRoughStep) /
                               static_cast<double>(kTicksPerSecond));
    const auto n = static_cast<int64_t>(times.size());
    const auto m = static_cast<int64_t>(other_times.size());
    const std::vector<int64_t> theirs = ticks_of(other_times);
    for (int64_t f = 0; f < n; f += 6) plan.frames.push_back(f);
    plan.opposite.reserve(plan.frames.size() * plan.offsets.size());
    for (const int64_t f : plan.frames)
        for (int64_t q = 0; q < kRoughOffsets; q++) {
            const int64_t at = ticks(times[static_cast<size_t>(f)]) + kRoughFirst + q * kRoughStep;
            const int64_t j = on_screen(theirs, at + kRoughLead);
            // (not past the other video's end by more than a tenth of a second)
            const bool there = m > 0 && j >= 0 && at < theirs.back() + kTicksPerSecond / 10;
            plan.opposite.push_back(there ? static_cast<int32_t>(j) : -1);
        }
    return plan;
}

std::vector<int64_t> rough_opposite(const RoughPlan &plan, const std::vector<float> &differences,
                                    const std::vector<double> &times, const std::vector<double> &other_times,
                                    std::vector<std::string> &log) {
    const size_t rows = plan.frames.size(), width = plan.offsets.size();
    const auto n = static_cast<int64_t>(times.size());
    const auto m = static_cast<int64_t>(other_times.size());
    if (rows == 0 || width == 0 || m == 0) return std::vector<int64_t>(static_cast<size_t>(n), 0);
    // (32-bit sums, as the research version made them: its choice between two offsets that fit alike is kept)
    const auto d = [&](size_t row, size_t q) { return std::min(differences[row * width + q], 1.2F); };
    std::vector<float> value(width);
    for (size_t q = 0; q < width; q++) value[q] = d(0, q);
    std::vector<int32_t> back(rows * width, 0);
    for (size_t row = 1; row < rows; row++) {
        const size_t best = static_cast<size_t>(std::min_element(value.begin(), value.end()) - value.begin());
        const float moved = value[best] + 10.0F; // what it costs to go over to another offset
        for (size_t q = 0; q < width; q++) {
            const bool stays = value[q] <= moved;
            back[row * width + q] = static_cast<int32_t>(stays ? q : best);
            value[q] = (stays ? value[q] : moved) + d(row, q);
        }
    }
    std::vector<size_t> taken(rows);
    taken[rows - 1] = static_cast<size_t>(std::min_element(value.begin(), value.end()) - value.begin());
    for (size_t row = rows - 1; row > 0; row--) taken[row - 1] = static_cast<size_t>(back[row * width + taken[row]]);

    std::string parts;
    for (size_t row = 0; row < rows; row++)
        if (row == 0 || taken[row] != taken[row - 1])
            parts += std::format("{}{:+.2f} s from {:.1f} s", parts.empty() ? "" : ", ", plan.offsets[taken[row]],
                                 times[static_cast<size_t>(plan.frames[row])]);
    log.push_back("rough offset " + parts + " of Source 1");

    const std::vector<int64_t> theirs = ticks_of(other_times);
    std::vector<int64_t> opposite(static_cast<size_t>(n));
    int64_t most = 0;
    for (int64_t f = 0; f < n; f++) {
        const auto q = static_cast<int64_t>(taken[std::min(static_cast<size_t>(f / 6), rows - 1)]);
        const int64_t at = ticks(times[static_cast<size_t>(f)]) + kRoughFirst + q * kRoughStep;
        const int64_t j = std::clamp<int64_t>(on_screen(theirs, at + kRoughLead), 0, m - 1);
        opposite[static_cast<size_t>(f)] = most = std::max(most, j); // never back
    }
    return opposite;
}

PlayedHalves played_halves(const PictureTable &table) {
    const int64_t reach = table.reach;
    const int64_t span = 2 * reach + 1;
    const auto n = static_cast<int64_t>(table.base.size());
    const auto m = static_cast<int64_t>(table.other_times.size());
    const auto at = [&](int64_t frame, int64_t column, int64_t half) {
        return static_cast<double>(table.differences[static_cast<size_t>((frame * span + column) * 2 + half)]);
    };

    // each stored half's smallest difference
    std::vector<double> lowest(static_cast<size_t>(2 * n), kNoPicture);
    for (int64_t f = 0; f < n; f++)
        for (int64_t c = 0; c < span; c++)
            for (int64_t h = 0; h < 2; h++) {
                const double v = at(f, c, h);
                double &low = lowest[static_cast<size_t>(2 * f + h)];
                if (std::isfinite(v) && v < low) low = v;
            }

    // the file's own unit: how much a difference changes from one frame of the other video to the next where
    // that video's picture hardly changes, against the half's smallest difference
    const double quiet = percentile(std::vector<double>(table.other_change.begin(), table.other_change.end()), 40.0);
    std::vector<double> steps;
    for (int64_t f = 0; f < n; f++)
        for (int64_t c = 0; c + 1 < span; c++) {
            const int64_t j = std::clamp<int64_t>(table.base[static_cast<size_t>(f)] - reach + 1 + c, 0, m - 1);
            if (!(static_cast<double>(table.other_change[static_cast<size_t>(j)]) < quiet)) continue;
            double step = 0;
            for (int64_t h = 0; h < 2; h++)
                step += std::abs(at(f, c + 1, h) - at(f, c, h)) / std::max(lowest[static_cast<size_t>(2 * f + h)], 0.2);
            step /= 2.0;
            if (std::isfinite(step) && step > 1e-5) steps.push_back(step);
        }
    const double spread = steps.empty() ? 0.005 : std::max(percentile(std::move(steps), 75.0), 0.005);
    const double unit = 2.0 * spread;

    PlayedHalves out;
    out.span = span;
    // the halves in the order they play: a frame's first half as it is stored (top or bottom), the other, and
    // the first again where the frame repeats it
    for (int64_t f = 0; f < n; f++) {
        const bool top = table.top_first.empty() || table.top_first[static_cast<size_t>(f)];
        const int64_t repeats = table.repeat_first.empty() ? 0 : table.repeat_first[static_cast<size_t>(f)];
        for (int64_t i = 0; i < 2 + repeats; i++) {
            const int64_t half = (top ? 0 : 1) ^ (i & 1);
            const double low = lowest[static_cast<size_t>(2 * f + half)];
            for (int64_t c = 0; c < span; c++) {
                const double v = at(f, c, half);
                double cost = kCostCap;
                if (low > 1e8)
                    cost = 0.0;
                else if (std::isfinite(v))
                    cost = std::min((v - low) / (unit * std::max(low, 0.2)), kCostCap);
                out.cost.push_back(cost);
            }
            out.lowest.push_back(low);
            out.first_frame.push_back(table.base[static_cast<size_t>(f)] - reach);
            out.frame.push_back(f);
            out.time.push_back(table.times[static_cast<size_t>(f)] + static_cast<double>(i) * kHalf);
        }
    }

    // how many halves each frame of the other video lasts in its own file, to the half
    std::vector<double> gaps;
    for (int64_t i = 0; i + 1 < m; i++)
        gaps.push_back(table.other_times[static_cast<size_t>(i + 1)] - table.other_times[static_cast<size_t>(i)]);
    const double usual = median(gaps);
    for (int64_t i = 0; i < m; i++) {
        const double gap = i + 1 < m ? gaps[static_cast<size_t>(i)] : usual;
        out.lasts.push_back(std::nearbyint(gap / kHalf * 2.0) / 2.0);
    }

    // where the rough distance jumps: a part begins
    std::vector<double> apart(static_cast<size_t>(n));
    for (int64_t f = 0; f < n; f++)
        apart[static_cast<size_t>(f)] = table.other_times[static_cast<size_t>(table.base[static_cast<size_t>(f)])] -
                                        table.times[static_cast<size_t>(f)];
    std::vector<double> settled(static_cast<size_t>(n));
    for (int64_t f = 0; f < n; f++)
        settled[static_cast<size_t>(f)] =
            median(std::vector<double>(apart.begin() + std::max<int64_t>(f - 6, 0), apart.begin() + f + 1));
    std::vector<std::vector<int64_t>> groups;
    for (int64_t f = 0; f + 1 < n; f++) {
        if (!(std::abs(settled[static_cast<size_t>(f + 1)] - settled[static_cast<size_t>(f)]) > 0.1)) continue;
        if (groups.empty() || f - groups.back().back() > 90)
            groups.push_back({f});
        else
            groups.back().push_back(f);
    }
    for (const auto &group : groups) out.parts.emplace_back(group.front(), group.back());
    out.in_part.assign(out.frame.size(), 0);
    for (const auto &[first, last] : out.parts)
        for (size_t g = 0; g < out.frame.size(); g++)
            if (out.frame[g] >= first - 150 && out.frame[g] <= last + 150) out.in_part[g] = 1;
    return out;
}

std::vector<int64_t> cross_off(const PlayedHalves &halves, const std::vector<double> &cost, double more_or_less,
                               double same_twice, double left_out) {
    const int64_t span = halves.span;
    const auto n = static_cast<int64_t>(halves.frame.size());
    const auto frames = static_cast<int64_t>(halves.lasts.size());
    constexpr int64_t kRuns = kMostHalves + 1; // a frame's 1st .. 6th half (0 is never used)
    // a place: the half shows frame first_frame + q, its r-th half, and the frame before it took 2 halves (0),
    // 3 (1) or another number (2)
    const auto place = [&](int64_t q, int64_t r, int64_t l) { return static_cast<size_t>((q * kRuns + r) * 3 + l); };
    const size_t places = static_cast<size_t>(span * kRuns * 3);
    std::vector<double> value(places, kNone), next(places);
    std::vector<int16_t> back(static_cast<size_t>(n) * places, 0);
    const auto e = [&](int64_t g, int64_t column) { return cost[static_cast<size_t>(g * span + column)]; };
    if (n == 0) return {};
    for (int64_t q = 0; q < span; q++) value[place(q, 1, 2)] = value[place(q, 2, 2)] = e(0, q);

    for (int64_t g = 1; g < n; g++) {
        std::fill(next.begin(), next.end(), kNone);
        int16_t *from = back.data() + static_cast<size_t>(g) * places;
        const int64_t moved =
            halves.first_frame[static_cast<size_t>(g)] - halves.first_frame[static_cast<size_t>(g - 1)];
        double best_value = kNone;
        int16_t best_code = 0;
        for (int64_t q = 0; q < span; q++) {
            const int64_t k = halves.first_frame[static_cast<size_t>(g - 1)] + q;
            if (k < 0 || k >= frames) continue;
            const double lasts = halves.lasts[static_cast<size_t>(k)];
            const int64_t t = q - moved; // the same frame, counted from this half's first frame
            for (int64_t r = 1; r <= kMostHalves; r++) {
                const double off = std::abs(static_cast<double>(r) - lasts) - 0.5;
                const double wrong_length = off > 1e-6 ? more_or_less * std::ceil(off - 1e-6) : 0.0;
                const int64_t took = r == 2 ? 0 : r == 3 ? 1 : 2;
                for (int64_t l = 0; l < 3; l++) {
                    const double v = value[place(q, r, l)];
                    if (v >= kNone) continue;
                    const auto code = static_cast<int16_t>(q * 100 + r * 10 + l);
                    if (v < best_value) {
                        best_value = v;
                        best_code = code;
                    }
                    if (t >= 0 && t < span) { // the frame goes on
                        const int64_t r2 = std::min(r + 1, kMostHalves);
                        const double w = v + (r == kMostHalves ? more_or_less : 0.0) + e(g, t);
                        if (w < next[place(t, r2, l)]) {
                            next[place(t, r2, l)] = w;
                            from[place(t, r2, l)] = code;
                        }
                    }
                    const double ended =
                        v + wrong_length + (took < 2 && took == l && std::abs(lasts - 2.5) < 0.2 ? same_twice : 0.0);
                    for (int64_t d = 1; d < 4; d++) { // the next frame begins, or one or two are left out
                        if (t + d < 0 || t + d >= span) continue;
                        const double w = ended + left_out * static_cast<double>(d - 1) + e(g, t + d);
                        if (w < next[place(t + d, 1, took)]) {
                            next[place(t + d, 1, took)] = w;
                            from[place(t + d, 1, took)] = code;
                        }
                    }
                    if (halves.in_part[static_cast<size_t>(g)]) // a new part: on at any later frame
                        for (int64_t j = std::max<int64_t>(t + 1, 0); j < span; j++) {
                            const double w = v + e(g, j);
                            if (w < next[place(j, 1, 2)]) {
                                next[place(j, 1, 2)] = w;
                                from[place(j, 1, 2)] = code;
                            }
                        }
                }
            }
        }
        double least = *std::min_element(next.begin(), next.end());
        if (least >= kNone) { // nothing goes on from here: begin again, remembering the best place before
            for (int64_t q = 0; q < span; q++) {
                next[place(q, 1, 2)] = 0.0;
                from[place(q, 1, 2)] = best_code;
            }
            least = 0.0;
        }
        for (size_t i = 0; i < places; i++) value[i] = next[i] - least;
    }

    double best = kNone;
    int64_t code = 0;
    for (int64_t q = 0; q < span; q++)
        for (int64_t r = 1; r <= kMostHalves; r++)
            for (int64_t l = 0; l < 3; l++)
                if (value[place(q, r, l)] < best) {
                    best = value[place(q, r, l)];
                    code = q * 100 + r * 10 + l;
                }
    std::vector<int64_t> shown(static_cast<size_t>(n));
    for (int64_t g = n - 1; g >= 0; g--) {
        const int64_t q = code / 100, r = (code / 10) % 10, l = code % 10;
        shown[static_cast<size_t>(g)] = halves.first_frame[static_cast<size_t>(g)] + q;
        code = back[static_cast<size_t>(g) * places + place(q, r, l)];
    }
    return shown;
}

std::vector<int64_t> first_halves(const std::vector<int64_t> &shown, int64_t other_frames) {
    std::vector<int64_t> rising(shown.size());
    int64_t most = std::numeric_limits<int64_t>::min();
    for (size_t g = 0; g < shown.size(); g++) rising[g] = most = std::max(most, shown[g]);
    std::vector<int64_t> first(static_cast<size_t>(other_frames));
    for (int64_t k = 0; k < other_frames; k++)
        first[static_cast<size_t>(k)] = std::lower_bound(rising.begin(), rising.end(), k) - rising.begin();
    return first;
}

namespace {

// How many of the other video's sharp changes follow each other at another distance than the one before (the
// file's own measure of how freely its frames may be counted), and how many there are.
std::pair<int64_t, int64_t> counted_unlike(const PlayedHalves &halves, const PictureTable &table,
                                           const std::vector<int64_t> &shown) {
    const auto m = static_cast<int64_t>(table.other_times.size());
    const auto n = static_cast<int64_t>(shown.size());
    const std::vector<int64_t> first = first_halves(shown, m);
    const auto change = [&](int64_t p) { return static_cast<double>(table.other_change[static_cast<size_t>(p)]); };
    std::vector<double> distances;
    for (int64_t p = 6; p < m - 6; p++) {
        const double before = std::max({change(p - 3), change(p - 2), change(p - 1), 2.0});
        const int64_t b = first[static_cast<size_t>(p)];
        if (change(p) > 25 && change(p) > 4 * before && b > 0 && b < n)
            distances.push_back(std::nearbyint(
                (table.other_times[static_cast<size_t>(p)] - halves.time[static_cast<size_t>(b)]) / kHalf));
    }
    int64_t unlike = 0;
    for (size_t i = 0; i + 1 < distances.size(); i++)
        if (std::abs(distances[i + 1] - distances[i]) > 1) unlike++;
    return {unlike, static_cast<int64_t>(distances.size())};
}

ClearChanges clear_changes(const PlayedHalves &halves, const PictureTable &table, const std::vector<int64_t> &shown) {
    const auto m = static_cast<int64_t>(table.other_times.size());
    const auto n = static_cast<int64_t>(shown.size());
    const std::vector<int64_t> first = first_halves(shown, m);
    std::vector<double> real;
    for (const double low : halves.lowest)
        if (low < 1e8) real.push_back(low);
    const double usual = median(std::move(real));
    const auto change = [&](int64_t p) { return static_cast<double>(table.other_change[static_cast<size_t>(p)]); };
    ClearChanges out;
    for (int64_t p = 6; p < m - 6; p++) {
        const double before = std::max({change(p - 3), change(p - 2), change(p - 1), 1.5});
        const int64_t b = first[static_cast<size_t>(p)];
        if (!(change(p) > 14 && change(p) > 4 * before && b > 2 && b < n - 4)) continue;
        if (shown[static_cast<size_t>(b)] != p) continue;
        // (where the pictures fit at all: not under other credits)
        if (!(median(std::vector<double>(halves.lowest.begin() + b - 2, halves.lowest.begin() + b + 4)) < 2.5 * usual))
            continue;
        out.frame.push_back(p);
        out.half.push_back(b);
        out.distance.push_back(
            std::nearbyint((table.other_times[static_cast<size_t>(p)] - halves.time[static_cast<size_t>(b)]) * 1000.0) /
            1000.0);
    }
    return out;
}

} // namespace

CrossedOff cross_off_twice(const PlayedHalves &halves, const PictureTable &table, const std::vector<double> &cost,
                           const PictureMapSettings &settings, std::string_view how, std::vector<std::string> &log) {
    const int64_t span = halves.span;
    const auto n = static_cast<int64_t>(halves.frame.size());
    const auto m = static_cast<int64_t>(table.other_times.size());
    const auto run = [&](const std::vector<double> &with, double factor) {
        return cross_off(halves, with, settings.half_more_or_less * factor, settings.same_length_twice * factor,
                         settings.frame_left_out * factor);
    };

    CrossedOff out;
    double factor = 1.0;
    std::string counted; // what each pass found, said once for the two
    for (int pass = 0; pass < 3; pass++) {
        out.shown = run(cost, factor);
        if (pass == 2) break;
        const auto [unlike, of] = counted_unlike(halves, table, out.shown);
        // (no sharp change at all: the logarithm of nothing, and the costs stay as they are)
        const double wanted =
            of > 0 ? 3.4 * std::log(static_cast<double>(of) / static_cast<double>(std::max<int64_t>(unlike, 1))) /
                         settings.half_more_or_less
                   : 0.0;
        factor = std::max(wanted, 1.0);
        counted += std::format("{}{} of {}", counted.empty() ? "" : ", then ", unlike, of);
    }
    log.push_back(std::format("crossing off, {}: stretches that do not count alike {}", how, counted));
    out.cost_factor = factor;
    out.changes = clear_changes(halves, table, out.shown);

    // the distance at home near a time: the middle one of the 8 changes nearest to it (of its own part)
    const ClearChanges &changes = out.changes;
    const auto count = static_cast<int64_t>(changes.frame.size());
    std::vector<double> when(static_cast<size_t>(count));
    for (int64_t i = 0; i < count; i++)
        when[static_cast<size_t>(i)] = halves.time[static_cast<size_t>(changes.half[static_cast<size_t>(i)])];
    std::vector<double> cuts; // where a part begins, seconds of Source 1
    for (const auto &[first, last] : halves.parts) cuts.push_back(table.times[static_cast<size_t>((first + last) / 2)]);
    std::vector<int64_t> part_of(static_cast<size_t>(count));
    for (int64_t i = 0; i < count; i++)
        part_of[static_cast<size_t>(i)] = place_left(cuts, when[static_cast<size_t>(i)]);
    const auto home = [&](double x, int64_t skip, int64_t only) {
        std::vector<int64_t> near;
        if (only < 0) {
            const int64_t i = place_left(when, x);
            for (int64_t o = std::max<int64_t>(i - 12, 0); o < std::min(i + 12, count); o++) near.push_back(o);
        } else {
            for (int64_t o = 0; o < count; o++)
                if (part_of[static_cast<size_t>(o)] == only) near.push_back(o);
        }
        std::erase(near, skip);
        std::stable_sort(near.begin(), near.end(), [&](int64_t a, int64_t b) {
            return std::abs(when[static_cast<size_t>(a)] - x) < std::abs(when[static_cast<size_t>(b)] - x);
        });
        if (near.size() > 8) near.resize(8);
        std::vector<double> distances;
        for (const int64_t o : near) distances.push_back(changes.distance[static_cast<size_t>(o)]);
        return median(std::move(distances));
    };
    std::vector<double> strays;
    for (int64_t i = 0; i < count; i++) {
        const double at_home =
            home(when[static_cast<size_t>(i)], i, cuts.empty() ? -1 : part_of[static_cast<size_t>(i)]);
        strays.push_back(std::abs(changes.distance[static_cast<size_t>(i)] - at_home));
    }
    const bool told =
        !strays.empty() && std::none_of(strays.begin(), strays.end(), [](double v) { return std::isnan(v); });
    if (!told) {
        // too few clear changes to say where home is: the first crossing off stands
        log.push_back("too few clear changes to steady the crossing off: it stands as it is");
        out.strays_halves = kNaN;
        return out;
    }
    const double reach_s = percentile(std::move(strays), 97.0);
    out.strays_halves = reach_s / kHalf;
    const double reach = std::nearbyint(reach_s / kHalf * 2.0) / 2.0; // to the half of a half

    // how far, in halves, each frame a half could show lies from home
    const std::vector<double> ends = ends_of(table.other_times);
    const auto frames1 = static_cast<int64_t>(table.times.size());
    const auto away = [&](const std::vector<double> &home_of_frame) {
        std::vector<double> x(static_cast<size_t>(n * span));
        for (int64_t g = 0; g < n; g++) {
            const double h = home_of_frame[static_cast<size_t>(halves.frame[static_cast<size_t>(g)])];
            const double t = halves.time[static_cast<size_t>(g)];
            for (int64_t c = 0; c < span; c++) {
                const auto q =
                    static_cast<size_t>(std::clamp<int64_t>(halves.first_frame[static_cast<size_t>(g)] + c, 0, m - 1));
                const double begins = table.other_times[q] - t, stops = ends[q] - t;
                x[static_cast<size_t>(g * span + c)] =
                    std::max(0.0, std::max(begins - (h + kHalf - 0.0015), h + 0.0015 - stops)) / kHalf;
            }
        }
        return x;
    };
    std::vector<double> homes(static_cast<size_t>(frames1));
    for (int64_t f = 0; f < frames1; f++) {
        const double x = table.times[static_cast<size_t>(f)];
        homes[static_cast<size_t>(f)] = home(x, -1, cuts.empty() ? -1 : place_left(cuts, x));
    }
    std::vector<double> far = away(homes);
    for (size_t i = 0; i < cuts.size(); i++) { // near a part's beginning either side's distance will do
        for (const auto side : {static_cast<int64_t>(i), static_cast<int64_t>(i) + 1}) {
            std::vector<double> either(static_cast<size_t>(frames1), 0.0);
            for (int64_t f = 0; f < frames1; f++)
                if (std::abs(table.times[static_cast<size_t>(f)] - cuts[i]) < 16)
                    either[static_cast<size_t>(f)] = home(table.times[static_cast<size_t>(f)], -1, side);
            const std::vector<double> other = away(either);
            for (int64_t g = 0; g < n; g++)
                if (std::abs(halves.time[static_cast<size_t>(g)] - cuts[i]) < 15)
                    for (int64_t c = 0; c < span; c++) {
                        const auto at = static_cast<size_t>(g * span + c);
                        far[at] = std::min(far[at], other[at]);
                    }
        }
    }
    std::vector<double> steadied(cost.size());
    for (size_t i = 0; i < cost.size(); i++)
        steadied[i] = cost[i] + settings.pull_to_distance * std::min(far[i], reach) +
                      settings.past_the_reach * std::max(far[i] - reach, 0.0);
    out.shown = run(steadied, factor);
    return out;
}

OneDistance one_distance(const PlayedHalves &halves, const PictureTable &table) {
    const int64_t span = halves.span;
    const auto n = static_cast<int64_t>(halves.frame.size());
    const auto m = static_cast<int64_t>(table.other_times.size());
    const std::vector<int64_t> theirs = ticks_of(table.other_times);
    const std::vector<int64_t> ours = ticks_of(halves.time);
    std::vector<double> rough(static_cast<size_t>(n));
    for (int64_t g = 0; g < n; g++) {
        const auto opposite = static_cast<size_t>(
            std::clamp<int64_t>(halves.first_frame[static_cast<size_t>(g)] + table.reach, 0, m - 1));
        rough[static_cast<size_t>(g)] = static_cast<double>(theirs[opposite] - ours[static_cast<size_t>(g)]);
    }
    const auto middle = static_cast<int64_t>(std::llround(median(std::move(rough))));
    // every distance tried is a whole number of ticks, a quarter of a half apart
    constexpr int64_t kEitherWay = 160, kQuarter = kHalfTicks / 4;
    std::vector<double> sums;
    for (int64_t step = -kEitherWay; step <= kEitherWay; step++) {
        const int64_t distance = middle + step * kQuarter;
        double sum = 0;
        for (int64_t g = 0; g < n; g++) {
            const int64_t k =
                on_screen(theirs, ours[static_cast<size_t>(g)] + distance) - halves.first_frame[static_cast<size_t>(g)];
            sum += k >= 0 && k < span ? halves.cost[static_cast<size_t>(g * span + k)] : kCostCap;
        }
        sums.push_back(sum);
    }
    // Between two discs of one tape a run of distances puts exactly the same frame on every half and fits exactly
    // alike: the middle of that run is taken, and what counts as the next best is the first distance outside it.
    const auto best = static_cast<size_t>(std::min_element(sums.begin(), sums.end()) - sums.begin());
    size_t first = best, last = best;
    while (first > 0 && sums[first - 1] == sums[best]) first--;
    while (last + 1 < sums.size() && sums[last + 1] == sums[best]) last++;
    const size_t taken = (first + last) / 2;
    OneDistance out;
    out.seconds = static_cast<double>(middle + (static_cast<int64_t>(taken) - kEitherWay) * kQuarter) /
                  static_cast<double>(kTicksPerSecond);
    out.alike = static_cast<int64_t>(last - first + 1);
    double neighbour = kNone;
    if (first > 0) neighbour = std::min(neighbour, sums[first - 1]);
    if (last + 1 < sums.size()) neighbour = std::min(neighbour, sums[last + 1]);
    out.next_best_more = neighbour - sums[best];
    return out;
}

PictureMap map_pictures(const PictureTable &table, const PictureMapSettings &settings, std::vector<std::string> &log) {
    PictureMap out;
    out.halves = played_halves(table);
    const PlayedHalves &halves = out.halves;
    const int64_t span = halves.span;
    const auto n = static_cast<int64_t>(halves.frame.size());
    const auto m = static_cast<int64_t>(table.other_times.size());
    log.push_back(std::format("Source 1: {} stored frames, {} halves as they play; jumps in the rough offset: {}",
                              table.base.size(), n, halves.parts.size()));

    CrossedOff crossed = cross_off_twice(halves, table, halves.cost, settings, "free", log);
    out.distance = one_distance(halves, table);
    out.held_to_distance = halves.parts.empty();
    if (out.held_to_distance) {
        // a frame more than one stored frame (two halves) from the one distance is not to be taken
        // (in whole ticks; 2 ms are allowed for the two files' frame times being rounded apart)
        const std::vector<int64_t> starts = ticks_of(table.other_times), stops = ticks_of(ends_of(table.other_times));
        const int64_t distance = ticks(out.distance.seconds), allowed = 2 * kHalfTicks + 2 * kMsTicks;
        std::vector<double> held(halves.cost);
        for (int64_t g = 0; g < n; g++) {
            const int64_t t = ticks(halves.time[static_cast<size_t>(g)]) + distance;
            for (int64_t c = 0; c < span; c++) {
                const auto q =
                    static_cast<size_t>(std::clamp<int64_t>(halves.first_frame[static_cast<size_t>(g)] + c, 0, m - 1));
                if (stops[q] <= t - allowed || starts[q] >= t + allowed)
                    held[static_cast<size_t>(g * span + c)] += settings.past_one_frame;
            }
        }
        crossed = cross_off_twice(halves, table, held, settings, "held to one distance", log);
    }
    out.shown = std::move(crossed.shown);
    out.strays_halves = crossed.strays_halves;
    out.changes = std::move(crossed.changes);
    out.first_half = first_halves(out.shown, m);
    // (the measure the clear changes are found by, without asking where the frame went)
    for (int64_t p = 3; p < m; p++) {
        const auto change = [&](int64_t q) { return static_cast<double>(table.other_change[static_cast<size_t>(q)]); };
        if (change(p) > 14 && change(p) > 4 * std::max({change(p - 3), change(p - 2), change(p - 1), 1.5}))
            out.sharp_frames.push_back(p);
    }
    for (int64_t k = 0; k < m; k++) {
        const int64_t next = k + 1 < m ? out.first_half[static_cast<size_t>(k + 1)] : n;
        if (next - out.first_half[static_cast<size_t>(k)] >= 2) out.frames_with_two_halves++;
    }
    // (what it found with it, the frames and the clear changes, is the map's Found row)
    log.push_back(std::format("one distance {:+.2f} ms", out.distance.seconds * 1000.0));
    return out;
}

} // namespace vsg::analysis
