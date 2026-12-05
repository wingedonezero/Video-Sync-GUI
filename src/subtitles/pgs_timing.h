// Moving a PGS track by a delay, without touching its pictures.
//
// Only the 13-byte headers of the .sup's segments are read and written: every
// segment's time (and its decode time when it has one) gets the same whole
// number of milliseconds added, so everything inside a subtitle moves with
// it. No bitmap, palette or run length is looked at.
//
// For the audit the segments are paired into display events: one starts at a
// presentation segment that shows objects and ends at the next presentation
// segment that is not just a palette update.
//
// Port of python/vsg_core/subtitles/operations/pgs_timing.py.

#ifndef VSG_SUBTITLES_PGS_TIMING_H
#define VSG_SUBTITLES_PGS_TIMING_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "base/error.h"
#include "subtitles/bitmap_audit.h"

namespace vsg::subtitles {

inline constexpr int64_t kPgsTicksPerMs = 90; // the 90 kHz clock

struct PgsSegment {
    int64_t index = 0;
    size_t header_offset = 0; // where its "PG" is
    size_t payload_offset = 0;
    size_t end_offset = 0;
    int64_t pts_ticks = 0;
    int64_t dts_ticks = 0; // 0 in most files
    uint8_t seg_type = 0;
    size_t payload_length = 0;
};

// The file's segments, and how many times the "PG" mark was not where it
// should be and had to be looked for.
struct PgsSegments {
    std::vector<PgsSegment> segments;
    int64_t invalid = 0;
};
PgsSegments walk_pgs_segments(std::span<const uint8_t> data);

struct PgsDisplayEvent {
    int64_t start_pts_ticks = 0;
    std::optional<int64_t> end_pts_ticks; // nothing: shown to the file's end
    int64_t start_segment_index = 0;
    int64_t end_segment_index = 0; // the last segment that belongs to it
    int64_t composition_object_count = 0;
};
std::vector<PgsDisplayEvent> extract_pgs_events(std::span<const PgsSegment> segments, std::span<const uint8_t> data);

struct PgsShift {
    std::vector<uint8_t> data; // the new .sup
    int64_t segments_scanned = 0;
    int64_t segments_shifted = 0;
    int64_t segments_dropped = 0;
    int64_t events_dropped = 0;
    double requested_delay_ms = 0;
    int64_t applied_delay_ms = 0;
    int64_t delta_ticks = 0;
    int64_t invalid_segments = 0;
    double earliest_pts_ms = 0; // before the move
    double latest_pts_ms = 0;
    std::optional<Tier2FrameAlignment> tier2;
    std::optional<UniformDelayChoice> delay_choice;
};

// Moves every segment by the delay. With a frame mapping the whole-ms delay
// is the one that keeps most starts and ends on their intended frame
// (bitmap_audit.h), else the delay rounded; with frame_alignment_audit as
// well, where every start and end lands is recorded. An event that would
// start before 0 is dropped whole (drop_negative), or its times are put at 0.
// Fails with BitmapShiftFailed when a moved time no longer fits the format's
// 32 bits (the Python code raises there).
Result<PgsShift> shift_pgs(std::span<const uint8_t> data, double delay_ms, const FrameMapping *mapping = nullptr,
                           bool frame_alignment_audit = false, bool drop_negative = true,
                           std::vector<std::string> *log = nullptr);

} // namespace vsg::subtitles

#endif
