#include "analysis/picture_lay.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <optional>
#include <utility>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/video/tracking.hpp>

namespace vsg::analysis {

namespace {

constexpr int kSpotWidth = 112, kSpotHeight = 96;
// where the spots are: numpy.linspace(24, 584, 6) and linspace(20, 364, 4), cut to whole points
constexpr std::array<int, 6> kSpotsAcross{24, 136, 248, 360, 472, 584};
constexpr std::array<int, 4> kSpotsDown{20, 134, 249, 364};

double median(std::vector<double> values) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const size_t n = values.size();
    return n % 2 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

double percentile(std::vector<double> values, double percent) {
    std::sort(values.begin(), values.end());
    const double place = static_cast<double>(values.size() - 1) * percent / 100.0;
    const auto below = static_cast<size_t>(std::floor(place));
    const size_t above = std::min(below + 1, values.size() - 1);
    const double t = place - static_cast<double>(below);
    const double a = values[below], b = values[above];
    return t >= 0.5 ? b - (b - a) * (1.0 - t) : a + (b - a) * t;
}

cv::Mat picture(const std::vector<float> &values) {
    // (a header over the caller's values: nothing is copied, and nothing here writes into it)
    return {kLayHeight, kLayWidth, CV_32F, const_cast<float *>(values.data())};
}

cv::Mat blurred(const cv::Mat &from) {
    cv::Mat out;
    cv::GaussianBlur(from, out, cv::Size(0, 0), 1.0);
    return out;
}

// The lay as the four numbers that are measured: x' = a*x + c, y' = e*y + f.
struct Fit {
    double a = 1, c = 0, e = 1, f = 0;
};

// The other picture drawn where it lies on ours. The research version worked the places out in 32-bit floats
// for the fine measurement and in 64-bit ones, then cut to 32, for the brightness: both are kept.
cv::Mat drawn(const cv::Mat &theirs, const Fit &fit, bool in_float, int how) {
    cv::Mat across(kLayHeight, kLayWidth, CV_32F), down(kLayHeight, kLayWidth, CV_32F);
    for (int y = 0; y < kLayHeight; y++)
        for (int x = 0; x < kLayWidth; x++) {
            if (in_float) {
                across.at<float>(y, x) = static_cast<float>(fit.a) * static_cast<float>(x) + static_cast<float>(fit.c);
                down.at<float>(y, x) = static_cast<float>(fit.e) * static_cast<float>(y) + static_cast<float>(fit.f);
            } else {
                across.at<float>(y, x) = static_cast<float>(fit.a * static_cast<double>(x) + fit.c);
                down.at<float>(y, x) = static_cast<float>(fit.e * static_cast<double>(y) + fit.f);
            }
        }
    cv::Mat out;
    cv::remap(theirs, out, across, down, how);
    return out;
}

// One spot's answer: where it is, and how far the other picture is from ours there.
struct Spot {
    double x = 0, y = 0, dx = 0, dy = 0;
};

void measure_spots(const cv::Mat &ours_blurred, const cv::Mat &theirs, const Fit &fit, const cv::Mat &window,
                   std::vector<Spot> &out) {
    const cv::Mat laid = blurred(drawn(theirs, fit, /*in_float=*/true, cv::INTER_CUBIC));
    for (const int v : kSpotsDown)
        for (const int u : kSpotsAcross) {
            const cv::Rect where(u, v, kSpotWidth, kSpotHeight);
            const cv::Mat p = ours_blurred(where).clone(), q = laid(where).clone();
            cv::Scalar mean, spread;
            cv::meanStdDev(p, mean, spread);
            if (spread[0] < 8) continue; // nothing to see there
            double response = 0;
            const cv::Point2d d = cv::phaseCorrelate(q, p, window, &response);
            if (response > 0.35 && std::abs(d.x) < 4 && std::abs(d.y) < 4)
                out.push_back(
                    {static_cast<double>(u + kSpotWidth / 2), static_cast<double>(v + kSpotHeight / 2), d.x, d.y});
        }
}

// d = slope * p + rest, the spots that do not agree left out (eight rounds); what is usually left over, and
// the share that agrees.
struct Line {
    double slope = 0, rest = 0, left_over = 0, agreeing = 0;
};
Line line_through(const std::vector<double> &p, const std::vector<double> &d) {
    const size_t n = p.size();
    std::vector<uint8_t> kept(n, 1);
    Line out;
    std::vector<double> off(n);
    for (int round = 0; round < 8; round++) {
        double count = 0, sp = 0, sd = 0;
        for (size_t i = 0; i < n; i++)
            if (kept[i]) {
                count += 1;
                sp += p[i];
                sd += d[i];
            }
        const double mp = sp / count, md = sd / count;
        double spp = 0, spd = 0;
        for (size_t i = 0; i < n; i++)
            if (kept[i]) {
                spp += (p[i] - mp) * (p[i] - mp);
                spd += (p[i] - mp) * (d[i] - md);
            }
        out.slope = spd / spp;
        out.rest = md - out.slope * mp;
        for (size_t i = 0; i < n; i++) off[i] = std::abs(d[i] - (out.slope * p[i] + out.rest));
        const double limit = std::max(2.5 * median(off), 0.03);
        for (size_t i = 0; i < n; i++) kept[i] = off[i] <= limit;
    }
    out.left_over = median(off);
    out.agreeing = static_cast<double>(std::count(kept.begin(), kept.end(), 1)) / static_cast<double>(n);
    return out;
}

} // namespace

std::vector<int64_t> lay_stills(const std::vector<float> &change, const std::vector<float> &other_change,
                                const std::vector<int64_t> &base) {
    const auto n = static_cast<int64_t>(base.size());
    const auto m = static_cast<int64_t>(other_change.size());
    if (n < 121 || change.empty() || other_change.empty()) return {};
    const double quiet = percentile(std::vector<double>(change.begin(), change.begin() + n), 30.0);
    const double other_quiet = percentile(std::vector<double>(other_change.begin(), other_change.end()), 40.0);
    std::vector<int64_t> still;
    for (int64_t i = 60; i < n - 60; i++) {
        double most = 0;
        for (int64_t j = i - 4; j < i + 6; j++)
            most = std::max(most, static_cast<double>(change[static_cast<size_t>(j)]));
        if (!(most < quiet)) continue;
        const int64_t opposite = base[static_cast<size_t>(i)];
        double other_most = -1; // (an empty stretch has no largest: the research version would have stopped there)
        for (int64_t j = std::max<int64_t>(opposite - 4, 0); j < std::min(opposite + 6, m); j++)
            other_most = std::max(other_most, static_cast<double>(other_change[static_cast<size_t>(j)]));
        if (other_most < 0 || !(other_most < other_quiet)) continue;
        still.push_back(i);
    }
    // at most 90 of them, spread evenly over the whole video (the middle one of each of 90 equal stretches of
    // the list), so that every part of the programme has its say in how the pictures lie
    constexpr size_t kMost = 90;
    if (still.size() <= kMost) return still;
    std::vector<int64_t> out;
    for (size_t i = 0; i < kMost; i++) out.push_back(still[(2 * i + 1) * still.size() / (2 * kMost)]);
    return out;
}

PictureLay lay_pictures(const std::vector<StillPair> &all_pairs, std::vector<std::string> &log) {
    // only stills with something to see on them
    std::vector<const StillPair *> pairs;
    for (const StillPair &pair : all_pairs) {
        cv::Scalar mean, spread;
        cv::meanStdDev(picture(pair.ours), mean, spread);
        if (spread[0] > 15) pairs.push_back(&pair);
    }
    PictureLay out;
    out.stills = static_cast<int64_t>(pairs.size());
    if (pairs.empty()) {
        log.push_back("no still with anything to see on it: the pictures are taken to lie on each other as they are");
        return out;
    }
    std::vector<cv::Mat> ours_blurred;
    for (const StillPair *pair : pairs) ours_blurred.push_back(blurred(picture(pair->ours)));

    // the first guess: whole pictures, 40 of the stills, the middle of the better half of the answers
    std::vector<std::pair<double, cv::Mat>> guesses;
    constexpr size_t kGuesses = 40; // (spread over the stills as the stills are over the video)
    for (size_t at = 0; at < pairs.size() && at < kGuesses; at++) {
        const size_t i = pairs.size() <= kGuesses ? at : (2 * at + 1) * pairs.size() / (2 * kGuesses);
        cv::Mat warp = cv::Mat::eye(2, 3, CV_32F);
        try {
            const double likeness = cv::findTransformECC(
                ours_blurred[i], blurred(picture(pairs[i]->theirs)), warp, cv::MOTION_AFFINE,
                cv::TermCriteria(cv::TermCriteria::COUNT + cv::TermCriteria::EPS, 120, 1e-6), cv::noArray(), 5);
            guesses.emplace_back(likeness, warp);
        } catch (const cv::Exception &) {
            // (no answer for this still)
        }
    }
    Fit guess;
    if (!guesses.empty()) {
        std::stable_sort(guesses.begin(), guesses.end(),
                         [](const auto &a, const auto &b) { return a.first > b.first; });
        const size_t take = std::min(std::max<size_t>(6, guesses.size() / 2), guesses.size());
        const auto middle = [&](int row, int column) {
            std::vector<double> values;
            for (size_t i = 0; i < take; i++)
                values.push_back(static_cast<double>(guesses[i].second.at<float>(row, column)));
            return median(std::move(values));
        };
        guess = {middle(0, 0), middle(0, 2), middle(1, 1), middle(1, 2)};
    }

    cv::Mat window;
    cv::createHanningWindow(window, cv::Size(kSpotWidth, kSpotHeight), CV_32F);
    struct Found {
        Fit fit;
        double left_over = 0;
        size_t spots = 0;
    };
    std::optional<Found> best;
    const std::array<std::pair<Fit, const char *>, 2> starts{{{Fit{}, "as it is"}, {guess, "the first guess"}}};
    for (const auto &[start, name] : starts) {
        Fit fit = start;
        std::vector<Spot> spots;
        Line across, down;
        for (int round = 0; round < 4; round++) {
            spots.clear();
            for (size_t i = 0; i < pairs.size(); i++)
                measure_spots(ours_blurred[i], picture(pairs[i]->theirs), fit, window, spots);
            if (spots.size() < 60) break;
            std::vector<double> xs, ys, dxs, dys;
            for (const Spot &spot : spots) {
                xs.push_back(spot.x);
                ys.push_back(spot.y);
                dxs.push_back(spot.dx);
                dys.push_back(spot.dy);
            }
            across = line_through(xs, dxs);
            down = line_through(ys, dys);
            // ours is theirs moved by (dx, dy): theirs(p - d)
            fit.c -= fit.a * across.rest;
            fit.a *= 1 - across.slope;
            fit.f -= fit.e * down.rest;
            fit.e *= 1 - down.slope;
        }
        if (spots.size() < 60) continue;
        log.push_back(std::format("the laying from {}: size {:.5f} x {:.5f}, moved {:+.3f} {:+.3f}; {} spots, usually "
                                  "left over {:.3f} across {:.3f} up and down, agreeing {:.0f}% {:.0f}%",
                                  name, fit.a, fit.e, fit.c, fit.f, spots.size(), across.left_over, down.left_over,
                                  100 * across.agreeing, 100 * down.agreeing));
        const double left_over = across.left_over + down.left_over;
        // (less left over wins; of two alike, the one with more spots)
        if (!best || left_over < best->left_over || (left_over == best->left_over && spots.size() > best->spots))
            best = Found{fit, left_over, spots.size()};
    }
    const Fit fit = best ? best->fit : guess;
    out.scale_x = fit.a;
    out.shift_x = fit.c;
    out.scale_y = fit.e;
    out.shift_y = fit.f;

    // the brightness: on every still, the straight line from the other picture's values (as it lies on ours)
    // to ours, every 7th point of the inner picture; the middle of the stills' answers
    std::vector<double> gains, offsets;
    for (const StillPair *pair : pairs) {
        const cv::Mat laid = drawn(picture(pair->theirs), fit, /*in_float=*/false, cv::INTER_LINEAR);
        const cv::Mat mine = picture(pair->ours);
        double count = 0, sx = 0, sy = 0;
        std::vector<std::pair<double, double>> points;
        int64_t at = 0;
        for (int y = 40; y < 440; y++)
            for (int x = 40; x < 680; x++, at++)
                if (at % 7 == 0) {
                    points.emplace_back(static_cast<double>(laid.at<float>(y, x)),
                                        static_cast<double>(mine.at<float>(y, x)));
                    sx += points.back().first;
                    sy += points.back().second;
                    count += 1;
                }
        const double mx = sx / count, my = sy / count;
        double sxx = 0, sxy = 0;
        for (const auto &[x, y] : points) {
            sxx += (x - mx) * (x - mx);
            sxy += (x - mx) * (y - my);
        }
        const double slope = sxx > 0 ? sxy / sxx : 1.0;
        gains.push_back(slope);
        offsets.push_back(my - slope * mx);
    }
    out.gain = median(std::move(gains));
    out.offset = median(std::move(offsets));
    out.whole = std::abs(fit.a - 1) < 3e-4 && std::abs(fit.e - 1) < 3e-4 &&
                std::max(std::abs(fit.c - std::round(fit.c)), std::abs(fit.f - std::round(fit.f))) < 0.06;
    log.push_back(std::format("their picture on ours: size {:.4f} x {:.4f}, moved {:+.2f} {:+.2f}; brightness x{:.3f} "
                              "{:+.1f}; from {} stills; laid by {}",
                              fit.a, fit.e, fit.c, fit.f, out.gain, out.offset, out.stills,
                              out.whole ? "whole points" : "parts of a point"));
    return out;
}

} // namespace vsg::analysis
