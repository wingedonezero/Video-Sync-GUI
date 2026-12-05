#include "audio/ogg_opus.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <format>
#include <fstream>
#include <string_view>

#include "base/file_map.h"

namespace vsg::audio {

namespace {

constexpr std::array<uint32_t, 256> crc_table() {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t r = i << 24;
        for (int bit = 0; bit < 8; bit++) r = r & 0x80000000 ? (r << 1) ^ 0x04C11DB7 : r << 1;
        table[i] = r;
    }
    return table;
}

constexpr std::array<uint32_t, 256> kCrc = crc_table();

bool starts_with(std::span<const uint8_t> data, std::string_view text) {
    return data.size() >= text.size() && std::equal(text.begin(), text.end(), data.begin());
}

void put_le(std::vector<uint8_t> &out, uint64_t value, int bytes) {
    for (int i = 0; i < bytes; i++) out.push_back(static_cast<uint8_t>(value >> (8 * i)));
}

std::unexpected<Error> invalid(std::string text) {
    return fail(Msg::AudioOggInvalid, std::move(text));
}

// One packet as one page, appended to out.
Result<void> add_page(std::vector<uint8_t> &out, uint8_t flags, int64_t granule, uint32_t serial, uint32_t sequence,
                      std::span<const uint8_t> packet) {
    // The packet's length as segment sizes: 255 for each full segment, then
    // what is left (a 0 when it divides evenly).
    const size_t segments = packet.size() / 255 + 1;
    if (segments > 255)
        // The Python app stops with a ValueError here: it never spreads a
        // packet over pages.
        return invalid(std::format("a packet of {} bytes does not fit one Ogg page", packet.size()));
    const size_t start = out.size();
    out.insert(out.end(), {'O', 'g', 'g', 'S', 0, flags});
    put_le(out, static_cast<uint64_t>(granule), 8);
    put_le(out, serial, 4);
    put_le(out, sequence, 4);
    put_le(out, 0, 4); // the checksum, filled in below
    out.push_back(static_cast<uint8_t>(segments));
    out.insert(out.end(), segments - 1, 255);
    out.push_back(static_cast<uint8_t>(packet.size() % 255));
    out.insert(out.end(), packet.begin(), packet.end());
    const uint32_t crc = ogg_crc(std::span(out).subspan(start));
    for (int i = 0; i < 4; i++) out[start + 22 + static_cast<size_t>(i)] = static_cast<uint8_t>(crc >> (8 * i));
    return {};
}

} // namespace

uint32_t ogg_crc(std::span<const uint8_t> data) {
    uint32_t c = 0;
    for (uint8_t x : data) c = (c << 8) ^ kCrc[(c >> 24) ^ x];
    return c;
}

Result<Samples> opus_packet_samples(std::span<const uint8_t> packet) {
    // The Python app stops with an IndexError on a packet too short.
    if (packet.empty()) return invalid("an Opus packet is empty");
    const unsigned toc = packet[0];
    const unsigned config = toc >> 3;
    int64_t frame;
    if (config < 12)
        frame = std::array{480, 960, 1920, 2880}[config & 3];
    else if (config < 16)
        frame = std::array{480, 960}[config & 1];
    else
        frame = std::array{120, 240, 480, 960}[config & 3];
    const unsigned code = toc & 3;
    int64_t frames = code == 0 ? 1 : 2;
    if (code == 3) {
        if (packet.size() < 2) return invalid("an Opus packet ends before its frame count");
        frames = packet[1] & 0x3F;
    }
    return Samples(frame * frames);
}

std::optional<Samples> OggOpus::pre_skip() const {
    if (head.size() < 12) return std::nullopt;
    return Samples(head[10] | head[11] << 8);
}

Samples OggOpus::final_granule() const {
    for (auto it = granules.rbegin(); it != granules.rend(); ++it)
        if (it->value >= 0) return *it;
    return Samples(0);
}

