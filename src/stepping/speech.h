// Is anyone speaking where a cut falls: every audio track of the source
// asked at the place, by the Silero speech model. Port of
// python/vsg_core/correction/stepping/silero_vad.py (what the model's
// numbers mean) and of _validate_tracks_silero in boundary_refiner.py.
//
// The model itself runs in the GPU worker (src/gpu/vad.h), on the CPU; its
// numbers come in as a function. For each track two seconds around the
// place are decoded by ffmpeg (one channel, 16 kHz); the model gives, for
// every 32 ms of them, how likely speech is; pieces at or above the
// threshold in a row are a stretch of speech; and the track's level in the
// 100 ms from one second into those two seconds is measured. From the two a
// word for the track: "TRUE SILENCE" (under -100 dB), "SILENCE" (under
// -70), "QUIET" (no speech, under -40), "CROSSFADE" (no speech), "⚠ SPEECH".
// Nothing is moved by it: it is said in the log and kept for the audit.

#ifndef VSG_STEPPING_SPEECH_H
#define VSG_STEPPING_SPEECH_H

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "base/error.h"
#include "stepping/types.h"

namespace vsg::stepping {

// The sample rate the model takes, and how many samples it takes at a time.
inline constexpr int64_t kSpeechRate = 16000;
inline constexpr int64_t kSpeechChunk = 512;

// The stretches of speech (start and end in seconds) in `samples` samples
// of audio, from the model's number for each piece of 512 (one for every
// whole piece but the last: gpu/vad.h). A stretch shorter than
// min_speech_ms is dropped; two that are less than min_silence_ms apart are
// made one.
std::vector<std::pair<double, double>> speech_regions(std::span<const float> probabilities, int64_t samples,
                                                      double threshold = 0.5, double min_speech_ms = 50.0,
                                                      double min_silence_ms = 50.0);

// ffmpeg's arguments for the two seconds of one audio track around a place
// (the program first): one channel, 16 kHz, 32-bit floats.
std::vector<std::string> speech_decode_command(const std::string &ffmpeg, const std::string &file, int64_t stream_index,
                                               double edit_time_s);

// The two seconds of a track around a place, or nothing when the track
// cannot be decoded; and the model's numbers for a piece of 16 kHz audio (a
// failure of the model is an error: the Python app raises there too).
using DecodeSpeechWindow = std::function<std::optional<std::vector<float>>(int64_t stream_index, double edit_time_s)>;
using SpeechProbabilities = std::function<Result<std::vector<float>>(std::span<const float> pcm_16k)>;

// Every track looked at where the cut falls, in the tracks' order, with the
// Python app's line for each. A track that does not decode is
// "DECODE_ERROR", without a line.
Result<std::vector<TrackValidation>> validate_tracks(const std::vector<std::pair<std::string, int64_t>> &track_streams,
                                                     double edit_time_s, double threshold,
                                                     const DecodeSpeechWindow &decode,
                                                     const SpeechProbabilities &probabilities,
                                                     std::vector<std::string> &log);

} // namespace vsg::stepping

#endif
