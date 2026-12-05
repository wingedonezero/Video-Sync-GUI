#include "audio/frames.h"

#include <algorithm>
#include <array>
#include <format>

#include "base/file_map.h"

namespace vsg::audio {

namespace {

using Bytes = std::span<const uint8_t>;

uint32_t be16(Bytes b, size_t p) {
    return static_cast<uint32_t>(b[p] << 8 | b[p + 1]);
}

uint32_t be32(Bytes b, size_t p) {
    return static_cast<uint32_t>(b[p]) << 24 | static_cast<uint32_t>(b[p + 1]) << 16 |
           static_cast<uint32_t>(b[p + 2]) << 8 | static_cast<uint32_t>(b[p + 3]);
}

// Reads bits, the highest of each byte first. A read past the end of the data
// gives zeros and is remembered.
class Bits {
  public:
    Bits(Bytes b, size_t byte_pos) : b_(b), bit_(byte_pos * 8) {}

    uint32_t get(int n) {
        uint32_t value = 0;
        for (int i = 0; i < n; i++, bit_++) {
            value <<= 1;
            if (bit_ >> 3 >= b_.size())
                overrun_ = true;
            else
                value |= (b_[bit_ >> 3] >> (7 - (bit_ & 7))) & 1u;
        }
        return value;
    }
    bool overrun() const { return overrun_; }

