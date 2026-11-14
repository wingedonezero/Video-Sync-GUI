// Grouping delays that lie close together (DBSCAN), as the Python app does
// with scikit-learn's DBSCAN on one column of values:
// DBSCAN(eps, min_samples).fit(values.reshape(-1, 1)).labels_.
//
// Two values are neighbours when they are at most eps apart. A value with at
// least min_samples neighbours (itself counted) is a core value; core values
// that are neighbours belong to one group, together with every value near
// one of them. What is left is noise.
//
// "At most eps apart" is |x - y| <= eps here. scikit-learn searches with a
// tree and, for two values eps apart to the last digit, its answer depends
// on how the tree happened to split; away from that edge the two agree.

#ifndef VSG_ANALYSIS_DBSCAN_H
#define VSG_ANALYSIS_DBSCAN_H

#include <cstdint>
#include <span>
#include <vector>

namespace vsg::analysis {

inline constexpr int64_t kNoise = -1;

// One label per value: kNoise, or its group's number. Groups are numbered
// from 0 in the order of their first core value; a value near core values of
// two groups goes to the lower-numbered one.
std::vector<int64_t> dbscan(std::span<const double> values, double eps, int64_t min_samples);

} // namespace vsg::analysis

#endif
