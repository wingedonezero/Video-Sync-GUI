#include "subtitles/frame_audit.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>

#include "base/pytext.h"

namespace vsg::subtitles {

namespace {

// A time rounded to centiseconds, in ms.
int64_t round_to_centisecond(double ms, const std::string &mode) {
    const double value = ms / 10.0;
    if (mode == "ceil") return static_cast<int64_t>(std::ceil(value)) * 10;
    if (mode == "round") return py::round_half_even(value) * 10;
    return static_cast<int64_t>(std::floor(value)) * 10;
}

bool on_centisecond(double t) {
    return t == std::floor(t / 10) * 10;
}

// Every one of the two times that is not a whole centisecond sits exactly on
// a frame's time (and at least one is such a time). The frame snap puts a
// time on Source 1's exact frame time; centisecond storage then makes the
// line a few ms shorter or longer without moving it off its frames.
bool off_centisecond_on_frames(const FrameGrid &grid, double start, double end) {
    bool any = false;
    for (const double t : {start, end}) {
        if (on_centisecond(t)) continue;
        any = true;
        if (!frame_at(grid, t)) return false;
    }
    return any;
}

// What the frame-keeping rounding adds to the plain round-down, in ms.
int64_t minimal_fix(double exact_ms, const FrameGrid &grid) {
    const int64_t floor_cs = static_cast<int64_t>(std::floor(exact_ms / 10)) * 10;
    return surgical_round_single(exact_ms, grid).centisecond_ms - floor_cs;
}

// Python's // and % (towards minus infinity, a remainder never below 0)
int64_t floor_div(int64_t a, int64_t b) {
    return a / b - ((a % b != 0 && (a < 0) != (b < 0)) ? 1 : 0);
}
int64_t floor_mod(int64_t a, int64_t b) {
    return a - floor_div(a, b) * b;
}

// HH:MM:SS.cc
std::string format_timestamp(double ms) {
    const int64_t total_cs = static_cast<int64_t>(ms / 10);
    const int64_t cs = floor_mod(total_cs, 100);
    const int64_t total_seconds = floor_div(total_cs, 100);
    const int64_t seconds = floor_mod(total_seconds, 60);
    const int64_t total_minutes = floor_div(total_seconds, 60);
    const int64_t minutes = floor_mod(total_minutes, 60);
    const int64_t hours = floor_div(total_minutes, 60);
    return std::format("{:02d}:{:02d}:{:02d}.{:02d}", hours, minutes, seconds, cs);
}

std::string utf8_of(std::u32string_view text) {
    std::string out;
    for (const char32_t c : text) {
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

void replace_all(std::string &text, std::string_view what, std::string_view with) {
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + with.size()))
        text.replace(at, what.size(), with);
}

// The rounding mode that puts the fewest starts on another frame; of equals, floor before round before ceil.
const char *best_mode(const FrameAudit &audit) {
    const std::pair<const char *, int64_t> modes[] = {
        {"floor", audit.floor_issues}, {"round", audit.round_issues}, {"ceil", audit.ceil_issues}};
    const auto *best = &modes[0];
    for (const auto &mode : modes)
        if (mode.second < best->second) best = &mode;
    return best->first;
}

std::string time_text(const std::tm &when, const char *format) {
    char text[64] = {};
    std::strftime(text, sizeof text, format, &when);
    return text;
}

} // namespace

std::string FrameAuditIssue::issue_type() const {
    if (start_drift != 0 && end_drift != 0) return "BOTH_DRIFT";
    if (start_drift < 0) return "START_EARLY";
    if (start_drift > 0) return "START_LATE";
    if (end_drift < 0) return "END_EARLY";
    if (end_drift > 0) return "END_LATE";
    return "OK";
}

void FrameAudit::apply_correction_stats(const SurgicalStats &stats) {
    corrected_timing_points = stats.points_different_from_floor;
    corrected_events = stats.events_with_adjustments;
    coordinated_ends = stats.ends_coordinated;
    correction_applied = true;
}

FrameAudit run_frame_audit(const Data &data, const FrameGrid &grid, const std::string &rounding_mode, double offset_ms,
                           const std::string &job_name, std::vector<std::string> *log, const std::tm *when) {
    const auto say = [log](std::string line) {
        if (log) log->push_back(std::move(line));
    };
    FrameAudit result;
    result.job_name = job_name;
    result.frame_duration_ms = grid.frame_duration_ms();
    result.fps = 1000.0 / result.frame_duration_ms;
    result.grid_label = grid.label();
    result.rounding_mode = rounding_mode;
    result.offset_applied_ms = offset_ms;
    result.total_events = static_cast<int64_t>(data.events.size());
    result.ocr_origin = data.ocr_metadata.has_value();
    if (when) {
        result.audit_time = *when;
    } else {
        const std::time_t now = std::time(nullptr);
        ::localtime_r(&now, &result.audit_time);
    }
    result.grid = &grid;

    say(std::format("[FrameAudit] Starting audit: {} events", data.events.size()));
    say(std::format("[FrameAudit] FPS: {:.3f}, Frame duration: {:.3f}ms", result.fps, result.frame_duration_ms));
    say(std::format("[FrameAudit] Frame grid: {}", result.grid_label));
    say(std::format("[FrameAudit] Rounding mode: {}", rounding_mode));

    for (size_t idx = 0; idx < data.events.size(); idx++) {
        const Event &event = data.events[idx];
        if (event.is_comment) continue;
        result.audited_events++;

        const double exact_start = event.start_ms;
        const double exact_end = event.end_ms;
        // the frames the times are on now
        const int64_t target_start_frame = grid.frame_of(exact_start);
        const int64_t target_end_frame = grid.frame_of(exact_end);
        const int64_t target_span = target_end_frame - target_start_frame;
        // what rounding makes of them, and the frames those are on
        const int64_t rounded_start = round_to_centisecond(exact_start, rounding_mode);
        const int64_t rounded_end = round_to_centisecond(exact_end, rounding_mode);
        const int64_t actual_start_frame = grid.frame_of(static_cast<double>(rounded_start));
        const int64_t actual_end_frame = grid.frame_of(static_cast<double>(rounded_end));
        const int64_t actual_span = actual_end_frame - actual_start_frame;
        const int64_t start_drift = actual_start_frame - target_start_frame;
        const int64_t end_drift = actual_end_frame - target_end_frame;

        const double original_duration = exact_end - exact_start;
        const int64_t rounded_duration = rounded_end - rounded_start;
        // (the exact length cut to whole ms, towards 0)
        const int64_t duration_delta = rounded_duration - static_cast<int64_t>(original_duration);

        (start_drift == 0 ? result.start_ok : start_drift < 0 ? result.start_early : result.start_late)++;
        (end_drift == 0 ? result.end_ok : end_drift < 0 ? result.end_early : result.end_late)++;
        (actual_span == target_span ? result.span_ok : result.span_changed)++;

        const int64_t delta = duration_delta < 0 ? -duration_delta : duration_delta;
        if (duration_delta == 0)
            result.duration_unchanged++;
        else if (delta <= 10 && start_drift == 0 && end_drift == 0 && actual_span == target_span &&
                 off_centisecond_on_frames(grid, exact_start, exact_end))
            result.duration_delta_frame_time++;
        else if (delta <= 10)
            result.duration_delta_10ms++;
        else if (delta <= 20)
            result.duration_delta_20ms++;
        else
            result.duration_delta_large++;

        // what each rounding mode would do to the start
        for (const auto &[mode, counter] : {std::pair<const char *, int64_t *>{"floor", &result.floor_issues},
                                            {"round", &result.round_issues},
                                            {"ceil", &result.ceil_issues}})
            if (grid.frame_of(static_cast<double>(round_to_centisecond(exact_start, mode))) != target_start_frame)
                (*counter)++;

        if (start_drift != 0 || end_drift != 0) {
            // the first 40 characters, with "..." when there are more; line breaks as spaces
            const std::u32string characters = py::code_points(event.text);
            std::string preview =
                characters.size() > 40 ? utf8_of(std::u32string_view(characters).substr(0, 40)) + "..." : event.text;
            replace_all(preview, "\n", " ");
            replace_all(preview, "\\N", " ");
            FrameAuditIssue issue;
            issue.line_index = static_cast<int64_t>(idx);
            issue.text_preview = std::move(preview);
            issue.timestamp_display = format_timestamp(exact_start);
            issue.exact_start_ms = exact_start;
            issue.rounded_start_ms = rounded_start;
            issue.target_start_frame = target_start_frame;
            issue.actual_start_frame = actual_start_frame;
            issue.start_drift = start_drift;
            issue.start_fix_needed_ms = minimal_fix(exact_start, grid);
            issue.exact_end_ms = exact_end;
            issue.rounded_end_ms = rounded_end;
            issue.target_end_frame = target_end_frame;
            issue.actual_end_frame = actual_end_frame;
            issue.end_drift = end_drift;
            issue.end_fix_needed_ms = minimal_fix(exact_end, grid);
            issue.original_duration_ms = original_duration;
            issue.rounded_duration_ms = rounded_duration;
            issue.duration_delta_ms = duration_delta;
            result.issues.push_back(std::move(issue));
        }
    }

    // what the frame-keeping rounding would change, when there is anything to change
    if (result.has_issues()) {
        const SurgicalBatch batch = surgical_round_batch(data.events, grid);
        result.predicted_corrections = batch.stats.points_different_from_floor;
        result.predicted_correction_events = batch.stats.events_with_adjustments;
    }
    say(std::format("[FrameAudit] Audit complete: {} issues found", result.issues.size()));
    return result;
}

std::string frame_audit_report_name(const FrameAudit &audit) {
    std::u32string safe;
    for (const char32_t c : py::code_points(audit.job_name))
        safe += py::is_alnum(c) || c == U'.' || c == U'_' || c == U'-' ? c : U'_';
    return std::format("{}_{}_frame_audit.txt", utf8_of(safe), time_text(audit.audit_time, "%Y%m%d_%H%M%S"));
}

std::string frame_audit_report(const FrameAudit &result) {
    std::vector<std::string> lines;
    const std::string rule(70, '=');
    lines.push_back(rule);
    lines.push_back("FRAME ALIGNMENT AUDIT REPORT");
    lines.push_back(rule);
    lines.push_back("");
    lines.push_back(std::format("Job: {}", result.job_name));
    lines.push_back(std::format("Audit time: {}", time_text(result.audit_time, "%Y-%m-%d %H:%M:%S")));
    lines.push_back(std::format("Sync offset applied: {:+.3f}ms", result.offset_applied_ms));
    lines.push_back(std::format("Target FPS: {:.3f} (frame duration: {:.3f}ms)", result.fps, result.frame_duration_ms));
    lines.push_back(std::format("Frame grid: {}", result.grid_label));
    lines.push_back(std::format("Rounding mode: {}", result.rounding_mode));
    const int64_t comments = result.total_events - result.audited_events;
    if (comments > 0)
        lines.push_back(std::format("Total events: {} ({} timed, {} comment line(s) excluded)", result.total_events,
                                    result.audited_events, comments));
    else
        lines.push_back(std::format("Total events: {}", result.total_events));
    lines.push_back("");

    lines.push_back(rule);
    lines.push_back("SUMMARY");
    lines.push_back(rule);
    lines.push_back("");
    // the shares are of the lines that were audited: comments are not among them
    const int64_t total = result.audited_events;
    if (total > 0) {
        const auto row = [&](const char *label, int64_t count, const char *after = "") {
            lines.push_back(std::format("  {}{:4d} ({:.1f}%){}", label, count,
                                        static_cast<double>(100 * count) / static_cast<double>(total), after));
        };
        lines.push_back("Start times:");
        row("Correct frame:     ", result.start_ok);
        row("1+ frame early:    ", result.start_early);
        row("1+ frame late:     ", result.start_late);
        lines.push_back("");
        lines.push_back("End times:");
        row("Correct frame:     ", result.end_ok);
        row("1+ frame early:    ", result.end_early);
        row("1+ frame late:     ", result.end_late);
        lines.push_back("");
        lines.push_back("Frame span:");
        row("Correct span:      ", result.span_ok);
        row("Span changed:      ", result.span_changed);
        lines.push_back("");
        lines.push_back("Duration delta:");
        row("Unchanged (0ms):   ", result.duration_unchanged);
        row("+/-10ms:           ", result.duration_delta_10ms);
        row("On frame times:    ", result.duration_delta_frame_time,
            "  (exact frame snap; centisecond storage, frames unchanged)");
        row("+/-20ms:           ", result.duration_delta_20ms);
        row(">+/-20ms:          ", result.duration_delta_large);
        lines.push_back("");

        lines.push_back("Rounding mode comparison (start time issues):");
        lines.push_back(std::format("  Floor:             {:4d} issues", result.floor_issues));
        lines.push_back(std::format("  Round:             {:4d} issues", result.round_issues));
        lines.push_back(std::format("  Ceil:              {:4d} issues", result.ceil_issues));
        lines.push_back(std::format("  Suggested mode:    {} (fewest issues)", best_mode(result)));
        lines.push_back("");

        if (result.correction_applied) {
            lines.push_back("Surgical frame-aware rounding (APPLIED at save):");
            lines.push_back(std::format("  Timing points corrected: {}", result.corrected_timing_points));
            lines.push_back(std::format("  Events with corrections: {}", result.corrected_events));
            if (result.coordinated_ends > 0)
                lines.push_back(std::format("  Coordinated end times:   {}", result.coordinated_ends));
            lines.push_back("  Result: All frame drift issues resolved");
            lines.push_back("");
        } else if (result.predicted_corrections > 0) {
            lines.push_back("Surgical frame-aware rounding (PREDICTED):");
            lines.push_back(std::format("  Would correct: {} timing points", result.predicted_corrections));
            lines.push_back(std::format("  Would affect:  {} events", result.predicted_correction_events));
            lines.push_back("");
        }
    }

    if (!result.issues.empty() && result.grid) {
        lines.push_back(rule);
        lines.push_back(std::format("ISSUES ({} events with frame drift)", result.issues.size()));
        lines.push_back(rule);
        lines.push_back("");
        // by kind, then by line
        std::vector<const FrameAuditIssue *> sorted;
        for (const FrameAuditIssue &issue : result.issues) sorted.push_back(&issue);
        std::stable_sort(sorted.begin(), sorted.end(), [](const FrameAuditIssue *a, const FrameAuditIssue *b) {
            const std::string ta = a->issue_type(), tb = b->issue_type();
            return ta != tb ? ta < tb : a->line_index < b->line_index;
        });
        for (const FrameAuditIssue *issue : sorted) {
            lines.push_back(
                std::format("[{}] Line {} @ {}", issue->issue_type(), issue->line_index, issue->timestamp_display));
            lines.push_back(std::format("  Text: \"{}\"", issue->text_preview));
            // what the frame-keeping rounding makes of this line, on the grid the audit used
            const SurgicalEvent surgical =
                surgical_round_event(issue->exact_start_ms, issue->exact_end_ms, *result.grid);
            if (issue->start_drift != 0) {
                lines.push_back(std::format("  Start: {:.2f}ms -> {}ms (frame {} -> {}) {} FRAME {}",
                                            issue->exact_start_ms, issue->rounded_start_ms, issue->target_start_frame,
                                            issue->actual_start_frame, std::abs(issue->start_drift),
                                            issue->start_drift < 0 ? "EARLY" : "LATE"));
                lines.push_back(std::format("  Would need: {:+d}ms to fix start", issue->start_fix_needed_ms));
                lines.push_back(std::format("  Fix: floor({}ms) -> surgical({}ms) [{}]", issue->rounded_start_ms,
                                            surgical.start.centisecond_ms, surgical.start.method));
            } else {
                lines.push_back(std::format("  Start OK: frame {}", issue->target_start_frame));
            }
            if (issue->end_drift != 0) {
                lines.push_back(std::format("  End: {:.2f}ms -> {}ms (frame {} -> {}) {} FRAME {}", issue->exact_end_ms,
                                            issue->rounded_end_ms, issue->target_end_frame, issue->actual_end_frame,
                                            std::abs(issue->end_drift), issue->end_drift < 0 ? "EARLY" : "LATE"));
                lines.push_back(std::format("  Would need: {:+d}ms to fix end", issue->end_fix_needed_ms));
                lines.push_back(std::format("  Fix: floor({}ms) -> surgical({}ms) [{}]", issue->rounded_end_ms,
                                            surgical.end.centisecond_ms, surgical.end.method));
            } else if (surgical.end.method == "coordinated_ceil") {
                // the end was fine rounded down, and is rounded up with the start all the same
                lines.push_back(std::format("  End OK: frame {} (coordinated: {}ms to preserve duration)",
                                            issue->target_end_frame, surgical.end.centisecond_ms));
            } else {
                lines.push_back(std::format("  End OK: frame {}", issue->target_end_frame));
            }
            if (issue->duration_delta_ms != 0)
                lines.push_back(std::format("  Duration: {:.1f}ms -> {}ms ({:+d}ms)", issue->original_duration_ms,
                                            issue->rounded_duration_ms, issue->duration_delta_ms));
            lines.push_back("");
        }
    } else {
        lines.push_back(rule);
        lines.push_back("NO ISSUES DETECTED");
        lines.push_back(rule);
        lines.push_back("");
        lines.push_back("All subtitle events will land on their correct frames after rounding.");
        lines.push_back("");
    }
    lines.push_back(rule);
    lines.push_back("END OF REPORT");
    lines.push_back(rule);

    std::string text;
    for (size_t i = 0; i < lines.size(); i++) text += (i ? "\n" : "") + lines[i];
    return text;
}

Result<std::string> write_frame_audit_report(const FrameAudit &audit, const std::string &folder,
                                             std::vector<std::string> *log) {
    std::error_code failed;
    std::filesystem::create_directories(folder, failed);
    const std::string path = py::path_join(folder, frame_audit_report_name(audit));
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << frame_audit_report(audit);
    out.close();
    if (failed || !out)
        return fail(Msg::SubtitleWriteFailed, std::format("the frame audit report cannot be written to {}", path));
    if (log) log->push_back(std::format("[FrameAudit] Report written to: {}", path));
    return path;
}

std::vector<std::string> frame_audit_summary(const FrameAudit &result) {
    std::vector<std::string> lines;
    const int64_t total = result.audited_events;
    if (total <= 0) return lines;
    const auto share = [total](int64_t count) { return static_cast<double>(100 * count) / static_cast<double>(total); };
    lines.push_back(
        std::format("[FrameAudit] Start times OK: {}/{} ({:.1f}%)", result.start_ok, total, share(result.start_ok)));
    lines.push_back(
        std::format("[FrameAudit] End times OK: {}/{} ({:.1f}%)", result.end_ok, total, share(result.end_ok)));
    if (result.has_issues()) {
        lines.push_back(std::format("[FrameAudit] Issues found: {} events with frame drift", result.issues.size()));
        lines.push_back(std::format("[FrameAudit] Suggested rounding mode: {}", best_mode(result)));
        if (result.predicted_corrections > 0)
            lines.push_back(std::format("[FrameAudit] Surgical rounding will correct: {} timing points ({} events)",
                                        result.predicted_corrections, result.predicted_correction_events));
    } else {
        lines.push_back("[FrameAudit] No frame drift issues detected");
    }
    return lines;
}

} // namespace vsg::subtitles