  private:
    Bytes b_;
    size_t bit_;
    bool overrun_ = false;
};

void add(FrameMap &map, size_t pos, size_t size, int64_t samples, bool entry) {
    map.pos.push_back(static_cast<int64_t>(pos));
    map.size.push_back(static_cast<int64_t>(size));
    map.samples.emplace_back(samples);
    map.entry.push_back(entry ? 1 : 0);
}

FrameMap start(FrameFamily family, Bytes b) {
    FrameMap map;
    map.family = family;
    map.file_size = static_cast<int64_t>(b.size());
    return map;
}

// ---- AC-3 / E-AC-3: common/ac3.cpp frame_c::decode_header*, parser_c::parse ----

constexpr int64_t kAc3Rates[] = {48000, 44100, 32000};
constexpr int64_t kEac3Rates[] = {48000, 44100, 32000, 24000, 22050, 16000};
constexpr int64_t kEac3Samples[] = {256, 512, 768, 1536};
// Frame size in 16-bit words by frame size code, for 48, 44.1 and 32 kHz.
constexpr int64_t kAc3FrameWords[38][3] = {
    {64, 69, 96},       {64, 70, 96},       {80, 87, 120},      {80, 88, 120},      {96, 104, 144},
    {96, 105, 144},     {112, 121, 168},    {112, 122, 168},    {128, 139, 192},    {128, 140, 192},
    {160, 174, 240},    {160, 175, 240},    {192, 208, 288},    {192, 209, 288},    {224, 243, 336},
    {224, 244, 336},    {256, 278, 384},    {256, 279, 384},    {320, 348, 480},    {320, 349, 480},
    {384, 417, 576},    {384, 418, 576},    {448, 487, 672},    {448, 488, 672},    {512, 557, 768},
    {512, 558, 768},    {640, 696, 960},    {640, 697, 960},    {768, 835, 1152},   {768, 836, 1152},
    {896, 975, 1344},   {896, 976, 1344},   {1024, 1114, 1536}, {1024, 1115, 1536}, {1152, 1253, 1728},
    {1152, 1254, 1728}, {1280, 1393, 1920}, {1280, 1394, 1920},
};
constexpr size_t kAc3HeaderBytes = 18;
constexpr uint32_t kAc3Sync = 0x0B77;
constexpr int kEac3Dependent = 1;
constexpr int kEac3Reserved = 3;

struct Unit {
    size_t pos, size;
    int64_t samples;
    bool entry;
};

FrameMap parse_ac3(Bytes b) {
    // One unit: an independent frame and the dependent frames after it.
    FrameMap out = start(FrameFamily::Ac3, b);
    size_t pos = 0;
    std::optional<Unit> unit;
    while (pos + kAc3HeaderBytes <= b.size()) {
        if (be16(b, pos) == 0x770B) {
            out.problems.push_back(std::format("byte-swapped AC-3 at byte {}", pos));
            return out;
        }
        const auto f = ac3_header(b, pos);
        if (!f) {
            out.problems.push_back(std::format("no valid AC-3 header at byte {} (mkvmerge would skip it)", pos));
            return out;
        }
        const size_t size = static_cast<size_t>(f->size);
        if (pos + size > b.size()) {
            out.problems.push_back(std::format("truncated last frame at byte {}", pos));
            break;
        }
        const bool dependent = f->frame_type == kEac3Dependent;
        if (!out.rate) {
            out.rate = f->rate;
        } else if (!dependent && f->rate != out.rate) {
            out.problems.push_back(std::format("sample rate changes at byte {}", pos));
            return out;
        }
        if (!unit || !dependent) {
            if (unit) add(out, unit->pos, unit->size, unit->samples, unit->entry);
            if (!dependent && f->substream_id != 0) {
                out.problems.push_back(std::format("independent substream {} at byte {} (mkvmerge mis-times these)",
                                                   f->substream_id, pos));
                return out;
            }
            unit = Unit{pos, size, f->samples, f->frame_type == 0 || f->frame_type == 2};
        } else {
            unit->size += size;
        }
        pos += size;
    }
    if (unit) add(out, unit->pos, unit->size, unit->samples, unit->entry);
    if (pos != b.size()) out.problems.push_back(std::format("{} trailing bytes", b.size() - pos));
    return out;
}

// ---- TrueHD / MLP: common/truehd.cpp frame_t::parse_header, parser_c::parse ----

constexpr uint32_t kTrueHdMajorSync = 0xF8726FBA;
constexpr uint32_t kMlpMajorSync = 0xF8726FBB;

int64_t mlp_rate(unsigned bits) {
    return bits == 0xF ? 0 : static_cast<int64_t>(bits & 8 ? 44100 : 48000) << (bits & 7);
}

FrameMap parse_truehd(Bytes b) {
    // One unit: one access unit; a decoder can start only on a major sync.
    FrameMap out = start(FrameFamily::TrueHd, b);
    size_t pos = 0;
    int64_t samples_per_au = 0;
    while (pos + 6 <= b.size()) {
        const uint32_t word = be16(b, pos);
        const uint32_t sync = pos + 8 <= b.size() ? be32(b, pos + 4) : 0;
        const bool major = sync == kTrueHdMajorSync || sync == kMlpMajorSync;
        if (!major && word == kAc3Sync) {
            out.problems.push_back(std::format("embedded AC-3 frame at byte {} (mkvmerge drops it)", pos));
            return out;
        }
        const size_t size = (word & 0xFFF) * 2;
        if (size < 8) {
            out.problems.push_back(std::format("invalid access unit length at byte {} (mkvmerge would resync)", pos));
            return out;
        }
        if (pos + size > b.size()) {
            out.problems.push_back(std::format("truncated last access unit at byte {}", pos));
            break;
        }
        if (major) {
            const size_t rate_byte = pos + (sync == kTrueHdMajorSync ? 8 : 9);
            if (rate_byte >= b.size()) {
                // An access unit of 8 bytes that is all sync word, at the very
                // end: no room for the rate. (The Python app stops with an
                // IndexError here.)
                out.problems.push_back(std::format("major sync cut short at byte {}", pos));
                return out;
            }
            const unsigned rate_bits = b[rate_byte] >> 4;
            const int64_t rate = mlp_rate(rate_bits);
            if (!rate) {
                out.problems.push_back(std::format("invalid sample rate at byte {}", pos));
                return out;
            }
            if (!out.rate) {
                out.rate = rate;
            } else if (rate != out.rate) {
                out.problems.push_back(std::format("sample rate changes at byte {}", pos));
                return out;
            }
            samples_per_au = static_cast<int64_t>(40) << (rate_bits & 7);
        } else if (!samples_per_au) {
            out.problems.emplace_back("stream does not start on a major sync (mkvmerge resyncs and restamps)");
            return out;
        }
        add(out, pos, size, samples_per_au, major);
        pos += size;
    }
    if (pos != b.size()) out.problems.push_back(std::format("{} trailing bytes", b.size() - pos));
    return out;
}

// ---- DTS: common/dts.cpp find_header / decode_core_header / decode_exss_header ----

constexpr uint32_t kDtsCore = 0x7FFE8001;
constexpr uint32_t kDtsExss = 0x64582025;
constexpr uint32_t kDtsX96 = 0x1D95F262;
constexpr uint32_t kDtsXll = 0x41A29547;
constexpr uint32_t kDtsLbr = 0x0A801921;
constexpr int kLbrSyncOnly = 1;
constexpr int kLbrDecoderInit = 2;
constexpr int64_t kDtsCoreRates[16] = {0,     8000, 16000, 32000, 0,     0,     11025, 22050,
                                       44100, 0,    0,     12000, 24000, 48000, 0,     0};
constexpr int64_t kDtsRefClocks[3] = {32000, 44100, 48000};

struct Exss {
    size_t size = 0;
    size_t header_size = 0;
    std::optional<int64_t> duration; // the frame's length in samples of the reference clock
    std::optional<int64_t> clock;
    bool cut_short = false; // the header runs past the end of the data
};

Exss dts_exss(Bytes b, size_t pos) {
    Bits r(b, pos);
    r.get(32); // sync
    r.get(8);  // user defined
    r.get(2);  // substream index
    const bool wide = r.get(1);
    Exss exss;
    exss.header_size = r.get(wide ? 12 : 8) + 1;
    exss.size = r.get(wide ? 20 : 16) + 1;
    if (r.get(1)) { // static fields present
        const uint32_t clock = r.get(2);
        exss.duration = (r.get(3) + 1) * 512;
        if (clock < 3) exss.clock = kDtsRefClocks[clock];
    }
    exss.cut_short = r.overrun();
    return exss;
}

enum class DtsKind { Core, Lbr, Xll };

FrameMap parse_dts(Bytes b) {
    // One unit: a core frame and the extension substream right after it, or
    // one extension substream for a coreless stream (pure lossless XLL, or
    // DTS Express, where every packet must carry a decoder-init header).
    FrameMap out = start(FrameFamily::Dts, b);
    size_t pos = 0;
    std::optional<DtsKind> first_kind;
    while (pos + 15 <= b.size()) {
        const uint32_t sync = be32(b, pos);
        DtsKind kind;
        size_t size = 0;
        int64_t samples = 0, rate = 0;
        bool cut_short = false;
        if (sync == kDtsCore) {
            Bits r(b, pos + 4);
            const bool normal = r.get(1);
            const int64_t deficit = (r.get(5) + 1) % 32;
            r.get(1); // crc present
            const int64_t nblks = r.get(7) + 1;
            const size_t fsize = r.get(14) + 1;
            r.get(6); // amode
            rate = kDtsCoreRates[r.get(4)];
            if (fsize < 96 || !rate) {
                out.problems.push_back(std::format("invalid DTS core header at byte {}", pos));
                return out;
            }
            samples = nblks * 32;
            if (!normal) samples -= std::min(samples, deficit); // termination frame
            size = fsize;
            if (pos + size + 4 <= b.size()) {
                const uint32_t next = be32(b, pos + size);
                if (next == kDtsExss) {
                    // An extension header that the data ends inside: the
                    // packet is cut short. (The Python app stops with an
                    // IndexError here.)
                    const Exss exss = dts_exss(b, pos + size);
                    cut_short = exss.cut_short;
                    size += exss.size;
                } else if (next == kDtsX96) {
                    out.problems.push_back(
                        std::format("X96 extension after the core at byte {} (mkvmerge rejects that header)", pos));
                    return out;
                }
            }
            kind = DtsKind::Core;
        } else if (sync == kDtsExss) {
            const Exss exss = dts_exss(b, pos);
            if (!exss.duration || !exss.clock) {
                out.problems.push_back(std::format("coreless DTS packet without a frame duration at byte {}", pos));
                return out;
            }
            const size_t asset = pos + exss.header_size;
            const uint32_t asset_sync = asset + 4 <= b.size() ? be32(b, asset) : 0;
            if (asset_sync == kDtsLbr) {
                // DTS Express: only a packet whose LBR header is "decoder
                // init" (format code 2) can start a decoder, and it is what
                // gives mkvmerge the sample rate; a "sync only" packet
                // (code 1) cannot.
                const int code = asset + 5 <= b.size() ? b[asset + 4] : 0;
                if (code == kLbrSyncOnly) {
                    out.problems.push_back(std::format("DTS Express packet without a decoder-init header at byte {} "
                                                       "(mkvmerge's timing of these is not verified on a real sample)",
                                                       pos));
                    return out;
                }
                if (code != kLbrDecoderInit) {
                    out.problems.push_back(std::format("unknown DTS Express header {} at byte {}", code, pos));
                    return out;
                }
                kind = DtsKind::Lbr;
            } else if (asset_sync == kDtsXll) {
                kind = DtsKind::Xll;
            } else {
                out.problems.push_back(
                    std::format("coreless DTS packet at byte {} does not start with XLL or DTS Express data", pos));
                return out;
            }
            size = exss.size;
            samples = *exss.duration;
            rate = *exss.clock;
        } else {
            out.problems.push_back(std::format("no DTS sync at byte {} (mkvmerge would skip it)", pos));
            return out;
        }
        if (!first_kind) {
            first_kind = kind;
        } else if (kind != *first_kind) {
            out.problems.push_back(std::format("stream switches between core and coreless packets at byte {}", pos));
            return out;
        }
        if (cut_short || pos + size > b.size()) {
            out.problems.push_back(std::format("truncated last packet at byte {}", pos));
            break;
        }
        if (!out.rate) {
            out.rate = rate;
        } else if (rate != out.rate) {
            out.problems.push_back(std::format("sample rate changes at byte {}", pos));
            return out;
        }
        add(out, pos, size, samples, true);
        pos += size;
    }
    if (pos != b.size()) out.problems.push_back(std::format("{} trailing bytes", b.size() - pos));
    return out;
}

// ---- AAC (ADTS): common/aac.cpp parser_c::decode_adts_header, output/p_aac.cpp ----

constexpr int64_t kAacRates[16] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050,
                                   16000, 12000, 11025, 8000,  7350,  0,     0,     0};

FrameMap parse_aac(Bytes b) {
    // One unit: one ADTS frame (1024 samples at the ADTS rate).
    FrameMap out = start(FrameFamily::Aac, b);
    size_t pos = 0;
    while (pos + 7 <= b.size()) {
        if (b[pos] != 0xFF || (b[pos + 1] & 0xF6) != 0xF0) {
            out.problems.push_back(std::format("no ADTS header at byte {} (mkvmerge would skip it)", pos));
            return out;
        }
        const int64_t rate = kAacRates[(b[pos + 2] >> 2) & 0xF];
        const size_t length = static_cast<size_t>((b[pos + 3] & 3) << 11 | b[pos + 4] << 3 | b[pos + 5] >> 5);
        const int raw_blocks = b[pos + 6] & 3;
        const size_t header_len = b[pos + 1] & 1 ? 7 : 9;
        if (raw_blocks) {
            out.problems.push_back(std::format(
                "ADTS frame with {} raw data blocks at byte {} (mkvmerge times it as one)", raw_blocks + 1, pos));
            return out;
        }
        if (!rate || length <= header_len) {
            out.problems.push_back(std::format("invalid ADTS header at byte {}", pos));
            return out;
        }
        if (pos + length > b.size()) {
            out.problems.push_back(std::format("truncated last frame at byte {}", pos));
            break;
        }
        if (!out.rate) {
            out.rate = rate;
        } else if (rate != out.rate) {
            out.problems.push_back(std::format("sample rate changes at byte {}", pos));
            return out;
        }
        add(out, pos, length, 1024, true);
        pos += length;
    }
    if (pos != b.size()) out.problems.push_back(std::format("{} trailing bytes", b.size() - pos));
    return out;
}

// ---- MPEG-1/2 audio layers I-III: common/mp3.cpp decode_mp3_header, output/p_mp3.cpp ----

constexpr int64_t kMpaBitratesV1[3][16] = {
    {0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 0},
    {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0},
    {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0},
};
constexpr int64_t kMpaBitratesV2[3][16] = {
    {0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256, 0},
    {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0},
    {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0},
};
constexpr int64_t kMpaRates[3][4] = {{44100, 48000, 32000, 0}, {22050, 24000, 16000, 0}, {11025, 12000, 8000, 0}};
constexpr int64_t kMpaSamples[3][3] = {{384, 1152, 1152}, {384, 1152, 576}, {384, 1152, 576}};

struct MpaHeader {
    size_t size;
    int64_t samples; // per channel
    int64_t rate;
};

std::optional<MpaHeader> mpa_header(Bytes b, size_t pos) {
    if (pos + 4 > b.size()) return std::nullopt;
    const uint32_t hdr = be32(b, pos);
    if ((hdr & 0xFFE00000) != 0xFFE00000) return std::nullopt;
    const unsigned version_bits = (hdr >> 19) & 3;
    const unsigned layer = 4 - ((hdr >> 17) & 3);
    if (version_bits == 1 || layer == 4) return std::nullopt;
    const unsigned version = version_bits == 0 ? 3 : version_bits == 3 ? 1 : version_bits; // 3: MPEG 2.5
    const auto &bitrates = version == 1 ? kMpaBitratesV1 : kMpaBitratesV2;
    const int64_t bitrate = bitrates[layer - 1][(hdr >> 12) & 15];
    const int64_t rate = kMpaRates[version - 1][(hdr >> 10) & 3];
    if (!bitrate || !rate) return std::nullopt;
    const int64_t padding = (hdr >> 9) & 1;
    int64_t size;
    if (layer == 3)
        size = (version == 1 ? 144000 : 72000) * bitrate / rate + padding;
    else if (layer == 2)
        size = 144000 * bitrate / rate + padding;
    else
        size = (12000 * bitrate / rate + padding) * 4;
    return MpaHeader{static_cast<size_t>(size), kMpaSamples[version - 1][layer - 1], rate};
}

bool has_text(Bytes b, size_t pos, std::string_view text) {
    return pos + text.size() <= b.size() &&
           std::equal(text.begin(), text.end(), b.begin() + static_cast<ptrdiff_t>(pos));
}

FrameMap parse_mpa(Bytes b) {
    // One unit: one MPEG audio frame (a LAME/Xing info frame counts, as in mkvmerge).
    FrameMap out = start(FrameFamily::Mpa, b);
    if (has_text(b, 0, "ID3") || has_text(b, 0, "TAG")) {
        out.problems.emplace_back("tag at the start of the raw stream (mkvmerge skips it)");
        return out;
    }
    size_t pos = 0;
    int64_t samples_per_frame = 0;
    size_t end = b.size();
    while (pos + 4 <= end) {
        if (has_text(b, pos, "TAG") && end - pos == 128) {
            out.problems.emplace_back("ID3v1 tag at the end");
            end = pos;
            break;
        }
        const auto h = mpa_header(b, pos);
        if (!h) {
            out.problems.push_back(std::format("no MPEG audio header at byte {} (mkvmerge would skip it)", pos));
            return out;
        }
        if (pos + h->size > end) {
            out.problems.push_back(std::format("truncated last frame at byte {}", pos));
            break;
        }
        if (!out.rate) {
            // mkvmerge fixes the samples per frame from the first header
            out.rate = h->rate;
            samples_per_frame = h->samples;
        } else if (h->rate != out.rate) {
            out.problems.push_back(std::format("sample rate changes at byte {}", pos));
            return out;
        }
        add(out, pos, h->size, samples_per_frame, true);
        pos += h->size;
    }
    if (pos != end) out.problems.push_back(std::format("{} trailing bytes", end - pos));
    return out;
}

} // namespace

