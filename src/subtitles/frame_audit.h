// The frame audit: after a track's lines have been moved, would storing
// their times in centiseconds put any line on another frame of the video?
// It changes nothing; it counts, lists the lines that would move, and says
// what the frame-keeping rounding (surgical_rounding.h) will do about them.
//
// Port of the Python app's
//   python/vsg_core/subtitles/frame_utils/frame_audit.py
//   (run_frame_audit, write_audit_report, and the summary the sync step logs
//   after it: sync_dispatcher.py and video_verified/plugin.py, the same lines
//   in both)

#ifndef VSG_SUBTITLES_FRAME_AUDIT_H
#define VSG_SUBTITLES_FRAME_AUDIT_H

#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

#include "base/error.h"
#include "subtitles/data.h"
#include "subtitles/frame_grid.h"
#include "subtitles/surgical_rounding.h"

namespace vsg::subtitles {

// One line whose start or end would land on another frame.
struct FrameAuditIssue {
    int64_t line_index = 0;
    std::string text_preview;      // the first 40 characters of the line's text
    std::string timestamp_display; // its start as "00:01:47.12"

    double exact_start_ms = 0;
    int64_t rounded_start_ms = 0;   // after rounding to centiseconds
    int64_t target_start_frame = 0; // the frame the exact time is on
    int64_t actual_start_frame = 0; // the frame the rounded time is on
    int64_t start_drift = 0;        // the second less the first: below 0 early, above 0 late
    int64_t start_fix_needed_ms = 0;

    double exact_end_ms = 0;
    int64_t rounded_end_ms = 0;
    int64_t target_end_frame = 0;
    int64_t actual_end_frame = 0;
    int64_t end_drift = 0;
    int64_t end_fix_needed_ms = 0;

    double original_duration_ms = 0;
    int64_t rounded_duration_ms = 0;
    int64_t duration_delta_ms = 0;

    // "BOTH_DRIFT", "START_EARLY", "START_LATE", "END_EARLY", "END_LATE" or "OK"
    std::string issue_type() const;
};

struct FrameAudit {
    std::string job_name;
    double fps = 0; // 1000 / the grid's frame length: for display only
    std::string grid_label;
    double frame_duration_ms = 0;
    std::string rounding_mode;
    double offset_applied_ms = 0;
    int64_t total_events = 0;
    std::tm audit_time{}; // when the audit ran, local time
    // The track came from OCR (it carries OCR's record): the final audit then
    // reports the small length changes of such tracks without counting them.
    bool ocr_origin = false;
    // The grid the audit judged frames against; the report uses it again. It
    // is the caller's: it must outlive this result when a report is written.
    const FrameGrid *grid = nullptr;
    int64_t audited_events = 0; // the lines that are no comments: what the shares are of

    int64_t start_ok = 0, start_early = 0, start_late = 0;
    int64_t end_ok = 0, end_early = 0, end_late = 0;
    int64_t span_ok = 0, span_changed = 0;
    int64_t duration_unchanged = 0;
    int64_t duration_delta_10ms = 0;
    // 10 ms or less only from storing an exact frame time in centiseconds;
    // start, end and span stay on their frames. Not an issue.
    int64_t duration_delta_frame_time = 0;
    int64_t duration_delta_20ms = 0;
    int64_t duration_delta_large = 0;

    std::vector<FrameAuditIssue> issues;

    // how many starts each rounding mode would put on another frame
    int64_t floor_issues = 0, round_issues = 0, ceil_issues = 0;

    // what the frame-keeping rounding would change (worked out when there are issues)
    int64_t predicted_corrections = 0;
    int64_t predicted_correction_events = 0;

    // what it did change, once the file was written
    int64_t corrected_timing_points = 0;
    int64_t corrected_events = 0;
    int64_t coordinated_ends = 0;
    bool correction_applied = false;

    bool has_issues() const { return !issues.empty(); }
    void apply_correction_stats(const SurgicalStats &stats);
};

// Audits every line that is no comment. rounding_mode is the one the file
// will be written with ("floor", "round", "ceil"; anything else is floor).
// `log` gets the audit's own lines; `when` is the time put on the report
// (the present when left out).
FrameAudit run_frame_audit(const Data &data, const FrameGrid &grid, const std::string &rounding_mode, double offset_ms,
                           const std::string &job_name, std::vector<std::string> *log = nullptr,
                           const std::tm *when = nullptr);

// The report as text, and the name of its file:
// "<job name, every character that is no letter, number, '.', '_' or '-' made '_'>_<date>_<time>_frame_audit.txt".
std::string frame_audit_report(const FrameAudit &audit);
std::string frame_audit_report_name(const FrameAudit &audit);

// Writes the report into `folder` (made when it is not there) and gives the
// file's path. Fails with SubtitleWriteFailed.
Result<std::string> write_frame_audit_report(const FrameAudit &audit, const std::string &folder,
                                             std::vector<std::string> *log = nullptr);

// The lines the sync step logs after an audit: how many starts and ends stay
// on their frames, and when some do not, how many lines, the rounding mode
// with the fewest and what the frame-keeping rounding will correct.
std::vector<std::string> frame_audit_summary(const FrameAudit &audit);

} // namespace vsg::subtitles

#endif
