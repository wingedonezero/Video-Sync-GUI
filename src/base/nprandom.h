// numpy's random numbers: numpy.random.default_rng(seed), as far as the
// Python app uses it. The app's VideoDiff picks its trial matches with
// default_rng(seed=42).integers(0, n); to give the same answer the native
// code has to draw the same numbers. numpy promises this stream stays the
// same from version to version.
//
// The generator is PCG64 (a 128-bit state, 64 bits out per step), seeded
// through numpy's SeedSequence, which stirs the seed into the state.

#ifndef VSG_BASE_NPRANDOM_H
#define VSG_BASE_NPRANDOM_H

#include <cstdint>

namespace vsg::np {

class Generator {
  public:
    // default_rng(seed) for a whole number seed from 0 up.
    explicit Generator(uint64_t seed);

    // rng.integers(low, high): a whole number from low up to, not
    // including, high (high above low), each as likely as the others.
    int64_t integers(int64_t low, int64_t high);

  private:
    unsigned __int128 state_ = 0, increment_ = 0;
    bool has_half_ = false; // numpy hands out a 64-bit step in two halves
    uint32_t half_ = 0;
    uint64_t next64();
    uint32_t next32();
};

} // namespace vsg::np

#endif
