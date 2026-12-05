// Removing dialogue normalisation from AC-3 / E-AC-3, done by the app. Port
// of the Python app's python/vsg_core/audio_processing/dialnorm.py.
//
// The same header edit as mkvmerge's --remove-dialog-normalization-gain
// (MKVToolNix common/ac3.cpp, remove_dialog_normalization_gain_impl): set
// dialnorm (and dialnorm2 for dual mono) to 31, the level at which a decoder
// turns nothing down, then rewrite CRC1 (AC-3 only) and CRC2. When the new
// CRC2 would read as a sync word, the crcrsv bit is set and CRC2 computed
// again. Doing it before the mux means the MKV holds exactly the bytes the
// app wrote, so the check after the mux can compare them byte for byte.
//
// TrueHD is not handled, on purpose: editing its dialnorm breaks Atmos data,
// and the app never asks for it. Nor does it ask for E-AC-3 Atmos (JOC):
// after this exact edit receivers play it as plain DD+.
//
// The Python app also has versions of these that work on many frames at once
// with numpy, because CRCs byte by byte are slow there. They give the same
// bytes (its own test requires it); here one frame at a time is fast enough.

#ifndef VSG_AUDIO_DIALNORM_H
#define VSG_AUDIO_DIALNORM_H

#include <cstddef>
#include <cstdint>
#include <span>

#include "base/error.h"

namespace vsg::audio {

inline constexpr unsigned kDialnormRemoved = 31;

// CRC-16 of A/52: polynomial 0x8005, highest bit first, starting from 0.
uint16_t crc16(std::span<const uint8_t> data);

// CRC1 of an AC-3 frame: the value that makes the CRC of its first 5/8 zero.
// The frame is at least 4 bytes (the Python app never returns on less).
uint16_t ac3_crc1(std::span<const uint8_t> frame);
// CRC2: of everything between the sync word and the last two bytes.
uint16_t ac3_crc2(std::span<const uint8_t> frame);

// Both stored CRCs of one AC-3 frame, or the one of an E-AC-3 frame, are right.
bool checksums_ok(std::span<const uint8_t> frame, bool is_eac3);

// Where mkvmerge finds dialnorm (and dialnorm2, for dual mono) in a frame, as
// bit positions from the frame's start.
struct DialnormPositions {
    bool is_eac3 = false;
    int count = 0; // 1, or 2 for dual mono
    size_t bit[2] = {0, 0};
};

// AudioFrameInvalid when the frame is neither (by its bsid) or ends inside
// the header fields read on the way.
Result<DialnormPositions> dialnorm_positions(std::span<const uint8_t> frame);

// n bits from bit position bit, the highest first; bits past the end read as 0.
unsigned get_bits(std::span<const uint8_t> data, size_t bit, int n);

// Edits one frame in place; true when it changed (false: every level was
// already 31, nothing is touched). AudioFrameInvalid as above.
Result<bool> remove_dialnorm_frame(std::span<uint8_t> frame);

} // namespace vsg::audio

#endif
