// Proving that a finished FLAC is exactly what its edit plan says, without
// holding a track in memory. Port of the Python app's
// python/vsg_core/audio_processing/verify.py.
//
// 1. scan_expected decodes the source once and hashes the samples the plan
//    must produce (pieces of the source and zeros, the end cap applied). It
//    also counts the source, which the tags need before encoding.
// 2. check_output decodes the FLAC, hashes it the same way and compares,
//    then checks the FLAC's own header (the sample total and the MD5 of its
//    samples, computed here from the decoded samples in FLAC's byte form)
//    and the stream's format (rate, channels, bit depth, channel layout).
//
// Both decodes go to signed 32-bit, so equal hashes mean equal sample values.
// For a source that is requantized (a floating-point decode, such as a lossy
// codec) the expected samples are cut to the FLAC's 24 bits first, exactly as
// the encoder cuts them. Both decodes are strict (flac_encode.h): a damaged
// frame fails the decode instead of vanishing from both sides alike.

#ifndef VSG_AUDIO_FLAC_VERIFY_H
#define VSG_AUDIO_FLAC_VERIFY_H

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "audio/edit_plan.h"
#include "audio/flac_encode.h"
#include "base/error.h"
#include "base/types.h"

namespace vsg::media {
class Sha256;
}

namespace vsg::audio {

struct ExpectedOutput {
    Samples source_samples{0}; // per channel, the whole decoded source
    Samples output_samples{0}; // per channel, what the plan yields
    std::string sha256;        // of the expected decoded output as s32le
};

// The scan itself, fed the source's decoded samples (s32le, channels
// interleaved) in pieces of any size.
class ExpectedScan {
  public:
    ExpectedScan(const SourceFormat &format, const EditPlan &plan);
    ~ExpectedScan();
    ExpectedScan(const ExpectedScan &) = delete;
    ExpectedScan &operator=(const ExpectedScan &) = delete;

    void feed(std::span<const uint8_t> bytes);
    // After the last piece. AudioFinishFailed when the decode ended inside a
    // sample frame.
    Result<ExpectedOutput> finish();

  private:
    void emit(std::span<const uint8_t> frames);
    void emit_silence(int64_t samples);
    void settle();
    void take_frames(std::span<const uint8_t> frames);

    EditPlan plan_;
    size_t frame_bytes_;
    uint32_t keep_mask_; // the bits of a sample that are kept; all of them unless requantized
    std::unique_ptr<media::Sha256> digest_;
    std::vector<uint8_t> pending_; // the start of a sample frame whose rest has not arrived
    std::vector<uint8_t> scratch_;
    size_t op_ = 0;
    int64_t position_ = 0; // source frames consumed
    int64_t emitted_ = 0;
    bool stopped_ = false; // the source ended before a take began: nothing more is produced
};

// Decodes audio stream stream_index of source with ffmpeg and scans it.
Result<ExpectedOutput> scan_expected(const std::string &source, int stream_index, const SourceFormat &format,
                                     const EditPlan &plan, const FlacTools &tools);

// What a FLAC file's first block says about it.
struct StreamInfo {
    int64_t sample_rate = 0;
    int channels = 0;
    int bits = 0;
    int64_t total_samples = 0;
    std::vector<uint8_t> md5; // 16 bytes; fewer when the file ends inside them
};

// head: the file's first 42 bytes (at least 26: up to the sample total).
// name is the file's, for the error.
Result<StreamInfo> parse_streaminfo(std::span<const uint8_t> head, const std::string &name);
Result<StreamInfo> read_streaminfo(const std::string &path);

// What FLAC's MD5 is taken over, for samples decoded as left-aligned s32:
// each sample as a signed little-endian number of ceil(bits / 8) bytes,
// channels interleaved. bits is 16, 20 or 24.
Result<std::vector<uint8_t>> canonical_bytes(std::span<const uint8_t> s32_frames, int bits);

struct OutputCheck {
    Samples output_samples{0};
    std::vector<std::string> problems;
    bool ok() const { return problems.empty(); }
};

// Decodes out and checks it against what was expected and against its own
// header. An error only when the decode itself fails.
Result<OutputCheck> check_output(const std::string &out, const ExpectedOutput &expected, const SourceFormat &format,
                                 const FlacTools &tools);

} // namespace vsg::audio

#endif
