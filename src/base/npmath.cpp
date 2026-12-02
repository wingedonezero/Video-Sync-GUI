#include "base/npmath.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace vsg::np {

namespace {

// numpy's pairwise sum: a plain loop below 8 values, eight running sums up
// to 128, halves (cut on a multiple of 8) above that.
template <typename T> T pairwise(std::span<const T> a) {
    const size_t n = a.size();
    if (n < 8) {
        T total = 0;
        for (T v : a) total += v;
        return total;
    }
    if (n <= 128) {
        T r[8];
        for (size_t j = 0; j < 8; j++) r[j] = a[j];
        size_t i = 8;
        for (; i < n - (n % 8); i += 8)
            for (size_t j = 0; j < 8; j++) r[j] += a[i + j];
        T total = ((r[0] + r[1]) + (r[2] + r[3])) + ((r[4] + r[5]) + (r[6] + r[7]));
        for (; i < n; i++) total += a[i];
        return total;
    }
    size_t half = n / 2;
    half -= half % 8;
    return pairwise(a.first(half)) + pairwise(a.subspan(half));
}

} // namespace

double sum(std::span<const double> values) {
    return pairwise(values);
}
float sum(std::span<const float> values) {
    return pairwise(values);
}

double mean(std::span<const double> values) {
    if (values.empty()) return std::numeric_limits<double>::quiet_NaN();
    return sum(values) / static_cast<double>(values.size());
}

double median(std::span<const double> values) {
    const size_t n = values.size();
    if (n == 0) return std::numeric_limits<double>::quiet_NaN();
    for (double v : values)
        if (std::isnan(v)) return std::numeric_limits<double>::quiet_NaN();
    std::vector<double> sorted(values.begin(), values.end());
    std::sort(sorted.begin(), sorted.end());
    // numpy takes the mean of the middle one or two values (which makes the
    // median of -0.0 a plain 0.0: its sums start from 0.0)
    const std::span<const double> all(sorted);
    return n % 2 == 1 ? mean(all.subspan(n / 2, 1)) : mean(all.subspan(n / 2 - 1, 2));
}

double std(std::span<const double> values) {
    if (values.empty()) return std::numeric_limits<double>::quiet_NaN();
    const double n = static_cast<double>(values.size());
    const double centre = sum(values) / n;
    std::vector<double> squared(values.size());
    for (size_t i = 0; i < values.size(); i++) {
        const double d = values[i] - centre;
        squared[i] = d * d;
    }
    return std::sqrt(sum(squared) / n);
}

float std(std::span<const float> values) {
    if (values.empty()) return std::numeric_limits<float>::quiet_NaN();
    const float n = static_cast<float>(values.size());
    const float centre = sum(values) / n;
    std::vector<float> squared(values.size());
    for (size_t i = 0; i < values.size(); i++) {
        const float d = values[i] - centre;
        squared[i] = d * d;
    }
    return std::sqrt(sum(std::span<const float>(squared)) / n);
}

} // namespace vsg::np
