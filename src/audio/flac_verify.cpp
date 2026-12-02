#include "audio/flac_verify.h"

#include <algorithm>
#include <format>

#include <json.hpp>

#include "base/file_map.h"
#include "base/pytext.h"
#include "media/hash.h"
#include "media/stream_tool.h"

namespace vsg::audio {

namespace {

constexpr int64_t kZeroChunkSamples = 1 << 16;

std::unexpected<Error> failed(std::string text) {
    return fail(Msg::AudioFinishFailed, std::move(text));
}

std::vector<std::string> decode_command(const std::string &ffmpeg, const std::string &path, int stream_index) {
    std::vector<std::string> cmd = {ffmpeg, "-v", "error", "-nostdin"};
    cmd.insert(cmd.end(), strict_decode_args().begin(), strict_decode_args().end());
    cmd.insert(cmd.end(),
               {"-i", path, "-map", std::format("0:a:{}", stream_index), "-f", "s32le", "-c:a", "pcm_s32le", "-"});
    return cmd;
}

// A tool error as the Python app words it for a failed decode: the runner's
// own sentence. A cancelled run stays what it is.
std::unexpected<Error> decode_failed(const Error &error) {
    if (error.code == Msg::ToolCancelled) return std::unexpected(error);
    return failed(error.text);
}

// Hands whole sample frames on, keeping the start of one whose rest has not
// arrived yet.
template <class Use>
void whole_frames(std::vector<uint8_t> &pending, size_t frame_bytes, std::span<const uint8_t> bytes, Use use) {
    if (!pending.empty()) {
        const size_t need = std::min(frame_bytes - pending.size(), bytes.size());
        pending.insert(pending.end(), bytes.begin(), bytes.begin() + static_cast<ptrdiff_t>(need));
        bytes = bytes.subspan(need);
        if (pending.size() < frame_bytes) return;
        use(std::span<const uint8_t>(pending));
        pending.clear();
    }
    const size_t usable = bytes.size() - bytes.size() % frame_bytes;
    if (usable) use(bytes.first(usable));
    pending.assign(bytes.begin() + static_cast<ptrdiff_t>(usable), bytes.end());
}

} // namespace

ExpectedScan::ExpectedScan(const SourceFormat &format, const EditPlan &plan)
    : plan_(plan), frame_bytes_(4 * static_cast<size_t>(format.channels)),
      // Keeps the top out_bits of each s32 sample, as the encoder does.
      keep_mask_(format.requantized() ? ~uint32_t{0} << (32 - format.out_bits()) : ~uint32_t{0}),
      digest_(std::make_unique<media::Sha256>()) {
    settle();
}

ExpectedScan::~ExpectedScan() = default;

void ExpectedScan::emit(std::span<const uint8_t> frames) {
    if (const auto &cap = plan_.max_output_samples()) {
        const int64_t room = cap->value - emitted_;
        if (room <= 0) return;
        frames = frames.first(std::min(frames.size(), static_cast<size_t>(room) * frame_bytes_));
    }
    if (keep_mask_ != ~uint32_t{0}) {
        scratch_.assign(frames.begin(), frames.end());
        for (size_t i = 0; i + 4 <= scratch_.size(); i += 4)
            for (size_t b = 0; b < 4; b++) scratch_[i + b] &= static_cast<uint8_t>(keep_mask_ >> (8 * b));
        frames = scratch_;
    }
    digest_->update(frames);
    emitted_ += static_cast<int64_t>(frames.size() / frame_bytes_);
}

void ExpectedScan::emit_silence(int64_t samples) {
    const std::vector<uint8_t> zeros(static_cast<size_t>(std::min(samples, kZeroChunkSamples)) * frame_bytes_, 0);
    while (samples > 0) {
        const int64_t n = std::min(samples, kZeroChunkSamples);
        emit(std::span(zeros).first(static_cast<size_t>(n) * frame_bytes_));
        samples -= n;
    }
}

// Produces every silence that comes next in the plan, up to the next take.
void ExpectedScan::settle() {
    while (op_ < plan_.ops().size()) {
        const Silence *silence = std::get_if<Silence>(&plan_.ops()[op_]);
        if (!silence) return;
        emit_silence(silence->samples.value);
        op_++;
    }
}

void ExpectedScan::take_frames(std::span<const uint8_t> data) {
    while (!data.empty()) {
        const int64_t frames = static_cast<int64_t>(data.size() / frame_bytes_);
        if (stopped_ || op_ >= plan_.ops().size()) { // only counting the source now
            position_ += frames;
            return;
        }
        const Take &take = std::get<Take>(plan_.ops()[op_]);
        if (position_ < take.start.value) { // skip to the take
            const int64_t skip = std::min(frames, take.start.value - position_);
            position_ += skip;
            data = data.subspan(static_cast<size_t>(skip) * frame_bytes_);
            continue;
        }
        if (!take.end) {
            emit(data);
            position_ += frames;
            return;
        }
        const int64_t n = std::min(frames, take.end->value - position_);
        if (n > 0) {
            emit(data.first(static_cast<size_t>(n) * frame_bytes_));
            position_ += n;
            data = data.subspan(static_cast<size_t>(n) * frame_bytes_);
        }
        if (position_ >= take.end->value) {
            op_++;
            settle();
        }
    }
}

void ExpectedScan::feed(std::span<const uint8_t> bytes) {
    whole_frames(pending_, frame_bytes_, bytes, [this](std::span<const uint8_t> frames) { take_frames(frames); });
}

Result<ExpectedOutput> ExpectedScan::finish() {
    // The source has ended. What the rest of the plan still gives: a silence
    // is produced; a take the source ended inside gives no more; a take the
    // source never reached ends everything, silences after it included.
    while (!stopped_ && op_ < plan_.ops().size()) {
        if (const Silence *silence = std::get_if<Silence>(&plan_.ops()[op_])) {
            emit_silence(silence->samples.value);
            op_++;
        } else if (position_ < std::get<Take>(plan_.ops()[op_]).start.value) {
            stopped_ = true;
        } else {
            op_++;
        }
    }
    if (!pending_.empty()) return failed("decoded stream ended mid-frame");
    return ExpectedOutput{Samples(position_), Samples(emitted_), digest_->hex()};
}

Result<ExpectedOutput> scan_expected(const std::string &source, int stream_index, const SourceFormat &format,
                                     const EditPlan &plan, const FlacTools &tools) {
    if (format.channels < 1) return failed("the source has no channels"); // Python: division by zero
    ExpectedScan scan(format, plan);
    const auto ran = media::stream_tool(
        decode_command(tools.ffmpeg, source, stream_index), "ffmpeg",
        [&](std::span<const uint8_t> bytes) { scan.feed(bytes); }, tools.cancel);
    if (!ran) return decode_failed(ran.error());
    return scan.finish();
}

Result<StreamInfo> parse_streaminfo(std::span<const uint8_t> head, const std::string &name) {
    // The Python app stops with an IndexError on a file that ends before the
    // sample total (26 bytes); the same refusal here.
    if (head.size() < 26 || !std::equal(head.begin(), head.begin() + 4, "fLaC") || (head[4] & 0x7F) != 0)
        return failed(std::format("{} does not start with a FLAC STREAMINFO block", name));
    const std::span<const uint8_t> i = head.subspan(8, std::min<size_t>(head.size() - 8, 34));
    StreamInfo info;
    info.sample_rate = i[10] << 12 | i[11] << 4 | i[12] >> 4;
    info.channels = ((i[12] >> 1) & 0x07) + 1;
    info.bits = (((i[12] & 0x01) << 4) | (i[13] >> 4)) + 1;
    info.total_samples =
        static_cast<int64_t>(i[13] & 0x0F) << 32 | static_cast<int64_t>(i[14]) << 24 | i[15] << 16 | i[16] << 8 | i[17];
    info.md5.assign(i.begin() + 18, i.end());
    return info;
}

Result<StreamInfo> read_streaminfo(const std::string &path) {
    const auto file = MappedFile::open(path);
    if (!file) return std::unexpected(file.error());
    return parse_streaminfo(file->bytes().first(std::min<size_t>(file->bytes().size(), 42)), path);
}

Result<std::vector<uint8_t>> canonical_bytes(std::span<const uint8_t> s32_frames, int bits) {
    const int width = (bits + 7) / 8;
    if ((width != 2 && width != 3) || bits < 1) return failed(std::format("unsupported bit depth {}", bits));
    std::vector<uint8_t> out;
    out.reserve(s32_frames.size() / 4 * static_cast<size_t>(width));
    for (size_t at = 0; at + 4 <= s32_frames.size(); at += 4) {
        const auto sample = static_cast<int32_t>(
            static_cast<uint32_t>(s32_frames[at]) | static_cast<uint32_t>(s32_frames[at + 1]) << 8 |
            static_cast<uint32_t>(s32_frames[at + 2]) << 16 | static_cast<uint32_t>(s32_frames[at + 3]) << 24);
        const int32_t value = sample >> (32 - bits); // the sign is carried down
        for (int b = 0; b < width; b++) out.push_back(static_cast<uint8_t>(value >> (8 * b)));
    }
    return out;
}

Result<OutputCheck> check_output(const std::string &out, const ExpectedOutput &expected, const SourceFormat &format,
                                 const FlacTools &tools) {
    if (format.channels < 1) return failed("the source has no channels");
    const size_t frame_bytes = 4 * static_cast<size_t>(format.channels);
    media::Sha256 digest;
    media::Md5 md5;
    std::vector<uint8_t> pending;
    int64_t count = 0;
    std::optional<Error> bad_depth;
    const auto ran = media::stream_tool(
        decode_command(tools.ffmpeg, out, 0), "ffmpeg",
        [&](std::span<const uint8_t> bytes) {
            whole_frames(pending, frame_bytes, bytes, [&](std::span<const uint8_t> frames) {
                digest.update(frames);
                const auto canonical = canonical_bytes(frames, format.out_bits());
                if (canonical)
                    md5.update(*canonical);
                else
                    bad_depth = canonical.error();
                count += static_cast<int64_t>(frames.size() / frame_bytes);
            });
        },
        tools.cancel);
    if (!ran) return decode_failed(ran.error());
    if (bad_depth) return std::unexpected(*bad_depth);
    if (!pending.empty()) return failed("decoded stream ended mid-frame");

    OutputCheck check;
    check.output_samples = Samples(count);
    if (count != expected.output_samples.value)
        check.problems.push_back(std::format("decoded {} samples, plan says {}", count, expected.output_samples.value));
    if (digest.hex() != expected.sha256)
        check.problems.emplace_back("decoded samples differ from the source/edit plan");

    const auto info = read_streaminfo(out);
    if (!info) return std::unexpected(info.error());
    if (info->total_samples != count)
        check.problems.push_back(std::format("STREAMINFO says {} samples, decoded {}", info->total_samples, count));
    const auto sum = md5.digest();
    if (!std::equal(info->md5.begin(), info->md5.end(), sum.begin(), sum.end()))
        check.problems.emplace_back("STREAMINFO MD5 does not match the decoded audio");
    if (info->sample_rate != format.sample_rate || info->channels != format.channels || info->bits != format.out_bits())
        check.problems.push_back(std::format("format {} Hz/{} ch/{}-bit, expected {} Hz/{} ch/{}-bit",
                                             info->sample_rate, info->channels, info->bits, format.sample_rate,
                                             format.channels, format.out_bits()));

    const auto probed = media::run_tool({tools.ffprobe, "-v", "error", "-select_streams", "a:0", "-show_entries",
                                         "stream=channel_layout", "-of", "json", out},
                                        tools.log, tools.cancel);
    if (!probed && probed.error().code == Msg::ToolCancelled) return std::unexpected(probed.error());
    std::optional<std::string> layout;
    if (probed) {
        const nlohmann::json parsed = nlohmann::json::parse(*probed, nullptr, false);
        if (parsed.is_object() && parsed.contains("streams") && parsed["streams"].is_array() &&
            !parsed["streams"].empty() && parsed["streams"][0].is_object() &&
            parsed["streams"][0].contains("channel_layout") && parsed["streams"][0]["channel_layout"].is_string())
            layout = parsed["streams"][0]["channel_layout"].get<std::string>();
    }
    const auto want = output_layout(format);
    if (!want) return std::unexpected(want.error());
    if (layout != *want)
        check.problems.push_back(std::format("channel layout reads back as {}, expected {}",
                                             layout ? py::repr_str(*layout) : std::string("None"),
                                             py::repr_str(*want)));
    return check;
}

} // namespace vsg::audio
