#include "analysis/separation.h"

#include <algorithm>

namespace vsg::analysis {

// run_separation in the Python app's worker script.
std::vector<SeparationWindow> plan_separation(int64_t samples, int64_t window, int64_t context) {
    if (window <= 0 || samples <= window + context) return {{0, samples, 0, samples}};
    std::vector<SeparationWindow> windows;
    for (int64_t start = 0; start < samples; start += window) {
        const int64_t end = std::min(samples, start + window);
        windows.push_back({start, end, std::max<int64_t>(0, start - context), std::min(samples, end + context)});
    }
    return windows;
}

} // namespace vsg::analysis
