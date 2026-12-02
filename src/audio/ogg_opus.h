// A small Ogg Opus reader and writer (RFC 3533 pages, RFC 7845 mapping). Port
// of the Python app's python/vsg_core/audio_processing/ogg_opus.py.
//
// Opus can be cut to the exact sample without encoding again: drop whole
// packets, then set the header's pre-skip to the samples the decoder must
// throw away at the start (RFC 7845 4.2) and the last page's granule position
// to where playback must stop (4.4). mkvmerge turns the pre-skip into
// CodecDelay and the end granule into DiscardPadding.
//
// The reader takes what the Python app's takes, no more and no less: page
// checksums, sequence numbers and flags are not looked at, and a file that
// ends inside a page's data gives short packets, not an error (see "Python
// behaviour kept as it is" in the plan).

#ifndef VSG_AUDIO_OGG_OPUS_H
#define VSG_AUDIO_OGG_OPUS_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "base/error.h"
#include "base/types.h"

namespace vsg::audio {

inline constexpr int64_t kOpusRate = 48000;

// The checksum of an Ogg page: CRC-32, polynomial 0x04C11DB7, highest bit
// first, starting from 0, nothing inverted.
uint32_t ogg_crc(std::span<const uint8_t> data);

// The samples at 48 kHz in one Opus packet (RFC 6716 3.1: the TOC byte and
// the frame count). AudioOggInvalid for a packet too short to say.
Result<Samples> opus_packet_samples(std::span<const uint8_t> packet);

using OpusPacket = std::vector<uint8_t>;

// One logical Opus stream: its two headers, its audio packets and their
// pages' granule positions.
struct OggOpus {
    OpusPacket head;
    OpusPacket tags;
    uint32_t serial = 0;
    std::vector<OpusPacket> packets;
    // For each packet, the granule of the page it ends on, or -1 when another
    // packet ends later on the same page.
    std::vector<Samples> granules;

    // The samples a decoder throws away at the start; empty when the head
    // packet is too short to hold the field.
    std::optional<Samples> pre_skip() const;
    // The last granule a page carries; 0 when none does.
    Samples final_granule() const;
};

Result<OggOpus> parse_ogg_opus(std::span<const uint8_t> data);
Result<OggOpus> read_ogg_opus(const std::string &path);

// The file for stream's headers and these packets: one packet per page, each
// page's granule the samples decoded so far (RFC 7845 4.3), the last page's
// end_granule (the end trim, 4.4), the head's pre-skip set to pre_skip.
Result<std::vector<uint8_t>> build_ogg_opus(const OggOpus &stream, std::span<const OpusPacket> packets,
                                            Samples pre_skip, Samples end_granule);
// build_ogg_opus, written to path.
Result<void> write_ogg_opus(const std::string &path, const OggOpus &stream, std::span<const OpusPacket> packets,
                            Samples pre_skip, Samples end_granule);

} // namespace vsg::audio

#endif
