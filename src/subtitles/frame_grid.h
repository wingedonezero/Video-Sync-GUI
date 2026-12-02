// Where a video's frames are in time, and what follows from it for a
// subtitle's times: which frame a time shows on, an exact move by whole
// frames from one video's frames to another's, the checks on a timeline.
//
// Port of
//   python/vsg_core/subtitles/frame_utils/frame_clock.py   FrameClock
//   python/vsg_core/subtitles/frame_utils/frame_table.py   FrameTable, FrameShift, frame_at,
//                                                          check_timeline, parse_timecodes_v2
//   python/vsg_core/subtitles/frame_grids.py               the parts that need no job: the notes on
//                                                          Source 1's timeline, the match of two
//                                                          timelines at a frame offset
//
// Two kinds of grid:
//   FrameTable  the real time of every frame, read from the file (an ffms2
//               index: src/media/frame_index.h). What a player goes by.
//   FrameClock  the times a constant frame rate would give, starting at 0,
//               each rounded to a millisecond. Exact for a clean Blu-ray
//               remux, wrong for much else; the fallback.
// Both answer the two questions rounding and the audits ask: which frame is
// this time on, and when does frame N start.

#ifndef VSG_SUBTITLES_FRAME_GRID_H
#define VSG_SUBTITLES_FRAME_GRID_H

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "media/frame_index.h"

namespace vsg::subtitles {

class FrameGrid {
  public:
    virtual ~FrameGrid() = default;
    // The first frame at or after time_ms: the frame a time shows from.
    virtual int64_t frame_of(double time_ms) const = 0;
    // When frame n is shown.
    virtual double frame_ms(int64_t n) const = 0;
    // The usual length of a frame: for log lines only, never for grid sums.
    virtual double frame_duration_ms() const = 0;
    virtual std::string label() const = 0;
    // How many frames there are; nothing for a grid that goes on for ever.
    virtual std::optional<int64_t> num_frames() const = 0;

    // Whether frame n is one of the grid's own frames.
    bool in_range(int64_t n) const {
        const std::optional<int64_t> frames = num_frames();
        return !frames || (n >= 0 && n < *frames);
    }
};

// The grid of a constant num/den frames a second from 0, in whole
// milliseconds, a half rounded up: frame_ms(n) = round(n * 1000 * den / num),
// worked out in whole numbers. (For n up to about 10^12; beyond that Python's
// numbers grow and these do not.)
class FrameClock final : public FrameGrid {
  public:
    FrameClock(int64_t num, int64_t den) : num_(num), den_(den) {}
    int64_t num() const { return num_; }
    int64_t den() const { return den_; }

    int64_t frame_ms_whole(int64_t n) const;
    bool is_on_frame(double time_ms) const;

    int64_t frame_of(double time_ms) const override;
    double frame_ms(int64_t n) const override { return static_cast<double>(frame_ms_whole(n)); }
    double frame_duration_ms() const override { return 1000.0 * static_cast<double>(den_) / static_cast<double>(num_); }
    std::string label() const override;
    std::optional<int64_t> num_frames() const override { return std::nullopt; }

  private:
    int64_t num_;
    int64_t den_;
};

// The real time of every frame, in the order shown, strictly increasing.
class FrameTable final : public FrameGrid {
  public:
    // From per-frame times in milliseconds, in any order. Fails with
    // FrameTimesInvalid for fewer than two, or two frames at one time.
    static Result<FrameTable> from_timestamps(std::vector<double> times_ms, std::string origin);

    const std::vector<double> &times_ms() const { return times_; }
    double nominal_frame_ms() const { return nominal_; } // the average frame length, holes left out
    const std::string &origin() const { return origin_; }

    int64_t frame_of(double time_ms) const override;
    // Outside the frames there are, the grid goes on with the length of the
    // first or the last frame.
    double frame_ms(int64_t n) const override;
    double frame_duration_ms() const override { return nominal_; }
    std::string label() const override;
    std::optional<int64_t> num_frames() const override { return static_cast<int64_t>(times_.size()); }
    int64_t size() const { return static_cast<int64_t>(times_.size()); }

