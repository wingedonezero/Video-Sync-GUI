#include "subtitles/frame_grid.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>

#include "base/pystats.h"
#include "base/pytext.h"
#include "media/frame_index.h"

namespace vsg::subtitles {

namespace {

// Two timelines kept in whole milliseconds can be up to 1 ms apart about the
// same instant (each rounds by up to half a millisecond). A larger spread in
// the difference of paired frames is a hole or another frame rate.
constexpr double kMsSpread = 1.0;
// A frame length is part of the cadence when at least this share of the frames has it.
constexpr double kRegularShare = 0.01;
// A jump is a gap when it is this many times the longest regular length: one
// frame missing doubles it, soft telecine only reaches 1.5.
constexpr double kGapFactor = 1.75;

// Python's // for whole numbers: towards minus infinity.
__int128 floor_div(__int128 a, __int128 b) {
    __int128 q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) q--;
    return q;
}

} // namespace

// ---- FrameClock ----

int64_t FrameClock::frame_ms_whole(int64_t n) const {
    return static_cast<int64_t>(
        floor_div(static_cast<__int128>(2) * n * 1000 * den_ + num_, static_cast<__int128>(2) * num_));
}

int64_t FrameClock::frame_of(double time_ms) const {
    // an estimate, then a step or two to the exact place
    int64_t n = static_cast<int64_t>(time_ms * static_cast<double>(num_) / static_cast<double>(1000 * den_));
    while (n > 0 && static_cast<double>(frame_ms_whole(n)) >= time_ms) n--;
    while (static_cast<double>(frame_ms_whole(n)) < time_ms) n++;
    return n;
}

bool FrameClock::is_on_frame(double time_ms) const {
    return frame_ms_whole(frame_of(time_ms)) == py::round_half_even(time_ms);
}

std::string FrameClock::label() const {
    return std::format("{}/{} CFR formula", num_, den_);
}

// ---- FrameTable ----

Result<FrameTable> FrameTable::from_timestamps(std::vector<double> times_ms, std::string origin) {
    std::sort(times_ms.begin(), times_ms.end());
    if (times_ms.size() < 2)
        return fail(Msg::FrameTimesInvalid, std::format("need at least 2 frame timestamps, got {}", times_ms.size()));
    std::vector<double> intervals;
    intervals.reserve(times_ms.size() - 1);
    for (size_t i = 0; i + 1 < times_ms.size(); i++) intervals.push_back(times_ms[i + 1] - times_ms[i]);
    const auto least = std::min_element(intervals.begin(), intervals.end());
    if (*least <= 0) {
        const size_t dup = static_cast<size_t>(least - intervals.begin());
        return fail(Msg::FrameTimesInvalid,
                    std::format("duplicate frame timestamp {} ms at frame {}", py::repr_float(times_ms[dup]), dup + 1));
    }
    // The average over the cadence, holes left out. (Not the median: a
    // container's times are whole milliseconds, and the median of 29.97
    // frames a second is 33 ms.)
    const double median = pystats::median(intervals);
    std::vector<double> cadence;
    for (const double p : intervals)
        if (p <= 2 * median) cadence.push_back(p);
    FrameTable table;
    table.times_ = std::move(times_ms);
    table.nominal_ = pystats::fmean(cadence);
    table.origin_ = std::move(origin);
    return table;
}

int64_t FrameTable::frame_of(double time_ms) const {
    return std::lower_bound(times_.begin(), times_.end(), time_ms) - times_.begin();
}

double FrameTable::frame_ms(int64_t n) const {
    const int64_t last = size() - 1;
    if (n >= 0 && n <= last) return times_[static_cast<size_t>(n)];
    if (n > last) {
        const double tail = times_[static_cast<size_t>(last)] - times_[static_cast<size_t>(last - 1)];
        return times_[static_cast<size_t>(last)] + static_cast<double>(n - last) * tail;
    }
    const double head = times_[1] - times_[0];
    return times_[0] + static_cast<double>(n) * head;
}

