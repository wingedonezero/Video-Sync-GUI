// Exact sample arithmetic for putting a delay into the audio itself. Port of
// the Python app's samples.py and of the tag text in finisher.py
// (python/vsg_core/audio_processing/).
//
// Everything is whole nanoseconds and whole samples. A delay becomes the
// nearest whole sample, an exact half going away from zero (C's llround), so
// the audio lands within half a sample of the measured delay and what is left
// over is known exactly.

#ifndef VSG_AUDIO_SAMPLES_H
#define VSG_AUDIO_SAMPLES_H

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "audio/edit_plan.h"
#include "base/error.h"
#include "base/types.h"

namespace vsg::audio {

// A delay in milliseconds as the analysis reports it (-10.834789) in whole
// nanoseconds. The product is rounded as Python's round() does: this is the
// one place a measured, fractional value enters the exact arithmetic.
Ns ms_to_ns(double ms);

// The nearest whole sample to ns at rate samples per second; an exact half
// rounds away from zero. rate is above 0.
Samples ns_to_samples(Ns ns, int64_t rate);

// How a delay is realised in samples.
struct DelayBake {
    Ns delay{0};
    int64_t rate = 0;
    Samples samples{0}; // above 0: silence added at the start; below: samples cut

    Samples silence_added() const { return Samples(samples.value > 0 ? samples.value : 0); }
    Samples trimmed_start() const { return Samples(samples.value < 0 ? -samples.value : 0); }
    // Realised minus requested delay, in nanoseconds: at most half a sample
    // either way. A fraction, so a double; computed as the Python app does.
    double residual_ns() const;
};

DelayBake bake_delay(Ns delay, int64_t rate);

// The output samples that fit before the video's end (nearest whole sample).
// An error when the video end is not positive.
Result<Samples> end_cap_samples(Ns video_end, int64_t rate);

// The plan for a plain track: silence or a start cut, then everything else,
// capped at max_output_samples when given.
Result<EditPlan> plan_for_delay(const DelayBake &bake, std::optional<Samples> max_output_samples = std::nullopt);

// The length of the planned output for a source of source_samples.
Samples expected_output_samples(const EditPlan &plan, Samples source_samples);

// The samples the end cap removes beyond what the plan itself keeps.
Samples trimmed_end_samples(const EditPlan &plan, Samples source_samples);

// A finished file's tags, in the order they are written into it.
using Tags = std::vector<std::pair<std::string, std::string>>;

// The tags written into a finished file, describing every edit in the plan:
// VSG_DELAY_MS, VSG_SILENCE_SAMPLES_ADDED, VSG_SAMPLES_TRIMMED_START,
// VSG_SAMPLES_TRIMMED_END, VSG_SOURCE_CODEC, VSG_EDIT_PLAN. delay_ms is the
// track's (starting) delay; silence added counts every insert, the start trim
// only the cut before the first take.
Tags edit_tags(double delay_ms, const EditPlan &plan, const std::string &source_codec, Samples source_samples);

// The tags of a plain delay (plan made from bake). An error when the plan's
// silence is not the delay's: the two do not belong together.
Result<Tags> delay_tags(double delay_ms, const DelayBake &bake, const EditPlan &plan, const std::string &source_codec,
                        Samples source_samples);

} // namespace vsg::audio

#endif
