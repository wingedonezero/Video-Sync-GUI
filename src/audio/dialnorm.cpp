#include "audio/dialnorm.h"

#include <algorithm>
#include <array>
#include <format>

namespace vsg::audio {

namespace {

constexpr uint16_t kSyncWord = 0x0B77;
constexpr uint32_t kCrc16Poly = (1u << 0) | (1u << 2) | (1u << 15) | (1u << 16); // x^16 + x^15 + x^2 + 1

constexpr std::array<uint16_t, 256> crc16_table() {
    std::array<uint16_t, 256> table{};
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i << 8;
        for (int bit = 0; bit < 8; bit++) c = c & 0x8000 ? (c << 1) ^ 0x8005 : c << 1;
        table[i] = static_cast<uint16_t>(c & 0xFFFF);
    }
    return table;
}

constexpr std::array<uint16_t, 256> kCrc16 = crc16_table();

// Polynomials over bits, modulo poly.
uint32_t mul_poly(uint32_t a, uint32_t b, uint32_t poly) {
    uint32_t c = 0;
    while (a) {
        if (a & 1) c ^= b;
        a >>= 1;
        b <<= 1;
        if (b & (1u << 16)) b ^= poly;
    }
    return c;
}

uint32_t pow_poly(uint32_t a, uint64_t n, uint32_t poly) {
    uint32_t r = 1;
    while (n) {
        if (n & 1) r = mul_poly(r, a, poly);
        a = mul_poly(a, a, poly);
        n >>= 1;
    }
    return r;
}

// Reads bits, the highest of each byte first; a read past the end is
// remembered (the Python app stops with an IndexError there).
class BitReader {
  public:
    explicit BitReader(std::span<const uint8_t> data, size_t pos) : data_(data), pos_(pos) {}

    unsigned get(int n) {
        unsigned value = 0;
        for (int i = 0; i < n; i++, pos_++) {
            value <<= 1;
            if (pos_ >> 3 >= data_.size())
                overrun_ = true;
            else
                value |= (data_[pos_ >> 3] >> (7 - (pos_ & 7))) & 1u;
        }
        return value;
    }
    size_t pos() const { return pos_; }
    bool overrun() const { return overrun_; }

  private:
    std::span<const uint8_t> data_;
    size_t pos_;
    bool overrun_ = false;
};

bool fits(std::span<const uint8_t> data, size_t bit, size_t n) {
    return bit + n <= data.size() * 8;
}

void put_bits(std::span<uint8_t> data, size_t bit, int n, unsigned value) {
    for (int i = 0; i < n; i++) {
        const size_t p = bit + static_cast<size_t>(i);
        const auto mask = static_cast<uint8_t>(1u << (7 - (p & 7)));
        if ((value >> (n - 1 - i)) & 1)
            data[p >> 3] |= mask;
        else
            data[p >> 3] &= static_cast<uint8_t>(~mask);
    }
}

std::unexpected<Error> too_short(std::span<const uint8_t> frame) {
    return fail(Msg::AudioFrameInvalid, std::format("frame of {} bytes ends inside its header", frame.size()));
}

void put_be16(std::span<uint8_t> data, size_t at, uint16_t value) {
    data[at] = static_cast<uint8_t>(value >> 8);
    data[at + 1] = static_cast<uint8_t>(value & 0xFF);
}

} // namespace

unsigned get_bits(std::span<const uint8_t> data, size_t bit, int n) {
    BitReader r(data, bit);
    return r.get(n);
}

uint16_t crc16(std::span<const uint8_t> data) {
    uint16_t c = 0;
    for (uint8_t x : data) c = static_cast<uint16_t>((c << 8) ^ kCrc16[(c >> 8) ^ x]);
    return c;
}

uint16_t ac3_crc1(std::span<const uint8_t> frame) {
    const size_t words = frame.size() >> 1;
    const size_t words_58 = (words >> 1) + (words >> 3);
    if (words_58 == 0) return 0; // under 4 bytes: no 5/8 to speak of
    const size_t stop = 2 * words_58;
    const uint16_t crc = stop > 4 ? crc16(frame.subspan(4, stop - 4)) : 0;
    const uint32_t inverse = pow_poly(kCrc16Poly >> 1, 16 * words_58 - 16, kCrc16Poly);
    return static_cast<uint16_t>(mul_poly(inverse, crc, kCrc16Poly));
}