std::string FrameTable::label() const {
    return std::format("real timestamps ({} frames, ~{:.3f} fps, {})", size(), 1000.0 / nominal_, origin_);
}

Result<FrameTable> read_frame_table(const std::string &video, const std::string &index_path,
                                    const std::atomic<bool> *cancel) {
    const Result<media::FrameIndex> index = media::read_frame_index(video, index_path, cancel);
    if (!index) return std::unexpected(index.error());
    return frame_table_of(*index);
}

Result<FrameTable> frame_table_of(const media::FrameIndex &index) {
    Result<FrameTable> table = FrameTable::from_timestamps(media::frame_times_ms(index), "ffms2 index");
    if (!table) return table;
    if (table->size() != index.source_frames)
        return fail(Msg::FrameTimesInvalid,
                    std::format("timestamp count {} != {} frames in the index - not using real timestamps",
                                table->size(), index.source_frames));
    return table;
}

std::optional<std::vector<double>> parse_timecodes_v2(std::string_view text) {
    std::vector<std::string> lines = py::splitlines(text);
    for (std::string &line : lines) line = py::strip(line);
    if (lines.empty() || !py::lower_for_compare(lines[0]).starts_with("# timecode format v2")) return std::nullopt;
    std::vector<double> times;
    for (size_t i = 1; i < lines.size(); i++) {
        if (lines[i].empty() || lines[i].starts_with("#")) continue;
        const std::optional<double> value = py::to_float(lines[i]);
        if (!value) return std::nullopt;
        times.push_back(*value);
    }
    return times;
}

std::optional<int64_t> frame_at(const FrameGrid &grid, double time_ms) {
    const int64_t k = grid.frame_of(time_ms);
    const double whole_ms = static_cast<double>(py::round_half_even(time_ms));
    if (grid.in_range(k) && grid.frame_ms(k) == whole_ms) return k;
    for (const int64_t candidate : {k, k - 1}) {
        if (!grid.in_range(candidate)) continue;
        const double frame_time = grid.frame_ms(candidate);
        // a frame time finer than a millisecond: the subtitle time is that time cut or rounded
        if (frame_time != std::floor(frame_time) &&
            (whole_ms == std::floor(frame_time) || whole_ms == std::floor(frame_time + 0.5)))
            return candidate;
    }
    return std::nullopt;
}

// ---- FrameShift ----

double FrameShift::shifted_ms(double time_ms, double flat_delay_ms) const {
    const auto covers = [&](int64_t k) { return !source_end || k < *source_end; };
    if (const std::optional<int64_t> k = frame_at(*source, time_ms); k && covers(*k)) {
        const int64_t dest = *k + frames;
        if (target->in_range(dest)) return target->frame_ms(dest);
    }
    if (per_frame) {
        // A time inside the video, between two source frames: moved by the
        // delay of the frame it shows from, so it shows from the paired frame.
        const int64_t k = source->frame_of(time_ms);
        const int64_t dest = k + frames;
        if (k >= 1 && source->in_range(k) && covers(k) && target->in_range(dest - 1) && target->in_range(dest)) {
            const double moved = time_ms + target->frame_ms(dest) - source->frame_ms(k);
            // Neighbouring frames' delays differ by up to 1 ms here, which
            // can put a time just after the frame before onto it: then the
            // frame's own start.
            if (target->frame_of(moved) != dest) return target->frame_ms(dest);
            return moved;
        }
    }
    return time_ms + flat_delay_ms;
}

std::string FrameShift::coverage() const {
    const std::optional<int64_t> total = source->num_frames();
    if (per_frame) return "verified file-wide; clocks creep, every time mapped frame by frame";
    if (!source_end || (total && *source_end >= *total)) return "verified file-wide";
    return std::format("verified for source frames 0-{}{}; later times take the flat delay", *source_end - 1,
                       total ? std::format(" of {}", *total) : "");
}

// ---- a timeline's own faults ----

