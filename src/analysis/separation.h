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
#include <string>
#include <vector>

#include "analysis/note.h"
#include "base/error.h"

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

// Which part of the audio a mode keeps, in the worker's words: "instrumental"
// or "vocals". Empty: the mode ("none", or anything else) asks for no
// separation.
std::string separation_target(const std::string &mode);

// How long separating one track may take: the setting for every five minutes
// of its audio, two hours at most; a setting of 0 or less is two hours.
// With the Python app's log line for it.
struct SeparationTimeout {
    int64_t seconds = 0;
    std::vector<Note> log;
};
SeparationTimeout separation_timeout(int64_t samples, int64_t rate, int64_t timeout_seconds);

// A model found in the model folder, ready for the worker.
struct SeparationModel {
    std::string weights; // the weights file
};

// The model a settings name stands for. For a Demucs model the name is that
// of a short text file (htdemucs.yaml) which lists the model by a signature
// ("models: ['955717e8']"); the weights are in "<signature>-<checksum>.th"
// next to it, the checksum being the first digits of the file's SHA-256.
// The checksum is verified, as the Python library does when it loads the
// file: a damaged download is found here, not as a wrong delay later.
//
// SeparationModelMissing when the file or its weights are not there,
// SeparationModelInvalid when they are not what they should be,
// SeparationModelUnsupported for a kind of model the app cannot run.
Result<SeparationModel> find_separation_model(const std::string &folder, const std::string &name);

} // namespace vsg::analysis

#endif