  private:
    std::vector<double> times_;
    double nominal_ = 0;
    std::string origin_;
};

// A video's frame table from its ffms2 index (read from index_path, or built
// and written there): the Python app's build_frame_table. Fails with the
// index's own error, with FrameTimesInvalid when the times are no frame list,
// and when the count of times is not the count of frames the video gives.
Result<FrameTable> read_frame_table(const std::string &video, const std::string &index_path,
                                    const std::atomic<bool> *cancel = nullptr);
// The second half of that, for a caller that read the index itself.
Result<FrameTable> frame_table_of(const media::FrameIndex &index);

// A "timecode format v2" file: a header line, then one time in milliseconds
// per line. Nothing when the header is missing or a line is no number.
std::optional<std::vector<double>> parse_timecodes_v2(std::string_view text);

// The frame time_ms sits exactly on, or nothing when it is between frames.
// A subtitle time is in whole milliseconds: it is on a frame when it is that
// frame's time, or (for a container with finer frame times) that time cut or
// rounded to the millisecond.
std::optional<int64_t> frame_at(const FrameGrid &grid, double time_ms);

// An exact move by whole frames: a time sitting on source frame k goes to the
// time of target frame k + frames. Any other time takes the flat delay, or,
// with per_frame, the delay of the frame it shows from.
struct FrameShift {
    const FrameGrid *source = nullptr;
    const FrameGrid *target = nullptr;
    int64_t frames = 0;
    std::optional<int64_t> source_end; // source frames from here on take the flat delay; nothing = the whole file
    bool per_frame = false;

    double shifted_ms(double time_ms, double flat_delay_ms) const;
    // Where the move applies, for the log.
    std::string coverage() const;
};

// ---- a timeline's own faults ----

struct TimelineGap {
    int64_t frame = 0; // the first frame after the gap
    double before_ms = 0;
    double after_ms = 0;
    double jump_ms() const { return after_ms - before_ms; }
};

struct TimelineCheck {
    double first_frame_ms = 0;
    double regular_max_ms = 0; // the longest frame length that is part of the cadence
    std::vector<TimelineGap> gaps;
};

// Jumps in the timeline (holes in the stream), judged by the file's own
// cadence: a frame length that at least 1 % of the frames have is regular
// (soft telecine's long frames are), and a jump of more than 1.75 times the
// longest regular length is a gap.
TimelineCheck check_timeline(const FrameTable &table);

struct FrameGridNote {
    bool warning = false;
    std::string message;
    std::string label = "Source 1 frame grid";
};

// What the first read of Source 1's timeline reports (the notes of the
// Python app's source1_frame_table): a first frame not at 0, each gap, and
// how the constant-rate formula compares with the real times.
std::vector<FrameGridNote> timeline_notes(const FrameTable &table, const FrameClock *clock);

// H:MM:SS.mmm for log lines.
std::string format_clock(double ms);

// ---- two timelines at a frame offset ----

// What the frame matcher found, as far as the grids need it (the Python app's
// "details" of a sliding match).
struct MatchDetails {
    std::string reason;                            // "sliding-matched" when frames were matched
    std::optional<int64_t> index_consensus_frames; // the offset in frame numbers the matcher settled on
    int64_t pts_delta_frames = 0;                  // the difference of the two files' first frame times, in frames
    std::optional<double> video_offset_ms;         // the offset the matcher measured in time
    std::optional<double> source_fps;
    std::optional<double> target_fps;
    std::optional<int64_t> compared_source_end; // one past the last source frame any window compared
    std::optional<int64_t>
        frame_offset; // the offset in frames by the constant-rate formula (for when real times cannot be read)
};

struct MatchedFrames {
    int64_t frames = 0;     // source frame k shows on target frame k + frames
    int64_t source_end = 0; // for every source frame below this
    double creep_ms =
        0; // above 0: the paired times drift by this much (the same pictures on a slightly different clock)
};

// The frame offset of a match, when both real timelines bear it out: every
// pair of frames (k, k + offset) the same distance apart in time, up to what
// whole milliseconds allow. With allow_tail, pairs that stop agreeing after
// every picture the matcher compared still give the offset, up to the break.
// With allow_creep, paired times that drift smoothly by less than half a
// frame are accepted when both videos declare the same frame rate. The log
// lines the Python app writes are added to `log`.
std::optional<MatchedFrames> matched_frame_range(const FrameTable &source, const FrameTable &target,
                                                 const MatchDetails &details, bool allow_tail, bool allow_creep,
                                                 std::vector<std::string> &log);

} // namespace vsg::subtitles

#endif
