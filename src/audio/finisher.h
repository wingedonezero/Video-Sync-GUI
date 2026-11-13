// One edit plan carried out from start to end: read the source's format,
// scan the source, encode, check. Port of the Python app's
// python/vsg_core/audio_processing/finisher.py (finish).

#ifndef VSG_AUDIO_FINISHER_H
#define VSG_AUDIO_FINISHER_H

#include <functional>
#include <optional>
#include <string>

#include "audio/edit_plan.h"
#include "audio/flac_encode.h"
#include "audio/flac_verify.h"
#include "audio/samples.h"
#include "base/error.h"

namespace vsg::audio {

struct FinishResult {
    SourceFormat format;
    ExpectedOutput expected;
    Tags tags;
    std::optional<OutputCheck> check; // empty when the encode itself failed
    std::string out;

    bool ok() const { return check && check->ok(); }
    // The FLAC's layout is one of FLAC's own channel orders.
    bool native_layout() const;
};

// The tags of the finished file, made once the source has been counted.
using TagsFor = std::function<Result<Tags>(const ExpectedOutput &)>;

// Makes out from audio stream stream_index of source by plan and checks it.
// When the check fails (or the encode does), the result says so and the
// partial output is removed: the caller keeps the original track. An error
// (AudioFinishFailed) is a stage that could not run at all: an unreadable
// source, or a strict decode that met a damaged or lossy frame.
Result<FinishResult> finish(const std::string &source, int stream_index, const EditPlan &plan, const std::string &out,
                            const TagsFor &tags, const FlacTools &tools);

} // namespace vsg::audio

#endif
