#include "analysis/dbscan.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace vsg::analysis {

std::vector<int64_t> dbscan(std::span<const double> values, double eps, int64_t min_samples) {
    const size_t n = values.size();
    // In sorted order a value's neighbours are one stretch around it, so a
    // stretch per value replaces a list of neighbours per value.
    std::vector<size_t> order(n);
    std::iota(order.begin(), order.end(), size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return values[a] < values[b]; });
    std::vector<size_t> place(n); // where each value is in the sorted order
    for (size_t p = 0; p < n; p++) place[order[p]] = p;
    auto near = [&](size_t p, size_t q) { return std::fabs(values[order[p]] - values[order[q]]) <= eps; };
    std::vector<size_t> first(n), end(n); // the stretch [first, end) of each sorted place
    std::vector<bool> core(n);
    for (size_t p = 0; p < n; p++) {
        size_t lo = p, hi = p;
        const bool self = near(p, p); // (false only for a value that is not a number)
        while (lo > 0 && near(p, lo - 1)) lo--;
        while (hi + 1 < n && near(p, hi + 1)) hi++;
        first[p] = lo;
        end[p] = self ? hi + 1 : lo;
        core[p] = static_cast<int64_t>(end[p] - first[p]) >= min_samples;
    }

    // scikit-learn's walk: every unlabelled core value, in the order given,
    // starts a group and everything reachable from it joins.
    std::vector<int64_t> labels(n, kNoise);
    int64_t label = 0;
    std::vector<size_t> stack;
    for (size_t i = 0; i < n; i++) {
        if (labels[i] != kNoise || !core[place[i]]) continue;
        stack.assign(1, place[i]);
        while (!stack.empty()) {
            const size_t p = stack.back();
            stack.pop_back();
            if (labels[order[p]] != kNoise) continue;
            labels[order[p]] = label;
            if (!core[p]) continue;
            for (size_t q = first[p]; q < end[p]; q++)
                if (labels[order[q]] == kNoise) stack.push_back(q);
        }
        label++;
    }
    return labels;
}

} // namespace vsg::analysis