TimelineCheck check_timeline(const FrameTable &table) {
    const std::vector<double> &times = table.times_ms();
    std::map<int64_t, int64_t> counts;
    const size_t periods = times.size() - 1;
    for (size_t i = 0; i < periods; i++) counts[py::round_half_even(times[i + 1] - times[i])]++;
    const int64_t floor_count =
        std::max<int64_t>(1, static_cast<int64_t>(static_cast<double>(periods) * kRegularShare));
    std::optional<int64_t> longest;
    for (const auto &[period, count] : counts)
        if (count >= floor_count && (!longest || period > *longest)) longest = period;
    TimelineCheck check;
    check.first_frame_ms = times[0];
    check.regular_max_ms = longest ? static_cast<double>(*longest) : table.nominal_frame_ms();
    const double threshold = check.regular_max_ms * kGapFactor;
    for (size_t i = 0; i < periods; i++)
        if (times[i + 1] - times[i] > threshold)
            check.gaps.push_back({static_cast<int64_t>(i + 1), times[i], times[i + 1]});
    return check;
}

std::string format_clock(double ms) {
    const int64_t total = static_cast<int64_t>(ms);
    const auto divmod = [](int64_t a, int64_t b) {
        const int64_t q = static_cast<int64_t>(floor_div(a, b));
        return std::pair(q, a - q * b);
    };
    const auto [h, after_h] = divmod(total, 3'600'000);
    const auto [m, after_m] = divmod(after_h, 60'000);
    const auto [s, msec] = divmod(after_m, 1000);
    return std::format("{}:{:02d}:{:02d}.{:03d}", h, m, s, msec);
}

std::vector<FrameGridNote> timeline_notes(const FrameTable &table, const FrameClock *clock) {
    std::vector<FrameGridNote> notes;
    const TimelineCheck timeline = check_timeline(table);
    if (timeline.first_frame_ms > 0)
        notes.push_back(
            {false, std::format("Source 1 first video frame is at {:.0f} ms (not 0) - real timestamps account for it",
                                timeline.first_frame_ms)});
    for (const TimelineGap &gap : timeline.gaps)
        notes.push_back(
            {true, std::format("Source 1 video timeline jumps {:.0f} ms at {} (frame {}; regular frame period <= "
                               "{:.0f} ms) - a hole in the "
                               "stream; check subtitles around it",
                               gap.jump_ms(), format_clock(gap.before_ms), gap.frame, timeline.regular_max_ms)});
    if (!clock) {
        notes.push_back({false, "Source 1 has no CFR frame formula (MPEG-2/interlaced/VFR); single-source job - "
                                "rounding uses its real frame timestamps"});
        return notes;
    }
    // the formula against the real times it used to stand in for
    const std::vector<double> &times = table.times_ms();
    int64_t mismatches = 0, first = -1;
    for (size_t n = 0; n < times.size(); n++)
        if (std::fabs(times[n] - static_cast<double>(clock->frame_ms_whole(static_cast<int64_t>(n)))) >= 0.5) {
            if (first < 0) first = static_cast<int64_t>(n);
            mismatches++;
        }
    if (mismatches == 0)
        notes.push_back(
            {false,
             std::format("{} matches the real timestamps on all {} frames - output identical to formula rounding",
                         clock->label(), table.size())});
    else
        notes.push_back({true, std::format("{} disagrees with the real timestamps on {} of {} frames (first: frame {} "
                                           "real {:.0f} ms vs formula {} ms) - "
                                           "real timestamps used for rounding",
                                           clock->label(), mismatches, table.size(), first,
                                           times[static_cast<size_t>(first)], clock->frame_ms_whole(first))});
    return notes;
}

// ---- two timelines at a frame offset ----

namespace {

// How many of the leading differences stay within what whole milliseconds allow.
size_t agreeing_prefix(const std::vector<double> &diffs) {
    double low = diffs[0], high = diffs[0];
    for (size_t i = 0; i < diffs.size(); i++) {
        low = std::min(low, diffs[i]);
        high = std::max(high, diffs[i]);
        if (high - low > kMsSpread) return i;
    }
    return diffs.size();
}

// Paired times that drift only because one file was stamped with a slightly
// different clock (exactly 23.976 for a 24000/1001 stream, say): both declare
// the same rate, no step between neighbours beyond whole milliseconds (a
// missing or doubled frame jumps a whole frame), and the whole drift under
// half a frame, so pairing by number and by time pick the same picture.
bool clock_creep(const std::vector<double> &diffs, const MatchDetails &details, const FrameTable &target) {
    if (!details.source_fps || !details.target_fps || *details.source_fps != *details.target_fps) return false;
    for (size_t i = 0; i + 1 < diffs.size(); i++)
        if (std::fabs(diffs[i + 1] - diffs[i]) > kMsSpread) return false;
    const auto [least, most] = std::minmax_element(diffs.begin(), diffs.end());
    return *most - *least < target.frame_duration_ms() / 2;
}

} // namespace

std::optional<MatchedFrames> matched_frame_range(const FrameTable &source, const FrameTable &target,
                                                 const MatchDetails &details, bool allow_tail, bool allow_creep,
                                                 std::vector<std::string> &log) {
    if (details.reason != "sliding-matched") return std::nullopt;
    if (!details.index_consensus_frames) {
        log.push_back("[FrameGrid] Frame match has no frame-index offset - no exact snap");
        return std::nullopt;
    }
    const int64_t r = *details.index_consensus_frames + details.pts_delta_frames;
    const int64_t lo = std::max<int64_t>(0, -r);
    int64_t hi = std::min(source.size(), target.size() - r);
    if (hi - lo < 2) {
        log.push_back(std::format("[FrameGrid] Offset {:+d} frames leaves no overlap - no exact snap", r));
        return std::nullopt;
    }
    std::vector<double> diffs;
    diffs.reserve(static_cast<size_t>(hi - lo));
    for (int64_t k = lo; k < hi; k++)
        diffs.push_back(target.times_ms()[static_cast<size_t>(k + r)] - source.times_ms()[static_cast<size_t>(k)]);
    const auto spread = [&] {
        const auto [least, most] = std::minmax_element(diffs.begin(), diffs.end());
        return *most - *least;
    };
    size_t agree = agreeing_prefix(diffs);
    double creep_ms = 0.0;
    if (agree < diffs.size() && allow_creep && clock_creep(diffs, details, target)) {
        creep_ms = spread();
        log.push_back(std::format("[FrameGrid] Paired frames at {:+d} frames creep {:.1f} ms over the file, smoothly "
                                  "(never more than whole-ms storage from "
                                  "one frame to the next, both declared at the same rate): the same pictures on a "
                                  "slightly different clock - mapped frame "
                                  "by frame",
                                  r, creep_ms));
        agree = diffs.size();
    }
    if (agree < diffs.size()) {
        const int64_t brk = lo + static_cast<int64_t>(agree);
        if (!allow_tail || !details.compared_source_end || brk < *details.compared_source_end) {
            log.push_back(std::format("[FrameGrid] Paired frames drift {:.1f} ms over the file at {:+d} frames (hole "
                                      "or different frame rate) - no exact snap",
                                      spread(), r));
            return std::nullopt;
        }
        log.push_back(
            std::format("[FrameGrid] Paired frames at {:+d} frames agree up to source frame {} of {}, after every "
                        "compared picture (last {}); "
                        "source frame {} breaks the pairing by {:+.1f} ms - exact snap before it, flat delay from it",
                        r, brk, source.size(), *details.compared_source_end - 1, brk, diffs[agree] - diffs[0]));
        diffs.resize(agree);
        hi = brk;
    }
    if (details.video_offset_ms) {
        const auto [least, most] = std::minmax_element(diffs.begin(), diffs.end());
        const double paired = (*most + *least) / 2;
        if (std::fabs(paired - *details.video_offset_ms) >= target.frame_duration_ms() / 2) {
            log.push_back(std::format(
                "[FrameGrid] Frame offset {:+d} ({:+.1f} ms) disagrees with the matched {:+.1f} ms - no exact snap", r,
                paired, *details.video_offset_ms));
            return std::nullopt;
        }
    }
    return MatchedFrames{r, hi, creep_ms};
}

} // namespace vsg::subtitles
