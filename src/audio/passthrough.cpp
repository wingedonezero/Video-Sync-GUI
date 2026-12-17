#include "audio/passthrough.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <set>
#include <utility>

#include "audio/dialnorm.h"
#include "audio/ogg_opus.h"
#include "base/file_map.h"
#include "base/pytext.h"

namespace vsg::audio {

namespace {

// Times in nanoseconds times a sample rate pass 64 bits on a long track.
using Wide = __int128;
using Bytes = std::span<const uint8_t>;

constexpr int64_t kNs = 1'000'000'000;
// Units edited and checked together when removing dialogue normalisation.
// The Python app works in batches of this size and names a batch's first
// unit in what its check reports; the same batches give the same reports.
constexpr size_t kDialnormBlock = 8192;
// Opus decoders settle within 80 ms; RFC 7845 4.6 recommends that much
// before the first sample that is heard.
constexpr int64_t kOpusPreroll = 3840;
constexpr size_t kWavHead = 65536;

// Division rounding down (Python's //) and up; b is above 0.
Wide floor_div(Wide a, Wide b) {
    Wide q = a / b;
    if (a % b != 0 && (a < 0) != (b < 0)) q--;
    return q;
}
Wide ceil_div(Wide a, Wide b) {
    return -floor_div(-a, b);
}

// The nearest whole millisecond of num/den seconds, a half going up.
int64_t round_ms(Wide num, Wide den) {
    return static_cast<int64_t>(floor_div(2000 * num + den, 2 * den));
}

std::unexpected<Error> refuse(std::string text) {
    return fail(Msg::AudioCutRefused, std::move(text));
}

Bytes part(Bytes data, size_t from, size_t count) {
    from = std::min(from, data.size());
    return data.subspan(from, std::min(count, data.size() - from));
}

bool same_bytes(Bytes a, Bytes b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
}

std::string joined(const std::vector<std::string> &items) {
    std::string out;
    for (const std::string &item : items) out += (out.empty() ? "" : "; ") + item;
    return out;
}

// A file being written; the first failure is kept and reported by close().
class OutFile {
  public:
    explicit OutFile(const std::string &path) : path_(path), file_(std::fopen(path.c_str(), "wb")) {
        if (!file_) error_ = errno;
    }
    OutFile(const OutFile &) = delete;
    OutFile &operator=(const OutFile &) = delete;
    ~OutFile() {
        if (file_) std::fclose(file_);
    }

    void write(Bytes bytes) {
        if (!file_ || bytes.empty()) return;
        if (std::fwrite(bytes.data(), 1, bytes.size(), file_) != bytes.size() && !error_) error_ = errno ? errno : EIO;
    }

    Result<void> close() {
        if (file_) {
            if (std::fclose(file_) != 0 && !error_) error_ = errno;
            file_ = nullptr;
        }
        if (error_) return fail(Msg::FileWriteFailed, std::format("cannot write {}: {}", path_, std::strerror(error_)));
        return {};
    }

