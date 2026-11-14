// Source separation: taking the vocals, or everything but them, out of a
// track before it is correlated, for pairs whose mixes differ (a dub against
// the original language). Port of the app's side of
// python/vsg_core/analysis/source_separation.py; the model itself runs in the
// GPU worker (src/gpu/separate.h).
//
// A long track is not given to the model whole. It is cut into windows of
// five minutes; the model is run on each with fifteen seconds of the real
// audio before and after it, so it never meets a made-up edge inside the
// part that is kept, and only the window's own part of the answer is kept.
// What the model needs in memory then depends on the window, not the track.

#ifndef VSG_ANALYSIS_SEPARATION_H
#define VSG_ANALYSIS_SEPARATION_H

#include <cstdint>
#include <vector>

namespace vsg::analysis {

inline constexpr int64_t kSeparationWindowSeconds = 300;
inline constexpr int64_t kSeparationContextSeconds = 15;

// Samples [start, end) of the answer come from running the model over
// samples [from, to).
struct SeparationWindow {
    int64_t start = 0, end = 0, from = 0, to = 0;
    bool operator==(const SeparationWindow &) const = default;
};

// The windows for a track of that many samples, with the window and the
// context given in samples. A track no longer than one window and one
// context is done in one pass.
std::vector<SeparationWindow> plan_separation(int64_t samples, int64_t window, int64_t context);

} // namespace vsg::analysis

#endif
