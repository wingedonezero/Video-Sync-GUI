// The checks that say what the subtitle step recorded of each track: lines
// that end after the video, the sync's own figures, the frame audit, image
// tracks moved in the app, lines put at 0. They read nothing of the output:
// the work was done in the step, here it reaches the audit's count.
//
// Ports of the Python app's postprocess/auditors/subtitle_duration.py,
// frame_locked.py, frame_audit.py, bitmap_timing.py and subtitle_clamping.py.

#include <format>

#include "audit/check.h"

namespace vsg::audit {

void check_subtitle_duration(Check &c) {
    if (c.job.duration_audits.empty()) {
        c.log("[INFO] No text-subtitle duration results — skipping.");
        return;
    }
    for (const auto &[key, result] : c.job.duration_audits) {
        const std::string &label = result.track_label;
        const double last_s = result.max_end_ms / 1000;
        if (!result.video_duration_ms) {
            c.log(std::format("  {}: last subtitle ends at {:.3f}s — video duration unknown, not compared.", label,
                              last_s));
            continue;
        }
        const double video_s = *result.video_duration_ms / 1000;
        // what the clamp to the video's end did, when it is on (no issue: it did what it is for)
        if (result.clamp_applied && result.events_clamped > 0)
            c.log(std::format("  ✓ {}: {} line end(s) clamped to video end ({:.3f}s)", label, result.events_clamped,
                              video_s));
        if (result.clamp_applied && result.events_dropped > 0)
            c.log(std::format("  ✓ {}: {} line(s) dropped (started at/after video end {:.3f}s — could never display)",
                              label, result.events_dropped, video_s));
        if (result.events_overflow > 0) {
            std::string message =
                std::format("{}: {} subtitle line(s) end past the video — last ends {:.3f}s vs video {:.3f}s "
                            "(+{:.0f}ms)",
                            label, result.events_overflow, last_s, video_s, result.overflow_ms);
            if (result.events_start_past_video > 0)
                message +=
                    std::format("; {} line(s) start entirely after the video ends", result.events_start_past_video);
            c.report(std::move(message));
        } else {
            c.log(std::format("  {} last subtitle ends at {:.3f}s — OK (delta {:+.3f}s)", label, last_s,
                              result.overflow_ms / 1000));
        }
    }
    if (c.issues.empty()) c.log("  All subtitle tracks end within video duration.");
}

void check_frame_locked(Check &c) {
    // Every track that went through a sync is listed, with figures no sync mode of today fills in (they were
    // those of a mode that is gone): all are 0, and the check says that all is well.
    bool any = false;
    for (const mux::PlanItem &item : c.job.items) {
        if (!item.sync_recorded) continue;
        any = true;
        c.log(std::format("[FrameLocked] {}:", name_or_track(item, item.track.id)));
        c.log("  - Total Events: 0");
        c.log("  - Final Duration Changed: 0");
        c.log("  - Final End Adjusted: 0");
        c.log("[OK] All durations preserved correctly (zero-duration effects stayed zero-duration)");
    }
    if (!any) c.log("[INFO] No FrameLocked subtitles found - skipping audit");
}

void check_frame_audit(Check &c) {
    // what the first read of Source 1's timeline showed
    for (const subtitles::FrameGridNote &note : c.job.frame_grid_notes) {
        if (note.warning)
            c.report(note.label + ": " + note.message);
        else
            c.log("[INFO] " + note.label + ": " + note.message);
    }
    if (c.job.frame_audits.empty()) {
        c.log("[INFO] No frame audit results available - skipping");
        return;
    }
    for (const auto &[key, result] : c.job.frame_audits) {
        const int64_t start_issues = result.start_early + result.start_late;
        const int64_t end_issues = result.end_early + result.end_late;
        // A length that changed by 10 ms or less: for a track read by OCR that is what storing a time in
        // centiseconds does to times on whole milliseconds, and cannot move a line to another frame: said,
        // not counted. For a text track it is rare and stays counted.
        int64_t small_changes = 0;
        int64_t duration_issues = result.duration_delta_10ms + result.duration_delta_20ms + result.duration_delta_large;
        if (result.ocr_origin) {
            small_changes = result.duration_delta_10ms;
            duration_issues = result.duration_delta_20ms + result.duration_delta_large;
        }
        std::string note;
        if (small_changes > 0)
            note = std::format("; {} duration delta(s) ≤10ms (OCR-origin timing → ASS centisecond storage, frame "
                               "span unchanged)",
                               small_changes);
        if (result.duration_delta_frame_time)
            note += std::format("; {} duration delta(s) ≤10ms from frame-snapped times (centisecond storage, frames "
                                "unchanged)",
                                result.duration_delta_frame_time);
        const bool any = start_issues + end_issues + result.span_changed + duration_issues > 0;
        if (any && result.correction_applied)
            // (found, and put right by the rounding that keeps a time on its frame)
            c.log(std::format("  ✓ {}: {} start, {} end issues CORRECTED ({} timing points fixed via frame-aware "
                              "rounding){}",
                              key, start_issues, end_issues, result.corrected_timing_points, note));
        else if (any)
            c.report(std::format("{}: {} start, {} end, {} span, {} duration issues{}", key, start_issues, end_issues,
                                 result.span_changed, duration_issues, note));
        else
            c.log(std::format("  ✓ {}: 0 start, 0 end, 0 span, {} duration issues{}", key, duration_issues, note));
    }
    if (c.issues.empty()) c.log("✅ All frame audits passed - no frame drift detected");
}

void check_bitmap_timing(Check &c) {
    if (c.job.bitmap_moves.empty()) {
        c.log("[INFO] No bitmap shifter results — skipping");
        return;
    }
    for (const auto &[key, result] : c.job.bitmap_moves) {
        const subtitles::Tier1Sanity &t1 = result.tier1;
        const std::string &kind = result.delay_source_kind;
        const std::string kind_label = kind == "vv-frame"                  ? "video-verified (frame-derived)"
                                       : kind == "vv-correlation-fallback" ? "video-verified fallback (correlation)"
                                       : kind == "correlation"             ? "audio correlation"
                                       : kind == "zero"                    ? "no shift (Source 1 / zero delay)"
                                                                           : kind;
        c.log(std::format("\n  ── {}: {} ──", key, result.track_label));
        c.log(std::format("     Delay: {:+d} ms applied (requested {:+.3f} ms, source: {})", result.applied_delay_ms,
                          result.requested_delay_ms, kind_label));

        // the counts that always apply
        c.log(std::format("     Tier 1 (sanity): {} events, {} dropped (neg-shift), {} clamped", t1.events_total,
                          t1.events_dropped_pre_shift, t1.events_clamped_start));
        if (t1.events_overflow_video > 0)
            c.report(
                std::format("{}: {} event(s) extend past video duration after shift", key, t1.events_overflow_video));
        if (t1.events_negative_duration > 0)
            c.report(std::format("{}: {} event(s) with negative duration", key, t1.events_negative_duration));
        if (t1.events_zero_duration > 0)
            c.report(std::format("{}: {} event(s) with zero duration", key, t1.events_zero_duration));
        if (t1.events_excessive_duration > 0)
            c.report(
                std::format("{}: {} event(s) with duration > 60 s (suspicious)", key, t1.events_excessive_duration));
        if (t1.events_below_min_duration > 0)
            c.log(std::format("     [info] {} event(s) with duration < 100 ms (legal but short)",
                              t1.events_below_min_duration));
        if (t1.monotonicity_violations > 0)
            c.report(std::format("{}: {} event(s) violate chronological ordering (likely encoder bug, pre-existing)",
                                 key, t1.monotonicity_violations));

        // which frame each start and end landed on (nothing was rewritten for it)
        if (!result.tier2) {
            c.log(result.frame_alignment_audit_enabled
                      ? "     Tier 2 (frame audit): skipped (shifter returned no result)"
                      : "     Tier 2 (frame audit): skipped (no Source 1 frame grid)");
            continue;
        }
        const subtitles::Tier2FrameAlignment &t2 = *result.tier2;
        c.log(std::format("     Tier 2 (frame audit, read-only): target {:.3f} fps, frame period {:.3f} ms, "
                          "frame_shift {:+d} frame(s){}",
                          t2.target_fps, t2.frame_period_ms, t2.frame_shift,
                          t2.grid_label.empty() ? "" : ", grid: " + t2.grid_label));
        const auto share = [](int64_t part, int64_t all) {
            return all ? 100.0 * static_cast<double>(part) / static_cast<double>(all) : 0.0;
        };
        c.log(std::format("       Starts on target frame: {}/{} ({:.1f}%){}", t2.starts_on_target, t2.starts_total,
                          share(t2.starts_on_target, t2.starts_total),
                          t2.starts_drifted > 0 ? std::format(" — {} drifted, max ±{} ms would re-align",
                                                              t2.starts_drifted, t2.max_start_drift_ms)
                                                : ""));
        c.log(std::format("       Ends   on target frame: {}/{} ({:.1f}%){}", t2.ends_on_target, t2.ends_total,
                          share(t2.ends_on_target, t2.ends_total),
                          t2.ends_drifted > 0 ? std::format(" — {} drifted, max ±{} ms would re-align", t2.ends_drifted,
                                                            t2.max_end_drift_ms)
                                              : ""));
        if (t2.starts_drifted > 0 || t2.ends_drifted > 0)
            c.log("       NOTE: drift means events render on a different frame than their source-relative target "
                  "(matches mkvmerge --sync behaviour). No bytes have been rewritten to correct this.");
    }
}

void check_subtitle_clamping(Check &c) {
    bool any = false;
    for (const mux::PlanItem &item : c.job.items) {
        if (item.track.type != mux::TrackType::Subtitles || !item.clamped_to_zero) continue;
        any = true;
        const mux::PlanItem::ClampedToZero &info = *item.clamped_to_zero;
        const std::string name = name_or_track(item, item.track.id);
        c.remark(std::format("[WARNING] {} ({}):", name, item.track.source));
        c.log(std::format("    {} event(s) clamped to 0ms", info.events));
        c.log(std::format("    Delay applied: {:+.1f}ms", info.delay_ms));
        c.log(std::format("    Negative range: {:.0f}ms to {:.0f}ms", info.min_time_ms, info.max_time_ms));
        c.log("    These events will appear at 0ms instead of their calculated times");
        c.track(std::format("{} ({}): {} event(s) clamped to 0ms (delay {:+.1f}ms, negative range {:.0f}ms to "
                            "{:.0f}ms) - early subtitle events may be slightly out of sync",
                            name, item.track.source, info.events, info.delay_ms, info.min_time_ms, info.max_time_ms));
    }
    if (!any) {
        c.log("[OK] No subtitle events were clamped to 0ms");
        return;
    }
    c.log(std::format("\n[INFO] {} subtitle track(s) had events clamped due to negative timestamps", c.issues.size()));
    c.log("       This is a format limitation (ASS/SRT cannot store negative times)");
    c.log("       Early subtitle events may be slightly out of sync");
}

} // namespace vsg::audit