  private:
    std::string path_;
    std::FILE *file_;
    int error_ = 0;
};

// ---- byte codecs ----

struct Piece {
    size_t offset, size;
};

// The AC-3 / E-AC-3 frames of a run of whole units.
Result<std::vector<Piece>> split_frames(Bytes data) {
    std::vector<Piece> frames;
    size_t pos = 0;
    while (pos < data.size()) {
        const auto header = ac3_header(data, pos);
        if (!header) return refuse("units do not split into AC-3 frames");
        const size_t size = static_cast<size_t>(header->size);
        frames.push_back({pos, std::min(size, data.size() - pos)});
        pos += size;
    }
    return frames;
}

struct Block {
    size_t unit;  // the batch's first unit
    size_t bytes; // of all its units
};

std::vector<Block> unit_blocks(const FrameMap &map, const FramePlan &plan) {
    std::vector<Block> blocks;
    for (size_t i = plan.first; i <= plan.last; i += kDialnormBlock) {
        const size_t j = std::min(i + kDialnormBlock, plan.last + 1);
        blocks.push_back({i, static_cast<size_t>(map.pos[j - 1] + map.size[j - 1] - map.pos[i])});
    }
    return blocks;
}

// Writes the kept units; gives the frames the dialogue normalisation edit changed.
Result<int64_t> write_frames(Bytes src, const FrameMap &map, const FramePlan &plan, const std::string &dst,
                             bool dialnorm) {
    const size_t start = static_cast<size_t>(map.pos[plan.first]);
    const size_t end = static_cast<size_t>(map.pos[plan.last] + map.size[plan.last]);
    OutFile out(dst);
    int64_t changed = 0;
    if (!dialnorm) {
        out.write(src.subspan(start, end - start));
    } else {
        std::vector<uint8_t> block;
        for (const Block &b : unit_blocks(map, plan)) {
            const Bytes from = part(src, static_cast<size_t>(map.pos[b.unit]), b.bytes);
            block.assign(from.begin(), from.end());
            const auto frames = split_frames(block);
            if (!frames) return std::unexpected(frames.error());
            for (const Piece &frame : *frames) {
                // A frame the edit cannot read (the Python app stops with an
                // exception there): the track is not cut.
                const auto edited = remove_dialnorm_frame(std::span(block).subspan(frame.offset, frame.size));
                if (!edited) return refuse(edited.error().text);
                changed += *edited;
            }
            out.write(block);
        }
    }
    if (auto closed = out.close(); !closed) return std::unexpected(closed.error());
    return changed;
}

// The bytes a dialogue normalisation edit may change in one frame.
Result<std::set<size_t>> dialnorm_bytes(Bytes frame) {
    const auto found = dialnorm_positions(frame);
    if (!found) return refuse(found.error().text);
    std::set<size_t> allowed = {frame.size() - 3, frame.size() - 2, frame.size() - 1};
    if (!found->is_eac3) allowed.insert({2, 3});
    for (int i = 0; i < found->count; i++) allowed.insert({found->bit[i] >> 3, (found->bit[i] + 4) >> 3});
    return allowed;
}

// What is wrong with a copy made with the edit; empty text when nothing is.
Result<std::string> check_dialnorm_copy(Bytes src, Bytes dst, const FrameMap &map, const FramePlan &plan) {
    size_t dst_pos = 0;
    for (const Block &b : unit_blocks(map, plan)) {
        const Bytes old = part(src, static_cast<size_t>(map.pos[b.unit]), b.bytes);
        const Bytes written = part(dst, dst_pos, b.bytes);
        dst_pos += b.bytes;
        const auto frames = split_frames(old);
        if (!frames) return std::unexpected(frames.error());
        std::vector<std::pair<Bytes, bool>> to_check; // each new frame, and whether it is E-AC-3
        size_t pos = 0;
        for (const Piece &piece : *frames) {
            const Bytes before = old.subspan(piece.offset, piece.size);
            const Bytes after = part(written, pos, piece.size);
            const auto allowed = dialnorm_bytes(before);
            if (!allowed) return std::unexpected(allowed.error());
            bool only_allowed = after.size() == before.size();
            for (size_t j = 0; only_allowed && j < before.size(); j++)
                only_allowed = before[j] == after[j] || allowed->contains(j);
            if (!only_allowed) return std::format("units from {}: bytes other than dialnorm/CRC changed", b.unit);
            const auto found = dialnorm_positions(after);
            if (!found) return refuse(found.error().text);
            for (int i = 0; i < found->count; i++)
                if (found->bit[i] + 5 > after.size() * 8 || get_bits(after, found->bit[i], 5) != kDialnormRemoved)
                    return std::format("units from {}: a dialnorm field is not {}", b.unit, kDialnormRemoved);
            to_check.emplace_back(after, found->is_eac3);
            pos += piece.size;
        }
        for (const auto &[frame, is_eac3] : to_check)
            if (!checksums_ok(frame, is_eac3))
                return std::format("units from {}: a frame has a bad checksum after the edit", b.unit);
    }
    return std::string();
}

Result<void> verify_frames_bytes(Bytes src, Bytes dst, const FrameMap &map, const FramePlan &plan, bool dialnorm) {
    FrameMap again = parse_frames(map.family, dst);
    if (dst.empty()) again.problems = {"empty file"};
    const size_t k = plan.first, m = plan.last + 1;
    std::vector<std::string> problems = again.problems;
    auto same_units = [&] {
        for (size_t i = 0; i < m - k; i++)
            if (again.size[i] != map.size[k + i] || again.samples[i] != map.samples[k + i]) return false;
        return true;
    };
    auto same_entries = [&] {
        for (size_t i = 0; i < m - k; i++)
            if (again.entry[i] != map.entry[k + i]) return false;
        return true;
    };
    if (again.units() != m - k)
        problems.push_back(std::format("{} units, planned {}", again.units(), m - k));
    else if (!same_units())
        problems.emplace_back("unit sizes or durations differ from the plan");
    else if (!again.entry[0])
        problems.emplace_back("the cut file does not start on an entry unit");
    else if (map.family == FrameFamily::TrueHd && !same_entries())
        problems.emplace_back("major-sync positions differ from the source");
    if (problems.empty()) {
        if (dialnorm) {
            const auto issue = check_dialnorm_copy(src, dst, map, plan);
            if (!issue) return std::unexpected(issue.error());
            if (!issue->empty()) problems.push_back(*issue);
        } else {
            const size_t start = static_cast<size_t>(map.pos[k]);
            const size_t end = static_cast<size_t>(map.pos[m - 1] + map.size[m - 1]);
            if (!same_bytes(part(dst, 0, static_cast<size_t>(again.end())), part(src, start, end - start)))
                problems.emplace_back("cut file is not byte-identical to the source range");
        }
    }
    if (!problems.empty()) return refuse("cut file failed its check: " + joined(problems));
    return {};
}

Result<PassthroughCut> cut_frames(PassthroughKind kind, FrameFamily family, const std::string &src_path, Ns delay,
                                  std::optional<Ns> video_end, const std::string &dst_path, bool dialnorm) {
    const auto src = MappedFile::open(src_path);
    if (!src) return std::unexpected(src.error());
    FrameMap map = parse_frames(family, src->bytes());
    if (src->bytes().empty()) map.problems = {"empty file"};
    if (!map.problems.empty()) return refuse(joined(map.problems));
    const auto plan = plan_frames(map, delay, video_end);
    if (!plan) return std::unexpected(plan.error());
    const size_t n = map.units();
    const bool rewrite = plan->first > 0 || plan->last < n - 1 || dialnorm;
    int64_t changed = 0;
    if (rewrite) {
        const auto written = write_frames(src->bytes(), map, *plan, dst_path, dialnorm);
        if (!written) return std::unexpected(written.error());
        changed = *written;
        const auto dst = MappedFile::open(dst_path);
        if (!dst) return std::unexpected(dst.error());
        if (auto checked = verify_frames_bytes(src->bytes(), dst->bytes(), map, *plan, dialnorm); !checked)
            return std::unexpected(checked.error());
    }
    PassthroughCut cut;
    cut.kind = kind;
    cut.rate = map.rate;
    cut.sync = plan->sync;
    if (rewrite) cut.output = dst_path;
    cut.units_total = static_cast<int64_t>(n);
    cut.dropped_start = static_cast<int64_t>(plan->first);
    cut.dropped_end = static_cast<int64_t>(n - 1 - plan->last);
    cut.first_kept = plan->first_kept;
    cut.end_overrun = plan->end_overrun;
    const int64_t longest = std::max_element(map.samples.begin(), map.samples.end())->value;
    cut.longest_unit = Ns(static_cast<int64_t>(floor_div(static_cast<Wide>(longest) * kNs, map.rate)));
    cut.dialnorm_frames = changed;
    return cut;
}

// ---- PCM (WAV / RF64) ----

constexpr unsigned kWavePcm = 1;
constexpr unsigned kWaveExtensible = 0xFFFE;
constexpr std::array<uint8_t, 16> kKsdataformatPcm = {0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                                                      0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71};

uint64_t le(Bytes b, size_t at, int bytes) {
    uint64_t value = 0;
    for (int i = bytes - 1; i >= 0; i--) value = value << 8 | b[at + static_cast<size_t>(i)];
    return value;
}

bool has_id(Bytes b, size_t at, std::string_view id) {
    return at + id.size() <= b.size() && std::equal(id.begin(), id.end(), b.begin() + static_cast<ptrdiff_t>(at));
}

void put_le(std::vector<uint8_t> &out, uint64_t value, int bytes) {
    for (int i = 0; i < bytes; i++) out.push_back(static_cast<uint8_t>(value >> (8 * i)));
}

void put_id(std::vector<uint8_t> &out, std::string_view id) {
    out.insert(out.end(), id.begin(), id.end());
}

Result<PassthroughCut> cut_pcm(const std::string &src_path, Ns delay, std::optional<Ns> video_end,
                               const std::string &dst_path) {
    const auto src = MappedFile::open(src_path);
    if (!src) return std::unexpected(src.error());
    const auto layout = parse_wav_layout(src->bytes(), static_cast<int64_t>(src->bytes().size()));
    if (!layout) return std::unexpected(layout.error());
    const int64_t rate = layout->rate, align = layout->block_align;
    const int64_t total = layout->data_bytes / align;
    const auto plan = plan_samples(total, rate, delay, video_end);
    if (!plan) return std::unexpected(plan.error());
    const int64_t first = plan->first, keep = plan->keep;
    const bool rewrite = first > 0 || keep < total - first;
    if (rewrite) {
        const size_t start = static_cast<size_t>(layout->data_offset + first * align);
        const size_t bytes = static_cast<size_t>(keep * align);
        const Bytes samples = src->bytes().subspan(start, bytes);
        OutFile out(dst_path);
        out.write(wav_header(*layout, static_cast<int64_t>(bytes)));
        out.write(samples);
        if (bytes & 1) out.write(std::array<uint8_t, 1>{0});
        if (auto closed = out.close(); !closed) return std::unexpected(closed.error());

        const auto dst = MappedFile::open(dst_path);
        if (!dst) return std::unexpected(dst.error());
        const auto again = parse_wav_layout(dst->bytes(), static_cast<int64_t>(dst->bytes().size()));
        if (!again) return std::unexpected(again.error());
        if (again->data_bytes != static_cast<int64_t>(bytes) || again->fmt_chunk != layout->fmt_chunk)
            return refuse("cut WAV failed its check: header does not match the plan");
        if (!same_bytes(part(dst->bytes(), static_cast<size_t>(again->data_offset), bytes), samples))
            return refuse("cut WAV failed its check: samples differ from the source");
    }
    PassthroughCut cut;
    cut.kind = PassthroughKind::Pcm;
    cut.rate = rate;
    cut.sync = plan->sync;
    if (rewrite) cut.output = dst_path;
    cut.units_total = total;
    cut.dropped_start = first;
    cut.dropped_end = total - first - keep;
    cut.first_kept = plan->first_kept;
    cut.end_overrun = plan->end_overrun;
    cut.longest_unit = Ns(kNs / rate);
    return cut;
}

// ---- Opus (Ogg) ----

Result<PassthroughCut> cut_opus(const std::string &src_path, Ns delay, std::optional<Ns> video_end,
                                const std::string &dst_path) {
    const auto stream = read_ogg_opus(src_path);
    if (!stream) {
        if (stream.error().code == Msg::AudioOggInvalid) return refuse(stream.error().text);
        return std::unexpected(stream.error());
    }
    const int64_t rate = kOpusRate;
    const size_t count = stream->packets.size();
    std::vector<int64_t> starts = {0};
    for (const OpusPacket &packet : stream->packets) {
        const auto samples = opus_packet_samples(packet);
        if (!samples) return refuse(samples.error().text); // the Python app stops with an IndexError
        starts.push_back(starts.back() + samples->value);
    }
    // Each page's granule must count the samples decoded so far, from 0.
    for (size_t i = 0; i + 1 < stream->granules.size(); i++)
        if (const int64_t g = stream->granules[i].value; g >= 0 && g != starts[i + 1])
            return refuse(std::format("Ogg granule at packet {} does not match its samples", i));
    const auto head_pre_skip = stream->pre_skip();
    // The Python app stops with a struct.error on a head this short.
    if (!head_pre_skip) return refuse(std::format("OpusHead of {} bytes has no pre-skip", stream->head.size()));
    const int64_t pre_skip = head_pre_skip->value;
    const int64_t audible = stream->final_granule().value - pre_skip;
    if (audible <= 0) return refuse("no audible samples");

    const auto plan = plan_samples(audible, rate, delay, video_end);
    if (!plan) return std::unexpected(plan.error());
    const int64_t first = plan->first, keep = plan->keep;
    const bool rewrite = first > 0 || keep < audible - first;
    if (rewrite) {
        const int64_t target = first + pre_skip; // the decoded sample that is the first one kept
        const int64_t floor = std::max<int64_t>(target - kOpusPreroll, 0);
        size_t j = 0;
        for (size_t i = 0; i < count; i++)
            if (starts[i] <= floor) j = i;
        const int64_t new_pre_skip = target - starts[j];
        const int64_t end_decoded = target + keep;
        size_t stop = count;
        for (size_t i = 0; i < starts.size(); i++)
            if (starts[i] >= end_decoded) {
                stop = i;
                break;
            }
        const std::vector<OpusPacket> packets(stream->packets.begin() + static_cast<ptrdiff_t>(std::min(j, count)),
                                              stream->packets.begin() +
                                                  static_cast<ptrdiff_t>(std::clamp(stop, j, count)));
        auto opus_refusal = [](const Error &error) -> std::unexpected<Error> {
            return error.code == Msg::AudioOggInvalid ? refuse(error.text) : std::unexpected(error);
        };
        if (auto written =
                write_ogg_opus(dst_path, *stream, packets, Samples(new_pre_skip), Samples(new_pre_skip + keep));
            !written)
            return opus_refusal(written.error());
        const auto again = read_ogg_opus(dst_path);
        if (!again) return opus_refusal(again.error());
        const auto again_pre_skip = again->pre_skip();
        if (again->packets != packets || !again_pre_skip || again_pre_skip->value != new_pre_skip ||
            again->final_granule().value - again_pre_skip->value != keep)
            return refuse("cut Opus failed its check: packets or granules differ");
    }
    PassthroughCut cut;
    cut.kind = PassthroughKind::Opus;
    cut.rate = rate;
    cut.sync = plan->sync;
    if (rewrite) cut.output = dst_path;
    cut.units_total = audible;
    cut.dropped_start = first;
    cut.dropped_end = audible - first - keep;
    cut.first_kept = plan->first_kept;
    cut.end_overrun = plan->end_overrun;
    cut.longest_unit = Ns(kNs / rate);
    return cut;
}

constexpr PassthroughKind kAllKinds[] = {PassthroughKind::Ac3, PassthroughKind::TrueHd, PassthroughKind::Dts,
                                         PassthroughKind::Aac, PassthroughKind::Mpa,    PassthroughKind::Pcm,
                                         PassthroughKind::Opus};

} // namespace

const char *kind_name(PassthroughKind kind) {
    switch (kind) {
    case PassthroughKind::Ac3: return "ac3";
    case PassthroughKind::TrueHd: return "truehd";
    case PassthroughKind::Dts: return "dts";
    case PassthroughKind::Aac: return "aac";
    case PassthroughKind::Mpa: return "mpa";
    case PassthroughKind::Pcm: return "pcm";
    case PassthroughKind::Opus: return "opus";
    }
    return "";
}

std::optional<PassthroughKind> kind_from_name(std::string_view name) {
    for (PassthroughKind kind : kAllKinds)
        if (name == kind_name(kind)) return kind;
    return std::nullopt;
}

const char *unit_name(PassthroughKind kind) {
    switch (kind) {
    case PassthroughKind::TrueHd: return "access units";
    case PassthroughKind::Dts: return "packets";
    case PassthroughKind::Pcm:
    case PassthroughKind::Opus: return "samples";
    default: return "frames";
    }
}

std::optional<PassthroughKind> passthrough_kind(std::string_view codec_id) {
    // The order matters: A_EAC3 before A_AC3.
    static constexpr std::pair<std::string_view, PassthroughKind> kinds[] = {
        {"A_EAC3", PassthroughKind::Ac3},   {"A_AC3", PassthroughKind::Ac3},     {"A_TRUEHD", PassthroughKind::TrueHd},
        {"A_MLP", PassthroughKind::TrueHd}, {"A_DTS", PassthroughKind::Dts},     {"A_AAC", PassthroughKind::Aac},
        {"A_MPEG/L", PassthroughKind::Mpa}, {"A_PCM/INT", PassthroughKind::Pcm}, {"A_MS/ACM", PassthroughKind::Pcm},
        {"A_OPUS", PassthroughKind::Opus},
    };
    const std::string id = py::upper_ascii(codec_id);
    for (const auto &[prefix, kind] : kinds)
        if (id.starts_with(prefix)) return kind;
    return std::nullopt;
}

std::optional<FrameFamily> frame_family(PassthroughKind kind) {
    switch (kind) {
    case PassthroughKind::Ac3: return FrameFamily::Ac3;
    case PassthroughKind::TrueHd: return FrameFamily::TrueHd;
    case PassthroughKind::Dts: return FrameFamily::Dts;
    case PassthroughKind::Aac: return FrameFamily::Aac;
    case PassthroughKind::Mpa: return FrameFamily::Mpa;
    default: return std::nullopt;
    }
}

Result<FramePlan> plan_frames(const FrameMap &map, Ns delay, std::optional<Ns> video_end) {
    const Wide rate = map.rate;
    const size_t n = map.units();
    if (!n || !map.rate) return refuse("no audio units");
    Wide cum = 0;
    std::optional<size_t> first;
    for (size_t i = 0; i < n; i++) {
        if (map.entry[i] && cum * kNs + static_cast<Wide>(delay.value) * rate >= 0) {
            first = i;
            break;
        }
        cum += map.samples[i].value;
    }
    if (!first) return refuse("the delay removes the whole track");
    const Wide exact = cum * kNs + static_cast<Wide>(delay.value) * rate; // (t_first + delay) * rate, in ns
    FramePlan plan;
    plan.first = *first;
    plan.last = n - 1;
    plan.sync = Ms(round_ms(exact, rate * kNs));
    plan.first_kept = Ns(static_cast<int64_t>(floor_div(exact, rate)));
    if (video_end) {
        const Wide limit =
            static_cast<Wide>(video_end->value) * rate - static_cast<Wide>(plan.sync.value) * 1'000'000 * rate;
        std::optional<size_t> last;
        Wide offset = 0; // samples since the first kept unit
        for (size_t i = *first; i < n; i++) {
            if (offset * kNs >= limit) break;
            last = i;
            offset += map.samples[i].value;
        }
        if (!last) return refuse("no audio is left before the video end");
        plan.last = *last;
        // Below 0: the track ends before the video does, nothing to trim.
        if (const Wide overrun = floor_div(offset * kNs - limit, rate); overrun >= 0)
            plan.end_overrun = Ns(static_cast<int64_t>(overrun));
    }
    return plan;
}

Result<SamplePlan> plan_samples(int64_t total, int64_t rate_in, Ns delay, std::optional<Ns> video_end) {
    const Wide rate = rate_in;
    const Wide first = delay.value >= 0 ? 0 : ceil_div(-static_cast<Wide>(delay.value) * rate, kNs);
    if (first >= total) return refuse("the delay removes the whole track");
    const Wide exact = first * kNs + static_cast<Wide>(delay.value) * rate;
    SamplePlan plan;
    plan.first = static_cast<int64_t>(first);
    plan.sync = Ms(round_ms(exact, rate * kNs));
    Wide keep = total - first;
    if (video_end) {
        const Wide limit =
            static_cast<Wide>(video_end->value) * rate - static_cast<Wide>(plan.sync.value) * 1'000'000 * rate;
        if (limit <= 0) return refuse("no audio is left before the video end");
        keep = std::min(keep, ceil_div(limit, kNs));
        if (const Wide overrun = floor_div(keep * kNs - limit, rate); overrun >= 0)
            plan.end_overrun = Ns(static_cast<int64_t>(overrun));
    }
    plan.keep = static_cast<int64_t>(keep);
    plan.first_kept = Ns(static_cast<int64_t>(floor_div(exact, rate)));
    return plan;
}

Result<WavLayout> parse_wav_layout(std::span<const uint8_t> whole, int64_t file_size) {
    const Bytes head = whole.first(std::min(whole.size(), kWavHead));
    if (!(has_id(head, 0, "RIFF") || has_id(head, 0, "RF64")) || !has_id(head, 8, "WAVE"))
        return refuse("not a RIFF/RF64 WAVE file");
    size_t pos = 12;
    std::optional<Bytes> fmt_chunk;
    std::optional<uint64_t> ds64_data;
    while (pos + 8 <= head.size()) {
        const uint64_t length = le(head, pos + 4, 4);
        if (has_id(head, pos, "ds64")) {
            // The Python app stops with a struct.error on a ds64 chunk the
            // head ends inside.
            if (pos + 24 > head.size()) return refuse("WAV ds64 chunk is cut short");
            ds64_data = le(head, pos + 16, 8);
        } else if (has_id(head, pos, "fmt ")) {
            fmt_chunk = part(head, pos, 8 + static_cast<size_t>(length));
        } else if (has_id(head, pos, "data")) {
            if (!fmt_chunk) break;
            uint64_t size = length == 0xFFFFFFFF && ds64_data ? *ds64_data : length;
            // Python: struct.error on a fmt chunk too short for its fields.
            if (fmt_chunk->size() < 24)
                return refuse(std::format("WAV fmt chunk of {} bytes is too short", fmt_chunk->size()));
            const unsigned tag = static_cast<unsigned>(le(*fmt_chunk, 8, 2));
            const int64_t channels = static_cast<int64_t>(le(*fmt_chunk, 10, 2));
            const int64_t rate = static_cast<int64_t>(le(*fmt_chunk, 12, 4));
            const int64_t block_align = static_cast<int64_t>(le(*fmt_chunk, 20, 2));
            const int64_t bits = static_cast<int64_t>(le(*fmt_chunk, 22, 2));
            if (tag == kWaveExtensible) {
                if (fmt_chunk->size() < 8 + 40 || !same_bytes(fmt_chunk->subspan(8 + 24, 16), kKsdataformatPcm))
                    return refuse("WAVE_FORMAT_EXTENSIBLE that is not integer PCM");
            } else if (tag != kWavePcm) {
                return refuse(std::format("WAV format tag {:#x} is not integer PCM", tag));
            }
            // A block align of 0 passes the Python app's check when the
            // channels or bits are 0 too, and it then divides by it
            // (ZeroDivisionError); refused here as the unusual packing it is.
            if (block_align != channels * ((bits + 7) / 8) || !rate || !block_align)
                return refuse(
                    std::format("unusual PCM packing: {}-bit, block align {}, {} ch", bits, block_align, channels));
            size = std::min<uint64_t>(size, static_cast<uint64_t>(file_size) - (pos + 8));
            WavLayout layout;
            layout.fmt_chunk.assign(fmt_chunk->begin(), fmt_chunk->end());
            layout.data_offset = static_cast<int64_t>(pos + 8);
            layout.data_bytes = static_cast<int64_t>(size - size % static_cast<uint64_t>(block_align));
            layout.block_align = block_align;
            layout.rate = rate;
            return layout;
        }
        pos += 8 + static_cast<size_t>(length) + (length & 1);
    }
    return refuse("WAV fmt/data chunk not found");
}

Result<WavLayout> read_wav_layout(const std::string &path) {
    const auto file = MappedFile::open(path);
    if (!file) return std::unexpected(file.error());
    return parse_wav_layout(file->bytes(), static_cast<int64_t>(file->bytes().size()));
}

std::vector<uint8_t> wav_header(const WavLayout &layout, int64_t data_bytes_in) {
    const uint64_t data_bytes = static_cast<uint64_t>(data_bytes_in);
    std::vector<uint8_t> fmt = layout.fmt_chunk;
    if (fmt.size() & 1) fmt.push_back(0);
    const uint64_t riff_size = 4 + fmt.size() + 8 + data_bytes + (data_bytes & 1);
    std::vector<uint8_t> out;
    if (riff_size < 0xFFFFFFFF) {
        put_id(out, "RIFF");
        put_le(out, riff_size, 4);
        put_id(out, "WAVE");
        out.insert(out.end(), fmt.begin(), fmt.end());
        put_id(out, "data");
        put_le(out, data_bytes, 4);
        return out;
    }
    put_id(out, "RF64");
    put_le(out, 0xFFFFFFFF, 4);
    put_id(out, "WAVE");
    put_id(out, "ds64");
    put_le(out, 28, 4);
    put_le(out, riff_size + 36, 8);
    put_le(out, data_bytes, 8);
    put_le(out, 0, 8);
    put_le(out, 0, 4);
    out.insert(out.end(), fmt.begin(), fmt.end());
    put_id(out, "data");
    put_le(out, 0xFFFFFFFF, 4);
    return out;
}

Result<void> verify_frames(const std::string &src_path, const std::string &dst_path, const FrameMap &map,
                           const FramePlan &plan, bool dialnorm) {
    const auto src = MappedFile::open(src_path);
    if (!src) return std::unexpected(src.error());
    const auto dst = MappedFile::open(dst_path);
    if (!dst) return std::unexpected(dst.error());
    return verify_frames_bytes(src->bytes(), dst->bytes(), map, plan, dialnorm);
}

Result<PassthroughCut> cut_passthrough(PassthroughKind kind, const std::string &src, Ns delay,
                                       std::optional<Ns> video_end, const std::string &dst, bool remove_dialnorm) {
    // (the source is read while the file written grows: written over, it would be gone before it was read)
    std::error_code ec;
    if (std::filesystem::exists(dst, ec) && std::filesystem::equivalent(src, dst, ec))
        return fail(Msg::AudioOutputIsInput, std::format("{} is the file read: the cut is not written over it", dst));
    if (kind == PassthroughKind::Pcm) return cut_pcm(src, delay, video_end, dst);
    if (kind == PassthroughKind::Opus) return cut_opus(src, delay, video_end, dst);
    return cut_frames(kind, *frame_family(kind), src, delay, video_end, dst,
                      remove_dialnorm && kind == PassthroughKind::Ac3);
}

} // namespace vsg::audio
