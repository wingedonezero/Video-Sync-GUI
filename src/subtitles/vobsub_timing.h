// Moving a VobSub track by a delay, without touching its pictures.
//
// Only the .idx text changes: every "timestamp:" line gets the delay added,
// in whole milliseconds, and every other byte of the file stays as it is.
// mkvmerge takes a subtitle's time from the .idx when it muxes, so the .sub
// is never written. The .sub is only read, to learn when each subtitle ends
// (its stop command), for the frame audit.
//
// The .idx is handled as the job's step hands it over: its bytes read as
// Latin-1, one character a byte.
//
// Port of python/vsg_core/subtitles/operations/vobsub_timing.py.

#ifndef VSG_SUBTITLES_VOBSUB_TIMING_H
#define VSG_SUBTITLES_VOBSUB_TIMING_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "subtitles/bitmap_audit.h"

namespace vsg::subtitles {

// One "timestamp:" line of an .idx.
struct IdxTimestamp {
    int64_t index = 0;
    int64_t timestamp_ms = 0;
    int64_t filepos = 0;
    size_t line_start = 0; // where the line's match begins in the text (blank lines before it are part of it)
    size_t line_end = 0;   // one past its end
};

std::vector<IdxTimestamp> parse_idx_timestamps(std::string_view idx_text);

// The subtitle's data at a place of the .sub: its packets' payloads up to the
// length the subtitle itself gives. Empty when the place is no packet.
std::vector<uint8_t> read_spu_at(std::span<const uint8_t> sub_data, int64_t filepos, int64_t max_read = 65536 * 10);

// The delay of the subtitle's stop command, in ms; 0 when it has none.
int64_t stop_display_delay_ms(std::span<const uint8_t> spu);

// When each entry ends and how that was found: "spu" (its own stop command),
// "next_idx" (the next entry's start less 24 ms) or "default" (three seconds,
// for the last entry). Both lists are by entry, in the entries' order.
struct IdxEndTimes {
    std::vector<int64_t> end_ms;
    std::vector<std::string> source;
};
IdxEndTimes infer_idx_end_times(std::span<const IdxTimestamp> entries,
                                std::optional<std::span<const uint8_t>> sub_data);

struct VobSubShift {
    std::string idx_text; // the new .idx
    int64_t entries_total = 0;
    int64_t entries_shifted = 0;
    int64_t entries_dropped = 0;      // entries that would have started before 0
    int64_t delay_lines_stripped = 0; // "delay:" lines taken out (the new times are absolute)
    double requested_delay_ms = 0;
    int64_t applied_delay_ms = 0;
    int64_t earliest_timestamp_ms = 0; // before the move; 0 with no entries
    int64_t latest_timestamp_ms = 0;
    std::optional<Tier2FrameAlignment> tier2;
    std::optional<UniformDelayChoice> delay_choice;
    std::vector<std::string> end_time_sources; // by entry; empty when no frame mapping was given
};

// Moves every timestamp line by the delay. With a frame mapping the whole-ms
// delay is the one that keeps most starts and ends on their intended frame
// (bitmap_audit.h), else the delay rounded; with frame_alignment_audit as
// well, where every start and end lands is recorded. An entry that would
// start before 0 is dropped (drop_negative) or put at 0.
VobSubShift shift_vobsub(std::string_view idx_text, std::optional<std::span<const uint8_t>> sub_data, double delay_ms,
                         const FrameMapping *mapping = nullptr, bool frame_alignment_audit = false,
                         bool drop_negative = true, std::vector<std::string> *log = nullptr);

} // namespace vsg::subtitles

#endif
