// The stepped source's audio track as the place-finding and the trial track
// take it: its own sample rate, one channel, 32-bit samples, all in memory.
// Port of the two helpers of
// python/vsg_core/correction/stepping/audio_assembly.py (get_audio_properties,
// decode_to_memory).

#ifndef VSG_STEPPING_DECODE_H
#define VSG_STEPPING_DECODE_H

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"

namespace vsg::stepping {

struct AudioProperties {
    int64_t channels = 2;
    std::string channel_layout;
    int64_t sample_rate = 48000;
};

// ffprobe's arguments for one audio stream's channels, layout and rate (the
// program first), and what its answer says. Where the answer names no
// layout, the usual one for the channel count is taken.
std::vector<std::string> audio_properties_command(const std::string &ffprobe, const std::string &file,
                                                  int64_t stream_index);
Result<AudioProperties> audio_properties_of(std::string_view ffprobe_json);

// ffmpeg's arguments for the decode (the program first).
std::vector<std::string> pcm_decode_command(const std::string &ffmpeg, const std::string &file, int64_t stream_index,
                                            int64_t sample_rate, int64_t channels);

// The samples from ffmpeg's bytes, fed in pieces of any size; bytes that do
// not fill a last sample are dropped (and counted).
class PcmSink {
  public:
    void feed(const uint8_t *bytes, size_t count);
    std::vector<int32_t> take() { return std::move(samples_); }
    size_t dropped_bytes() const { return pending_count_; }
    size_t bytes() const { return total_; }

  private:
    std::vector<int32_t> samples_;
    uint8_t pending_[4] = {0, 0, 0, 0};
    size_t pending_count_ = 0;
    size_t total_ = 0;
};

// Runs the decode. The Python app's lines about it go to `log`.
// SteppingAudioUnreadable when ffmpeg fails or gives nothing.
Result<std::vector<int32_t>> decode_to_memory(const std::string &file, int64_t stream_index, int64_t sample_rate,
                                              int64_t channels, const std::string &ffmpeg,
                                              std::vector<std::string> &log, const std::atomic<bool> *cancel = nullptr);

} // namespace vsg::stepping

#endif
