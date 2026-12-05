#include "analysis/decode.h"

#include <algorithm>
#include <cstring>
#include <format>

#include "base/pytext.h"
#include "media/stream_tool.h"

namespace vsg::analysis {

std::vector<std::string> decode_command(const std::string &ffmpeg, const std::string &file, int64_t stream_index,
                                        int64_t sample_rate, bool use_soxr) {
    std::vector<std::string> cmd = {ffmpeg, "-nostdin", "-v",   "error",
                                    "-i",   file,       "-map", std::format("0:a:{}", stream_index)};
    if (use_soxr) cmd.insert(cmd.end(), {"-resampler", "soxr"});
    cmd.insert(cmd.end(), {"-ac", "1", "-ar", std::to_string(sample_rate), "-f", "f32le", "-"});
    return cmd;
}

void DecodeSink::feed(std::span<const uint8_t> bytes) {
    total_ += bytes.size();
    if (first_.size() < 100) {
        const size_t take = std::min(bytes.size(), 100 - first_.size());
        first_.insert(first_.end(), bytes.begin(), bytes.begin() + static_cast<ptrdiff_t>(take));
    }
    size_t at = 0;
    // a sample begun in the piece before
    while (pending_count_ > 0 && pending_count_ < 4 && at < bytes.size()) pending_[pending_count_++] = bytes[at++];
    if (pending_count_ == 4) {
        float value;
        std::memcpy(&value, pending_, 4);
        samples_.push_back(value);
        pending_count_ = 0;
    }
    const size_t whole = (bytes.size() - at) / 4;
    const size_t before = samples_.size();
    samples_.resize(before + whole);
    if (whole)
        std::memcpy(samples_.data() + before, bytes.data() + at, whole * 4); // the file's byte order is this machine's
    at += whole * 4;
    while (at < bytes.size()) pending_[pending_count_++] = bytes[at++];
}

DecodedAudio DecodeSink::finish(const std::string &file_name) {
    DecodedAudio out;
    auto info = [&](std::string text) { out.log.push_back({LogLevel::Info, Msg::None, std::move(text)}); };
    info(std::format("[DECODE RAW] Received {} bytes for {}", total_, file_name));
    // The first 100 bytes as hex, to spot text or garbage.
    std::string hex;
    for (uint8_t byte : first_) hex += std::format("{}{:02x}", hex.empty() ? "" : " ", byte);
    info(std::format("[DECODE RAW] First 100 bytes (hex): {}", hex));
    // Do the first 50 bytes read as plain text (an error message in the
    // data)? Any byte of 0x80 or above says no. Digital silence says yes.
    const size_t look = std::min<size_t>(first_.size(), 50);
    if (std::all_of(first_.begin(), first_.begin() + static_cast<ptrdiff_t>(look), [](uint8_t b) { return b < 0x80; }))
        out.log.push_back({LogLevel::Warning, Msg::AnalysisDecodeLooksLikeText,
                           std::format("[DECODE RAW] WARNING: First bytes decode as ASCII: {}",
                                       py::repr_str({reinterpret_cast<const char *>(first_.data()), look}))});
    if (pending_count_ > 0)
        info(std::format("[BUFFER ALIGNMENT] Trimmed {} bytes from {} (likely Opus/other codec)", pending_count_,
                         file_name));
    out.samples = std::move(samples_);
    return out;
}

Result<DecodedAudio> decode_audio(const std::string &file, int64_t stream_index, int64_t sample_rate, bool use_soxr,
                                  const std::string &ffmpeg, const std::atomic<bool> *cancel) {
    DecodeSink sink;
    const auto ran = media::run_tool_bytes(
        decode_command(ffmpeg, file, stream_index, sample_rate, use_soxr),
        [&](std::span<const uint8_t> bytes) { sink.feed(bytes); }, cancel);
    if (!ran && ran.error().code == Msg::ToolCancelled) return std::unexpected(ran.error());
    const std::string name = py::path_name(file);
    if (!ran || sink.bytes() == 0)
        return fail(Msg::AnalysisDecodeFailed, std::format("ffmpeg decode failed for {}", name));
    return sink.finish(name);
}

} // namespace vsg::analysis