uint16_t ac3_crc2(std::span<const uint8_t> frame) {
    return frame.size() > 4 ? crc16(frame.subspan(2, frame.size() - 4)) : 0;
}

bool checksums_ok(std::span<const uint8_t> frame, bool is_eac3) {
    // A stored CRC is the two bytes there; where the frame is too short to
    // hold them, the bytes that are there (as Python's slices give).
    auto stored = [&](size_t from, size_t to) {
        unsigned value = 0;
        for (size_t i = std::min(from, frame.size()); i < std::min(to, frame.size()); i++)
            value = value << 8 | frame[i];
        return value;
    };
    if (!is_eac3 && (frame.size() < 4 || stored(2, 4) != ac3_crc1(frame))) return false;
    return stored(frame.size() < 2 ? 0 : frame.size() - 2, frame.size()) == ac3_crc2(frame);
}

Result<DialnormPositions> dialnorm_positions(std::span<const uint8_t> frame) {
    if (frame.size() < 6) return too_short(frame);
    const unsigned bsid = frame[5] >> 3;
    BitReader r(frame, 16);
    DialnormPositions found;
    if (bsid <= 8) { // AC-3
        r.get(16);   // crc1
        r.get(2);    // fscod
        r.get(6);    // frmsizecod
        r.get(5);    // bsid
        r.get(3);    // bsmod
        const unsigned acmod = r.get(3);
        if ((acmod & 1) && acmod != 1) r.get(2); // cmixlev
        if (acmod & 4) r.get(2);                 // surmixlev
        if (acmod == 2) r.get(2);                // dsurmod
        r.get(1);                                // lfeon
        found.bit[found.count++] = r.pos();
        r.get(5);
        if (r.get(1)) r.get(8); // compre
        if (r.get(1)) r.get(8); // langcode
        if (r.get(1)) r.get(7); // audprodie
        if (acmod == 0) found.bit[found.count++] = r.pos();
    } else if (bsid > 10 && bsid <= 16) { // E-AC-3
        found.is_eac3 = true;
        r.get(2);  // strmtyp
        r.get(3);  // substreamid
        r.get(11); // frmsiz
        r.get(2);  // fscod
        r.get(2);  // fscod2 / numblkscod
        const unsigned acmod = r.get(3);
        r.get(1); // lfeon
        r.get(5); // bsid
        found.bit[found.count++] = r.pos();
        r.get(5);
        if (r.get(1)) r.get(8); // compre
        if (acmod == 0) found.bit[found.count++] = r.pos();
    } else {
        return fail(Msg::AudioFrameInvalid, std::format("not an AC-3 / E-AC-3 frame (bsid {})", bsid));
    }
    if (r.overrun()) return too_short(frame);
    return found;
}

Result<bool> remove_dialnorm_frame(std::span<uint8_t> frame) {
    const auto found = dialnorm_positions(frame);
    if (!found) return std::unexpected(found.error());
    bool all_removed = true;
    for (int i = 0; i < found->count; i++) {
        if (!fits(frame, found->bit[i], 5)) return too_short(frame);
        // As the Python app's all(): the levels are looked at in order, and a
        // level that is not 31 ends the looking.
        if (get_bits(frame, found->bit[i], 5) != kDialnormRemoved) {
            all_removed = false;
            break;
        }
    }
    if (all_removed) return false;
    for (int i = 0; i < found->count; i++)
        if (!fits(frame, found->bit[i], 5)) return too_short(frame);
    for (int i = 0; i < found->count; i++) put_bits(frame, found->bit[i], 5, kDialnormRemoved);

    const size_t size = frame.size();
    if (!found->is_eac3) put_be16(frame, 2, ac3_crc1(frame));
    frame[size - 3] &= 0xFE; // crcrsv
    uint16_t crc2 = ac3_crc2(frame);
    if (crc2 == kSyncWord) {
        frame[size - 3] |= 0x01;
        crc2 = ac3_crc2(frame);
    }
    put_be16(frame, size - 2, crc2);
    return true;
}

} // namespace vsg::audio
