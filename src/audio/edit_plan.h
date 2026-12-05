// The edit plan: what a finished audio track is made of, as an ordered list
// of pieces of the decoded source and runs of digital silence, with an
// optional cap on the total length (the end trim). Port of the Python app's
// Take / Silence / EditPlan / SourceFormat
// (python/vsg_core/audio_processing/types.py).
//
// All positions and lengths are whole samples of the source. Nothing here
// touches audio data: the plan is carried out by the finisher.

#ifndef VSG_AUDIO_EDIT_PLAN_H
#define VSG_AUDIO_EDIT_PLAN_H

#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/error.h"
#include "base/types.h"

namespace vsg::audio {

// Copy source samples [start, end); no end means to the end of the source.
struct Take {
    Samples start{0};
    std::optional<Samples> end;
};

// Insert this many samples of digital zero (per channel).
struct Silence {
    Samples samples{0};
};

using EditOp = std::variant<Take, Silence>;

// An ordered output timeline built from the source. Only made through
// make(), which refuses a plan that cannot be carried out in one pass over
// the source: takes must be ascending and must not overlap, no take may
// follow one that runs to the end (a silence may), a silence or a cap must be
// positive.
class EditPlan {
  public:
    static Result<EditPlan> make(std::vector<EditOp> ops, std::optional<Samples> max_output_samples = std::nullopt);

    const std::vector<EditOp> &ops() const { return ops_; }
    const std::optional<Samples> &max_output_samples() const { return max_output_samples_; }

    // Every silence in the plan, added up.
    Samples silence_samples() const;

    // The plan in the short form written into the finished file's tags:
    // "S520 T0-48000 S2400 T48000- C960000". S: silence (samples), T: source
    // samples [start, end) with an open end running to the source's end,
    // C: the output is capped at that many samples.
    std::string to_string() const;

    // The same plan without its cap.
    EditPlan without_cap() const;

  private:
    EditPlan() = default;
    std::vector<EditOp> ops_;
    std::optional<Samples> max_output_samples_;
};

// The exact PCM format of one source audio stream as the decoder produces it.
struct SourceFormat {
    std::string codec_name;
    int64_t sample_rate = 0;
    int channels = 0;
    std::optional<std::string> channel_layout; // absent: the stream names none
    int bits = 0;                              // declared bits per sample (16, 20, 24); 0 when not declared
    std::string sample_fmt;                    // the decoder's sample format ("s32", "fltp")

    bool is_float() const { return sample_fmt.starts_with("flt") || sample_fmt.starts_with("dbl"); }
    // The FLAC cannot hold the decoded samples exactly: floating-point
    // decodes (lossy codecs, float PCM) and integer audio deeper than 24 bits
    // are stored as 24-bit, dropping what is below.
    bool requantized() const { return is_float() || bits > 24; }
    // The FLAC's bit depth: the source's own for integer audio, else 24.
    int out_bits() const { return requantized() ? 24 : bits; }
    const char *flac_sample_fmt() const { return out_bits() <= 16 ? "s16" : "s32"; }
};

} // namespace vsg::audio

#endif
