// The edit list made exact edits over the source's samples. Port of
// python/vsg_core/correction/stepping/edit_plan.py.
//
// The same edits make the mono trial track that is checked against Source 1
// and every finished track of the source (the audio finisher), so the check
// tests what the output gets.
//
//   - The delay at the start (the first entry's, plus the start offset) is
//     always put in, to the nearest sample: silence when it is above 0, a
//     cut when below.
//   - At every later entry the change of delay is put in: a growth of more
//     than 10 ms is that much silence, any fall is that much cut from the
//     start of the entry's piece, and a growth of 10 ms or less is left out
//     and reported (it is the groups' own unsteadiness, not a step).
//   - A piece begins and ends at the entries' times, rounded to the nearest
//     sample.

#ifndef VSG_STEPPING_EDITS_H
#define VSG_STEPPING_EDITS_H

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "audio/edit_plan.h"
#include "base/error.h"
#include "stepping/types.h"

namespace vsg::stepping {

// A growth of the delay up to this size between two entries is not put in.
inline constexpr double kSmallStepMs = 10.0;

struct IgnoredStep {
    double at_s = 0; // the entry's start in the source
    double step_ms = 0;
};

struct SteppingEdits {
    std::vector<audio::EditOp> ops;
    double start_delay_ms = 0; // the first entry's delay plus the start offset
    Samples start_samples{0};  // what was put in for it: above 0 silence, below 0 samples cut
    std::vector<IgnoredStep> ignored_steps;
};

// The edits at `rate` samples per second. Refused (SteppingEditsRefused,
// with the Python app's words): an empty list, and a cut longer than the
// piece it is taken from. The lines logged up to there stay in `log`.
Result<SteppingEdits> edl_to_edits(std::span<const Segment> edl, int64_t rate, double start_offset_ms,
                                   std::vector<std::string> &log);

// The edits carried out on samples held in memory (interleaved, `channels`
// to a moment): for the small trial track. A piece that reaches past the
// samples there are ends with them.
std::vector<int32_t> render_edits(std::span<const int32_t> pcm, int64_t channels, std::span<const audio::EditOp> ops);

} // namespace vsg::stepping

#endif
