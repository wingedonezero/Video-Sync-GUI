#include "base/nprandom.h"

#include <array>
#include <bit>
#include <vector>

namespace vsg::np {

namespace {

using u128 = unsigned __int128;

// numpy.random.SeedSequence(seed).generate_state(4, uint64): the seed
// stirred into a pool of four 32-bit words, and eight words drawn from it.
std::array<uint64_t, 4> seed_words(uint64_t seed) {
    constexpr uint32_t kInitA = 0x43b0d7e5, kMultA = 0x931e8875, kInitB = 0x8b51f9dd, kMultB = 0x58f38ded;
    constexpr uint32_t kMixL = 0xca01f9dd, kMixR = 0x4973f715;
    // the seed as 32-bit words, the low one first (at least one word)
    std::vector<uint32_t> entropy{static_cast<uint32_t>(seed)};
    if (seed >> 32) entropy.push_back(static_cast<uint32_t>(seed >> 32));

    uint32_t hash_const = kInitA;
    auto hashmix = [&](uint32_t value) {
        value ^= hash_const;
        hash_const *= kMultA;
        value *= hash_const;
        value ^= value >> 16;
        return value;
    };
    auto mix = [](uint32_t x, uint32_t y) {
        uint32_t result = kMixL * x - kMixR * y;
        result ^= result >> 16;
        return result;
    };
    std::array<uint32_t, 4> pool{};
    for (size_t i = 0; i < 4; i++) pool[i] = hashmix(i < entropy.size() ? entropy[i] : 0);
    for (size_t src = 0; src < 4; src++)
        for (size_t dst = 0; dst < 4; dst++)
            if (src != dst) pool[dst] = mix(pool[dst], hashmix(pool[src]));

    std::array<uint32_t, 8> words{};
    uint32_t out_const = kInitB;
    for (size_t i = 0; i < 8; i++) {
        uint32_t value = pool[i % 4];
        value ^= out_const;
        out_const *= kMultB;
        value *= out_const;
        value ^= value >> 16;
        words[i] = value;
    }
    std::array<uint64_t, 4> out{};
    for (size_t i = 0; i < 4; i++) out[i] = words[2 * i] | (static_cast<uint64_t>(words[2 * i + 1]) << 32);
    return out;
}

const u128 kMultiplier = (static_cast<u128>(0x2360ED051FC65DA4ull) << 64) | 0x4385DF649FCCF645ull;

} // namespace

Generator::Generator(uint64_t seed) {
    const std::array<uint64_t, 4> words = seed_words(seed);
    const u128 initial = (static_cast<u128>(words[0]) << 64) | words[1];
    const u128 sequence = (static_cast<u128>(words[2]) << 64) | words[3];
    // PCG's own start: the increment from the sequence, two steps around adding the initial state
    increment_ = (sequence << 1) | 1;
    state_ = 0;
    state_ = state_ * kMultiplier + increment_;
    state_ += initial;
    state_ = state_ * kMultiplier + increment_;
}

uint64_t Generator::next64() {
    state_ = state_ * kMultiplier + increment_;
    const uint64_t high = static_cast<uint64_t>(state_ >> 64), low = static_cast<uint64_t>(state_);
    return std::rotr(high ^ low, static_cast<int>(state_ >> 122));
}

uint32_t Generator::next32() {
    if (has_half_) {
        has_half_ = false;
        return half_;
    }
    const uint64_t next = next64();
    has_half_ = true;
    half_ = static_cast<uint32_t>(next >> 32);
    return static_cast<uint32_t>(next);
}

int64_t Generator::integers(int64_t low, int64_t high) {
    // numpy draws a number from 0 to range inclusive and adds low; a range
    // that fits 32 bits uses 32-bit draws. Lemire's method: a draw times
    // (range + 1), its high half kept, the few draws that would make some
    // numbers likelier than others thrown away.
    const uint64_t range = static_cast<uint64_t>(high) - static_cast<uint64_t>(low) - 1;
    uint64_t drawn;
    if (range == 0) {
        drawn = 0;
    } else if (range <= 0xFFFFFFFFull) {
        if (range == 0xFFFFFFFFull) {
            drawn = next32();
        } else {
            const uint32_t count = static_cast<uint32_t>(range) + 1;
            uint64_t m = static_cast<uint64_t>(next32()) * count;
            uint32_t leftover = static_cast<uint32_t>(m);
            if (leftover < count) {
                const uint32_t threshold = (0xFFFFFFFFu - static_cast<uint32_t>(range)) % count;
                while (leftover < threshold) {
                    m = static_cast<uint64_t>(next32()) * count;
                    leftover = static_cast<uint32_t>(m);
                }
            }
            drawn = m >> 32;
        }
    } else if (range == 0xFFFFFFFFFFFFFFFFull) {
        drawn = next64();
    } else {
        const uint64_t count = range + 1;
        u128 m = static_cast<u128>(next64()) * count;
        uint64_t leftover = static_cast<uint64_t>(m);
        if (leftover < count) {
            const uint64_t threshold = (0xFFFFFFFFFFFFFFFFull - range) % count;
            while (leftover < threshold) {
                m = static_cast<u128>(next64()) * count;
                leftover = static_cast<uint64_t>(m);
            }
        }
        drawn = static_cast<uint64_t>(m >> 64);
    }
    return static_cast<int64_t>(static_cast<uint64_t>(low) + drawn);
}

} // namespace vsg::np
