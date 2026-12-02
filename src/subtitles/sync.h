// Moving a track's lines to another video's time: by one delay, or, where a
// frame match was verified, by whole frames exactly.
//
// Port of
//   python/vsg_core/subtitles/sync_utils.py                    apply_delay_to_events, build_frame_shift
//   python/vsg_core/subtitles/sync_mode_plugins/time_based.py  the time-based sync mode
//
// The Python app's sync modes are plugins looked up by name; here each is a
// function, and the step that runs a job picks one.

#ifndef VSG_SUBTITLES_SYNC_H
#define VSG_SUBTITLES_SYNC_H

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "subtitles/data.h"
#include "subtitles/frame_grid.h"

namespace vsg::subtitles {

// Moves every line that is no comment and records on it what was done.
// Without a frame shift every time moves by delay_ms. With one, a time that
// sits exactly on a frame of the source video moves to the paired frame of
// Source 1 (so frame-locked lines land dead on their frame), and every other
// time takes the delay. Returns how many lines were moved.
int64_t apply_delay_to_events(Data &data, double delay_ms, bool snapped_to_frame = false,
                              const FrameShift *frame_shift = nullptr);

// An exact whole-frame shift for a source, or nothing when one flat delay is
// the right move. Only when the delay came from frame matching (not from the
// audio fallback), there is no global shift, both videos' real frame times
// could be read and bear the matched offset out (matched_frame_range, with a
// tail and creep allowed). load_source reads the source video's frame table;
// it is only called once the cheap conditions hold, and may give nothing.
//
// When real frame times cannot be read at all, the constant-rate formula's
// shift is the stand-in (both sides the same clock, and only when the two
// files start at the same time): that is reported through `warnings`. When
// real times are there and show the offset does not hold, there is no
// stand-in: the flat delay is right.
//
// The grids must outlive the shift returned.
std::optional<FrameShift> build_frame_shift(const std::function<const FrameTable *()> &load_source,
                                            const FrameGrid *target, const FrameClock *target_clock,
                                            const MatchDetails &details, double global_shift_ms, bool fallback,
                                            std::vector<std::string> &log, std::vector<std::string> &warnings);

// The time-based sync mode. Without use_raw_values (the default setting)
// nothing is moved: mkvmerge applies the delay when it muxes. With it, every
// line is moved by the delay here. The operation is recorded on the track
// either way, and the Python app's log lines are added to `log`.
OperationResult time_based_sync(Data &data, double total_delay_ms, bool use_raw_values, std::vector<std::string> &log);

} // namespace vsg::subtitles

#endif
