// Decoding one audio stream to samples for correlation: mono, 32-bit floats,
// at a given rate, by ffmpeg. Port of decode_audio in the Python app's
// python/vsg_core/analysis/correlation/decode.py.

#ifndef VSG_ANALYSIS_DECODE_H
#define VSG_ANALYSIS_DECODE_H

#include <atomic>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "analysis/note.h"
#include "base/error.h"

namespace vsg::analysis {

// The sample rate all correlation work is done at.
inline constexpr int64_t kDefaultSampleRate = 48000;

// ffmpeg's arguments for the decode, the program first. stream_index counts
// the file's audio streams from 0. use_soxr asks for the soxr resampler.
std::vector<std::string> decode_command(const std::string &ffmpeg, const std::string &file, int64_t stream_index,
                                        int64_t sample_rate, bool use_soxr);

struct DecodedAudio {
    std::vector<float> samples;
    std::vector<Note> log;
};

// What ffmpeg's output becomes, fed in pieces of any size: the samples (bytes
// that do not fill a last sample are dropped) and the log lines the Python
// app writes about the data it received.
class DecodeSink {
  public:
    void feed(std::span<const uint8_t> bytes);
    size_t bytes() const { return total_; }
    // file_name: the file's name without its folder, for the log.
    DecodedAudio finish(const std::string &file_name);

  private:
    std::vector<float> samples_;
    std::vector<uint8_t> first_; // the first 100 bytes, for the log
    uint8_t pending_[4] = {0, 0, 0, 0};
    size_t pending_count_ = 0;
    size_t total_ = 0;
};

// Runs the decode. AnalysisDecodeFailed when ffmpeg fails or gives nothing.
Result<DecodedAudio> decode_audio(const std::string &file, int64_t stream_index, int64_t sample_rate, bool use_soxr,
                                  const std::string &ffmpeg, const std::atomic<bool> *cancel = nullptr);

} // namespace vsg::analysis

#endif
