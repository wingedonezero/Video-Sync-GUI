// Does a text subtitle track end after the video does? The count of lines
// that do, and, when asked for, the fix: such lines are cut to the video's
// end or dropped.
//
// Port of python/vsg_core/subtitles/operations/duration_audit.py.
//
// The lines must carry their final times, on Source 1's timeline (after
// sync): their end times are compared with Source 1's own duration.

#ifndef VSG_SUBTITLES_DURATION_AUDIT_H
#define VSG_SUBTITLES_DURATION_AUDIT_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "subtitles/data.h"

namespace vsg::subtitles {

// A line ending more than this past the video is counted: about one frame at
// 23.976, so a coincidence of rounding is not, and anything seen on screen is.
inline constexpr double kOverflowThresholdMs = 42.0;

struct ClampAction {
    int64_t event_index = 0;
    std::string action; // "clamped" or "dropped"
    double start_ms = 0;
    double end_ms = 0;                 // the end before
    std::optional<double> new_end_ms;  // the end after (a clamped line only)
    std::string text_preview;          // the first 40 characters, line breaks as spaces
};

struct ClampResult {
    double video_duration_ms = 0;
    int64_t clamp_target_ms = 0; // the end written to clamped lines: the last centisecond at or before the video's end
    int64_t events_clamped = 0;
    int64_t events_dropped = 0;
    std::vector<ClampAction> actions;
    int64_t touched() const { return events_clamped + events_dropped; }
};

// Cuts the lines (comments left alone) that outlast the video:
//   * a line that starts before the video's end and ends after it ends at
//     the last centisecond at or before the video's end (a centisecond, so
//     the ASS writer's rounding cannot put it past the end again);
//   * a line that starts at or after the video's end is removed;
//   * so is a line the cut would leave with no length.
ClampResult clamp_events_to_video_end(std::vector<Event> &events, double video_duration_ms);

struct DurationAudit {
    std::string track_label;
    std::optional<double> video_duration_ms;
    int64_t events_total = 0;
    int64_t events_overflow = 0;         // end beyond the video by more than the threshold
    int64_t events_start_past_video = 0; // start at or after the video's end
    double max_end_ms = 0;               // the latest end of a line that is no comment
    double overflow_ms = 0;              // max_end_ms - video_duration_ms (0 when the duration is not known)
    bool clamp_applied = false;
    int64_t events_clamped = 0;
    int64_t events_dropped = 0;
    bool has_overflow() const { return events_overflow > 0; }
};

DurationAudit audit_subtitle_duration(const std::vector<Event> &events, std::optional<double> video_duration_ms, const std::string &track_label,
                                      const ClampResult *clamp = nullptr);

} // namespace vsg::subtitles

#endif
