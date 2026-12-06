// The final audit's check of a stepping correction: every place a stepped
// source was cut at is looked over by what the correction recorded of it
// (was there a silence, did it take the whole cut, was anyone speaking, did
// another track of the source have sound there, what did the pictures say),
// and the corrected tracks in the output itself are read around every seam
// for a jump from one sample to the next that would be heard.
//
// A port of the Python app's
// vsg_core/postprocess/auditors/stepping_correction.py
// (SteppingCorrectionAuditor): its lines, in its order.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>

#include "audit/check.h"
#include "base/crmath.h"
#include "base/npmath.h"
#include "base/pytext.h"

namespace vsg::audit {

namespace {

// An output seam's window read back: the largest step from one sample to the
// next, and the window's level in dB. Nothing when the read failed.
struct Seam {
    double diff = 0;
    double rms_db = -120.0;
};

std::optional<Seam> probe_seam(Check &c, int64_t track_id, double seam_t) {
    const double window_ms = 20.0;
    const double half = (window_ms / 1000.0) / 2.0;
    std::vector<uint8_t> bytes;
    const auto failed = c.metadata.tools().stream(
        "ffmpeg",
        {"-v", "error", "-nostdin", "-ss", py::repr_float(std::max(0.0, seam_t - half)), "-t",
         py::repr_float(window_ms / 1000.0), "-i", c.output, "-map", std::format("0:{}", track_id), "-ac", "1", "-ar",
         "48000", "-f", "f32le", "pipe:1"},
        {}, [&](std::span<const uint8_t> piece) { bytes.insert(bytes.end(), piece.begin(), piece.end()); });
    // (bytes that do not make whole samples: numpy refuses them)
    if (failed || bytes.size() % sizeof(float) != 0) return std::nullopt;
    std::vector<float> pcm(bytes.size() / sizeof(float));
    if (!pcm.empty()) std::memcpy(pcm.data(), bytes.data(), bytes.size());
    if (pcm.size() < 2) return Seam{};
    float largest = 0;
    std::vector<double> squares(pcm.size());
    for (size_t i = 0; i < pcm.size(); ++i) {
        if (i > 0) largest = std::max(largest, std::fabs(pcm[i] - pcm[i - 1]));
        squares[i] = static_cast<double>(pcm[i]) * static_cast<double>(pcm[i]);
    }
    const double rms = std::sqrt(np::mean(squares));
    return Seam{static_cast<double>(largest), rms > 1e-12 ? 20.0 * cr::log10(rms) : -120.0};
}

// _report_frame_refinement: what the pictures said of one place
void report_frame_refinement(Check &c, size_t idx, double at, const SteppingBoundary::FrameRefinement &fr) {
    const std::string head = std::format("Boundary {} at {:.1f}s", idx, at);
    if (fr.mode == "skipped_disabled") return;
    if (fr.mode == "refined") {
        c.log(std::format("    🎬 {}: frame refinement applied", head));
        c.log(std::format("        Audio splice: {:.3f}s → Video splice: {:.3f}s (drift {:+.1f} ms)",
                          fr.audio_src2_time_s, fr.video_src2_time_s.value_or(0.0), fr.frame_drift_ms));
        c.log(std::format("        Anchor pHash scores: before {:.2f}, after {:.2f}", fr.before_score, fr.after_score));
        if (fr.audio_expected_jump_frames && fr.measured_jump_frames)
            c.log(std::format("        Jump confirmed: measured {:+d} frames (audio expected {:+d})",
                              *fr.measured_jump_frames, *fr.audio_expected_jump_frames));
        if (fr.first_after_frame && fr.target_fps)
            c.log(std::format("        First-AFTER frame: {} (@ {:.3f} fps)", *fr.first_after_frame, *fr.target_fps));
        return;
    }
    if (fr.mode == "fallback_outside_silence") {
        c.log(std::format("    ℹ️  {}: frame refinement fell back (kept audio splice)", head));
        c.log(std::format("        Video-derived splice ({}) fell outside the silence zone",
                          fr.video_src2_time_s ? std::format("{:.3f}s", *fr.video_src2_time_s) : std::string("?")));
        c.log("        Reason: " + fr.reason);
        return;
    }
    if (fr.mode == "fallback_no_first_after") {
        c.log(std::format("    ℹ️  {}: frame refinement fell back (kept audio splice)", head));
        c.log("        Could not identify first-AFTER frame in dead zone");
        if (!fr.reason.empty()) c.log("        Reason: " + fr.reason);
        return;
    }
    if (fr.mode == "skipped_low_confidence") {
        c.log(std::format("    ℹ️  {}: frame refinement skipped (low anchor confidence)", head));
        c.log(std::format("        Anchor pHash scores: before {:.2f}, after {:.2f}", fr.before_score, fr.after_score));
        c.log("        Reason: " + fr.reason);
        return;
    }
    if (fr.mode == "skipped_jump_mismatch") {
        c.log(std::format("    ℹ️  {}: frame refinement skipped (jump mismatch)", head));
        if (fr.audio_expected_jump_frames && fr.measured_jump_frames)
            c.log(std::format("        Audio expected {:+d} frames, video measured {:+d} frames",
                              *fr.audio_expected_jump_frames, *fr.measured_jump_frames));
        if (!fr.reason.empty()) c.log("        Reason: " + fr.reason);
        return;
    }
    if (fr.mode == "skipped_gate" || fr.mode == "skipped_no_video") {
        c.log(std::format("    ℹ️  {}: frame refinement skipped ({})", head, fr.reason.empty() ? fr.mode : fr.reason));
        return;
    }
    // a mode the check does not know: said as it is
    const json mode = fr.mode, reason = fr.reason;
    c.log(std::format("    ℹ️  {}: frame refinement mode={} reason={}", head, py_repr(&mode), py_repr(&reason)));
}

} // namespace

void check_stepping_correction(Check &c) {
    if (c.job.stepping_flags.empty()) return;
    c.log(std::format("⚠️  Stepping correction was applied to {} source(s)", c.job.stepping_source_count));
    c.log("    → Manual review recommended to verify sync quality");

    // what a place is held against (the check says; it changes nothing)
    const double min_boundary_score = 12.0, overflow_tolerance_pct = 0.8, large_correction_threshold_s = 3.0;
    const double seam_diff_threshold = 0.01, seam_rms_db_threshold = -50.0;
    std::vector<std::string> high_priority;
    const auto note = [&c](const std::string &source, const char *type, const char *severity, std::string message) {
        c.stepping_notes.push_back({source, type, severity, std::move(message)});
    };

    for (const SteppingFlag &flag : c.job.stepping_flags) {
        const std::string source = flag.key.substr(0, flag.key.find('_'));
        const std::vector<SteppingBoundary> *places = nullptr;
        for (const auto &[key, held] : c.job.stepping_audit)
            if (key == flag.key) places = &held;
        if (!places || places->empty()) {
            // (a source that was not corrected, or whose subtitles alone were moved)
            c.log(std::format("  ℹ️  {}: Stepping applied without smart boundary detection", source));
            continue;
        }
        c.log(std::format("\n  → Analyzing stepping corrections for {}...", source));
        const size_t issues_before = c.issues.size();

        for (size_t at = 0; at < places->size(); ++at) {
            const SteppingBoundary &b = (*places)[at];
            const size_t idx = at + 1;
            if (b.delay_change_ms == 0) continue;
            const char *action = b.delay_change_ms > 0 ? "ADD" : "REMOVE";
            const double amount_s = std::fabs(b.delay_change_ms) / 1000.0;
            const double zone_duration = b.zone_end - b.zone_start;
            const std::string where = std::format("{} at {:.1f}s", source, b.target_time_s);
            const std::string head = std::format("Boundary {} at {:.1f}s:", idx, b.target_time_s);
            const std::string does = std::format("        Action: {} {:.3f}s", action, amount_s);

            if (b.no_silence_found) {
                c.log("    ⚠️  " + head);
                c.log(does);
                c.log("        Issue: No silence zone found in search window");
                c.log("        → Correction applied at raw boundary without silence guarantee");
                c.log("        → High risk of cutting dialogue/music");
                high_priority.push_back(where + ": No silence zone found");
                note(source, "no_silence_found", "high",
                     std::format("No silence zone found at {:.1f}s", b.target_time_s));
                c.track(where + ": no silence zone found - correction applied at raw boundary without silence "
                                "guarantee (high risk of cutting dialogue/music)");
            }

            if (b.delay_change_ms < 0 && amount_s > zone_duration * overflow_tolerance_pct) {
                const double overflow_s = amount_s - zone_duration;
                c.log("    ⚠️  " + head);
                c.log(does);
                c.log(std::format("        Silence zone: {:.3f}s available", zone_duration));
                c.log(std::format("        Issue: Removal exceeds silence by {:.3f}s", overflow_s));
                c.log("        → May cut into dialogue/music");
                high_priority.push_back(std::format("{}: Silence overflow ({:.3f}s)", where, overflow_s));
                note(source, "silence_overflow", "high",
                     std::format("Removal exceeds silence by {:.3f}s at {:.1f}s", overflow_s, b.target_time_s));
                c.track(std::format("{}: silence overflow ({:.3f}s beyond available silence) - may cut into "
                                    "dialogue/music",
                                    where, overflow_s));
            } else if (b.score < min_boundary_score) {
                c.log("    ⚠️  " + head);
                c.log(does);
                c.log(std::format("        Boundary score: {:.1f} (threshold: {:.1f})", b.score, min_boundary_score));
                c.log(
                    std::format("        Silence: [{:.1f}s - {:.1f}s, {:.1f}dB]", b.zone_start, b.zone_end, b.avg_db));
                c.log("        Issue: Low quality boundary (weak silence)");
                high_priority.push_back(std::format("{}: Low boundary score ({:.1f})", where, b.score));
                note(source, "low_boundary_score", "high",
                     std::format("Low boundary score ({:.1f}) at {:.1f}s", b.score, b.target_time_s));
                c.track(std::format("{}: low boundary score {:.1f} (threshold {:.1f}) - weak silence, may cut into "
                                    "dialogue/music",
                                    where, b.score, min_boundary_score));
            } else if (b.overlaps_speech) {
                c.log("    ⚠️  " + head);
                c.log(does);
                c.log("        Issue: Speech detected near boundary");
                c.log("        → May cut dialogue");
                high_priority.push_back(where + ": Speech detected");
                note(source, "speech_detected", "high",
                     std::format("Speech detected near boundary at {:.1f}s", b.target_time_s));
                c.track(where + ": speech detected near boundary - may cut dialogue");
            } else if (b.near_transient) {
                // (said, not counted)
                c.log("    ℹ️  " + head);
                c.log(does);
                c.log("        Note: Transient detected near boundary");
                c.log("        → May cut musical beat");
            } else if (amount_s > large_correction_threshold_s) {
                c.log("    ℹ️  " + head);
                c.log(does + " (large correction)");
                c.log("        Note: Unusually large correction");
                c.log("        → Verify this is intentional");
            } else {
                c.log(std::format("    ✓ Boundary {} at {:.1f}s: {} {:.3f}s", idx, b.target_time_s, action, amount_s));
                c.log(std::format("      Silence: [{:.1f}s - {:.1f}s], Score: {:.1f}", b.zone_start, b.zone_end,
                                  b.score));
                if (b.video_snap_skipped) c.log("      Note: Video snap skipped to maintain silence guarantee");
            }

            if (b.frame_refinement) report_frame_refinement(c, idx, b.target_time_s, *b.frame_refinement);

            // Another audio track of the source had sound at the very sample the measured track was silent
            // at. The cut was not moved: said, so that the place is listened to on that track.
            if (b.residual) {
                const SteppingBoundary::Residual &mt = *b.residual;
                c.log(std::format("    ℹ️  Boundary {} at {:.1f}s (multi-track):", idx, b.target_time_s));
                c.log(std::format("        {} at {:+.1f}dB at chosen sample (JPN was silent, sibling track was not)",
                                  mt.loudest_track, mt.loudest_db));
                c.log(std::format("        Quietest alt in zone @{:.3f}s (shift {:+.0f}ms, worst track {:+.1f}dB, "
                                  "improvement {:+.1f}dB)",
                                  mt.best_alternative_t_s, mt.shift_ms_would_be, mt.best_alternative_worst_db,
                                  mt.improvement_db_would_be));
                c.log(std::format("        → Splice NOT shifted; possible artifact on {} only", mt.loudest_track));
                high_priority.push_back(
                    std::format("{}: multi-track residual ({} at {:+.1f}dB)", where, mt.loudest_track, mt.loudest_db));
                note(source, "multitrack_residual", mt.loudest_db > -30.0 ? "high" : "medium",
                     std::format("Splice at {:.1f}s: {} has {:+.1f}dB residual at chosen sample. A {:+.0f}ms shift "
                                 "inside the silence zone would reduce worst-track RMS to {:+.1f}dB.",
                                 b.target_time_s, mt.loudest_track, mt.loudest_db, mt.shift_ms_would_be,
                                 mt.best_alternative_worst_db));
                c.track(std::format("{}: multi-track residual — {} at {:+.1f}dB while JPN was silent. Possible "
                                    "audible artifact on {} only. Splice not shifted.",
                                    where, mt.loudest_track, mt.loudest_db, mt.loudest_track));
            }
        }

        // ---- the output itself: every corrected track of this source read around every seam. A jump is
        // flagged only where the window has real sound, so that deep silence gives no false alarm.
        // (The Python auditor reads every FLAC track of the output. Left out here: the tracks the plan knows
        // are another source's, which have no seam, and the original kept beside a corrected track, which has
        // no edit there and so has sound where the corrected one has the silence put in: a false "audible
        // discontinuity" on DanMachi 8 and 9. Fixed here.) ----
        std::vector<const json *> not_this_sources; // the output's streams that are no corrected track of it
        for (const mux::PlanItem &item : c.job.items)
            if (item.track.type == mux::TrackType::Audio && (item.is_preserved || item.track.source != source))
                if (const json *track = output_audio_stream(c, item)) not_this_sources.push_back(track);
        std::vector<const json *> flac_tracks;
        for (const json &track : list_at(&c.output_mkvmerge, "tracks")) {
            const std::string codec = text_or(&track, "codec", "");
            if (text_or(&track, "type", "") != "audio" || !get(track, "codec") ||
                (codec != "FLAC" && codec != "A_FLAC"))
                continue;
            if (std::find(not_this_sources.begin(), not_this_sources.end(), &track) == not_this_sources.end())
                flac_tracks.push_back(&track);
        }
        // (every seam is read before anything is said of one)
        struct Flagged {
            size_t idx;
            double target_time_s;
            std::string lang, codec, edge;
            double seam_t;
            Seam seam;
        };
        std::vector<Flagged> flagged;
        for (size_t at = 0; at < places->size() && !flac_tracks.empty(); ++at) {
            const SteppingBoundary &b = (*places)[at];
            for (const json *track : flac_tracks) {
                const json *id = get(*track, "id");
                if (!id || !id->is_number_integer()) continue;
                const std::string lang = text_or(get(*track, "properties"), "language", "und");
                const std::string codec = text_or(track, "codec", "?");
                const std::pair<const char *, double> edges[] = {{"end_of_before", b.output_seam_t_before_s},
                                                                 {"start_of_after", b.output_seam_t_after_s}};
                for (const auto &[edge, seam_t] : edges) {
                    const auto seam = probe_seam(c, id->get<int64_t>(), seam_t);
                    if (seam && seam->diff > seam_diff_threshold && seam->rms_db > seam_rms_db_threshold)
                        flagged.push_back({at + 1, b.target_time_s, lang, codec, edge, seam_t, *seam});
                }
            }
        }
        for (const Flagged &f : flagged) {
            c.log(std::format("    ⚠️  Boundary {} at {:.1f}s (post-mux scan):", f.idx, f.target_time_s));
            c.log(std::format("        Track: {} {}", f.lang, f.codec));
            c.log(std::format("        Edge: {} @ {:.3f}s (seam_diff {:.5f}, rms {:+.1f}dB)", f.edge, f.seam_t,
                              f.seam.diff, f.seam.rms_db));
            c.log("        Issue: Audible sample discontinuity in produced output");
            high_priority.push_back(std::format("{} at {:.1f}s: seam discontinuity on {} (seam_diff {:.4f})", source,
                                                f.target_time_s, f.lang, f.seam.diff));
            note(source, "seam_discontinuity", f.seam.diff > 0.05 ? "high" : "medium",
                 std::format("Splice at {:.1f}s: {} {} has audible discontinuity in produced output (seam_diff "
                             "{:.4f} at {:+.1f}dB) — edge: {}",
                             f.target_time_s, f.lang, f.codec, f.seam.diff, f.seam.rms_db, f.edge));
            c.track(std::format("{} at {:.1f}s: seam discontinuity on {} track (seam_diff {:.4f} at {:+.1f}dB) — "
                                "audible artifact in produced output",
                                source, f.target_time_s, f.lang, f.seam.diff, f.seam.rms_db));
        }
        if (c.issues.size() == issues_before) c.log(std::format("  ✅ {}: All quality checks passed", source));
    }

    if (!high_priority.empty()) {
        c.log("\n⚠️  STEPPING QUALITY SUMMARY:");
        c.log(std::format("    Found {} potential issue(s) requiring review:", high_priority.size()));
        for (const std::string &issue : high_priority) c.log("    • " + issue);
        c.log("\n    Recommendation: Manually review these timestamps in final output");
    } else {
        c.log("\n✅ STEPPING QUALITY SUMMARY: All quality checks passed");
        c.log(std::format("    {} source(s) corrected with no detected issues", c.job.stepping_source_count));
    }
}

} // namespace vsg::audit