const char *family_name(FrameFamily family) {
    switch (family) {
    case FrameFamily::Ac3: return "ac3";
    case FrameFamily::TrueHd: return "truehd";
    case FrameFamily::Dts: return "dts";
    case FrameFamily::Aac: return "aac";
    case FrameFamily::Mpa: return "mpa";
    }
    return "";
}

std::optional<FrameFamily> family_from_name(std::string_view name) {
    for (FrameFamily family :
         {FrameFamily::Ac3, FrameFamily::TrueHd, FrameFamily::Dts, FrameFamily::Aac, FrameFamily::Mpa})
        if (name == family_name(family)) return family;
    return std::nullopt;
}

std::optional<Ac3Header> ac3_header(std::span<const uint8_t> b, size_t pos) {
    if (pos + kAc3HeaderBytes > b.size() || be16(b, pos) != kAc3Sync) return std::nullopt;
    const int bsid = b[pos + 5] >> 3;
    if (bsid <= 8) { // regular AC-3 (bsid 9 and 10 are rejected by mkvmerge's dispatch)
        const int fscod = b[pos + 4] >> 6, frmsizecod = b[pos + 4] & 0x3F;
        if (fscod == 3 || frmsizecod >= 38) return std::nullopt;
        return Ac3Header{kAc3FrameWords[frmsizecod][fscod] * 2, 1536, kAc3Rates[fscod], 0, 0, false};
    }
    if (bsid > 10 && bsid <= 16) {
        const int frame_type = b[pos + 2] >> 6;
        if (frame_type == kEac3Reserved) return std::nullopt;
        const int64_t size = (((b[pos + 2] & 7) << 8 | b[pos + 3]) + 1) * 2;
        const int fscod = b[pos + 4] >> 6, fscod2 = (b[pos + 4] >> 4) & 3;
        if (fscod == 3 && fscod2 == 3) return std::nullopt;
        const int64_t rate = fscod == 3 ? kEac3Rates[3 + fscod2] : kEac3Rates[fscod];
        const int64_t samples = fscod == 3 ? 1536 : kEac3Samples[fscod2];
        return Ac3Header{size, samples, rate, frame_type, (b[pos + 2] >> 3) & 7, true};
    }
    return std::nullopt;
}

FrameMap parse_frames(FrameFamily family, std::span<const uint8_t> data) {
    switch (family) {
    case FrameFamily::Ac3: return parse_ac3(data);
    case FrameFamily::TrueHd: return parse_truehd(data);
    case FrameFamily::Dts: return parse_dts(data);
    case FrameFamily::Aac: return parse_aac(data);
    case FrameFamily::Mpa: return parse_mpa(data);
    }
    return {};
}

Result<FrameMap> parse_frame_file(FrameFamily family, const std::string &path) {
    auto file = MappedFile::open(path);
    if (!file) return std::unexpected(file.error());
    if (file->bytes().empty()) {
        FrameMap map;
        map.family = family;
        map.problems.emplace_back("empty file");
        return map;
    }
    return parse_frames(family, file->bytes());
}

} // namespace vsg::audio