Result<OggOpus> parse_ogg_opus(std::span<const uint8_t> data) {
    const size_t size = data.size();
    // Bytes from..to, as far as there are any (a file cut off inside a page
    // gives what is there, as Python's slices do).
    auto part = [&](size_t from, size_t to) {
        return data.subspan(std::min(from, size), std::min(to, size) - std::min(from, size));
    };

    size_t pos = 0;
    std::optional<uint32_t> serial;
    std::vector<OpusPacket> packets;
    std::vector<Samples> granules;
    OpusPacket partial;
    std::optional<uint32_t> next_sequence;
    std::vector<uint8_t> page;
    while (pos < size) {
        if (!starts_with(part(pos, pos + 4), "OggS")) return invalid(std::format("no Ogg page at byte {}", pos));
        // The Python app stops with a struct.error or an IndexError when the
        // file ends inside a page's header.
        if (pos + 18 > size) return invalid(std::format("Ogg page cut short at byte {}", pos));
        uint64_t granule_bits = 0;
        for (int i = 7; i >= 0; i--) granule_bits = granule_bits << 8 | data[pos + 6 + static_cast<size_t>(i)];
        const int64_t granule = static_cast<int64_t>(granule_bits);
        uint32_t page_serial = 0;
        for (int i = 3; i >= 0; i--) page_serial = page_serial << 8 | data[pos + 14 + static_cast<size_t>(i)];
        if (!serial)
            serial = page_serial;
        else if (page_serial != *serial)
            return invalid("more than one logical stream (chained Ogg)");
        if (pos + 26 >= size) return invalid(std::format("Ogg page cut short at byte {}", pos));
        const size_t nseg = data[pos + 26];
        const auto lacing = part(pos + 27, pos + 27 + nseg);
        size_t body = pos + 27 + nseg;
        // A page is taken only when it is whole and sound: all of it is there, its checksum is right, it is
        // the page after the last one, and it goes on with a packet exactly when the last page left one
        // open. A file that fails here is not cut by the app. (The Python app checks none of this: a damaged
        // page was cut and written like a sound one, and a file that ends inside a page gave short packets.
        // Fixed here, the plan.)
        size_t page_end = body;
        for (uint8_t lv : lacing) page_end += lv;
        if (lacing.size() < nseg || page_end > size)
            return invalid(std::format("Ogg file ends inside the page at byte {}", pos));
        page.assign(data.begin() + static_cast<std::ptrdiff_t>(pos),
                    data.begin() + static_cast<std::ptrdiff_t>(page_end));
        uint32_t stored = 0, sequence = 0;
        for (int i = 3; i >= 0; i--) {
            stored = stored << 8 | page[22 + static_cast<size_t>(i)];
            sequence = sequence << 8 | page[18 + static_cast<size_t>(i)];
        }
        std::fill(page.begin() + 22, page.begin() + 26, uint8_t{0});
        if (ogg_crc(page) != stored) return invalid(std::format("Ogg page at byte {} has a wrong checksum", pos));
        if (next_sequence && sequence != *next_sequence)
            return invalid(std::format("Ogg page {} comes where page {} should (a page is missing or out of order)",
                                       sequence, *next_sequence));
        next_sequence = sequence + 1;
        if (((page[5] & 1) != 0) != !partial.empty())
            return invalid(std::format("Ogg page at byte {} does not go on where the page before it stopped", pos));
        size_t ended = 0;
        for (uint8_t lv : lacing) {
            const auto piece = part(body, body + lv);
            partial.insert(partial.end(), piece.begin(), piece.end());
            body += lv;
            if (lv < 255) {
                packets.push_back(std::move(partial));
                partial.clear();
                granules.emplace_back(-1);
                ended++;
            }
        }
        if (ended) granules.back() = Samples(granule); // the page's granule belongs to the last packet ending on it
        pos = body;
    }
    if (!partial.empty()) return invalid("stream ends inside a packet");
    if (packets.size() < 2 || !starts_with(packets[0], "OpusHead")) return invalid("not an Ogg Opus stream");
    if (!starts_with(packets[1], "OpusTags")) return invalid("OpusTags header missing");

    OggOpus stream;
    stream.head = std::move(packets[0]);
    stream.tags = std::move(packets[1]);
    stream.serial = *serial;
    stream.packets.assign(std::make_move_iterator(packets.begin() + 2), std::make_move_iterator(packets.end()));
    stream.granules.assign(granules.begin() + 2, granules.end());
    return stream;
}

Result<OggOpus> read_ogg_opus(const std::string &path) {
    auto file = MappedFile::open(path);
    if (!file) return std::unexpected(file.error());
    return parse_ogg_opus(file->bytes());
}

Result<std::vector<uint8_t>> build_ogg_opus(const OggOpus &stream, std::span<const OpusPacket> packets,
                                            Samples pre_skip, Samples end_granule) {
    if (pre_skip.value < 0 || pre_skip.value > 0xFFFF)
        return invalid(std::format("pre-skip {} does not fit in 16 bits", pre_skip.value));
    // The Python app stops with a struct.error on a head this short.
    if (stream.head.size() < 12)
        return invalid(std::format("OpusHead of {} bytes has no pre-skip", stream.head.size()));
    OpusPacket head = stream.head;
    head[10] = static_cast<uint8_t>(pre_skip.value & 0xFF);
    head[11] = static_cast<uint8_t>(pre_skip.value >> 8);

    std::vector<uint8_t> out;
    if (auto page = add_page(out, 2, 0, stream.serial, 0, head); !page) return std::unexpected(page.error());
    if (auto page = add_page(out, 0, 0, stream.serial, 1, stream.tags); !page) return std::unexpected(page.error());
    int64_t granule = 0;
    for (size_t i = 0; i < packets.size(); i++) {
        const auto samples = opus_packet_samples(packets[i]);
        if (!samples) return std::unexpected(samples.error());
        granule += samples->value;
        const bool last = i == packets.size() - 1;
        if (auto page = add_page(out, last ? 4 : 0, last ? end_granule.value : granule, stream.serial,
                                 static_cast<uint32_t>(2 + i), packets[i]);
            !page)
            return std::unexpected(page.error());
    }
    return out;
}

Result<void> write_ogg_opus(const std::string &path, const OggOpus &stream, std::span<const OpusPacket> packets,
                            Samples pre_skip, Samples end_granule) {
    const auto bytes = build_ogg_opus(stream, packets, pre_skip, end_granule);
    if (!bytes) return std::unexpected(bytes.error());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char *>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
    file.close();
    if (!file) return fail(Msg::FileWriteFailed, std::format("cannot write {}: {}", path, std::strerror(errno)));
    return {};
}

} // namespace vsg::audio
