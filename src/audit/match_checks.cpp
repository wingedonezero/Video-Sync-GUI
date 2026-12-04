// The check of how sure the frame matcher was: for every source whose
// pictures were matched against Source 1's, the confidence of the match, a
// correction for files that do not start at the same time, whether frame
// numbers and times agree in both files, and the second backend's word.
//
// Port of the Python app's postprocess/auditors/sliding_confidence.py.

#include <cmath>
#include <cstdlib>
#include <format>

#include "audit/check.h"
#include "base/pytext.h"

namespace vsg::audit {

namespace {

// Whether frame numbers and times agree in the two files of a match, and
// whether the matcher had to correct its answer by the real times.
void timeline(Check &c, const std::string &source, const analysis::FrameMatchResult &m) {
    struct Side {
        const char *label;
        const analysis::TimelineProbe &probe;
    };
    const Side sides[] = {{"Source", m.timeline_src}, {"Target", m.timeline_tgt}};
    const auto slots_of = [](const analysis::TimelineProbe &probe) {
        return std::format("{} {} frame slot(s){}", std::llabs(probe.missing_slots),
                           probe.missing_slots > 0 ? "missing" : "extra",
                           probe.first_divergence_time_s ? std::format(" at ~{:.3f}s", *probe.first_divergence_time_s)
                                                         : std::string());
    };
    const std::optional<bool> &src_ok = m.timeline_src.ok, &tgt_ok = m.timeline_tgt.ok;
    if (m.timeline_correction_applied) {
        c.log(std::format("  ⚠ {}: TIMELINE GAP CORRECTION ({:+d}f frame-index -> {:+d}f wall-clock, {:+d}f)", source,
                          m.index_consensus_frames, m.frame_offset, m.timeline_correction_frames));
        for (const Side &side : sides)
            if (side.probe.ok == false) c.log(std::format("    {}: {}", side.label, slots_of(side.probe)));
        c.log("    Offsets were computed from real container timestamps - the corrected value is authoritative. "
              "Spot-check the output once to confirm.");
        c.track(std::format("{}: timeline gap correction applied ({:+d}f) - a container has dropped/extra frame "
                            "slots; offset taken from real timestamps, spot-check output",
                            source, m.timeline_correction_frames));
    } else if (src_ok == true && tgt_ok == true && m.positions_pts_based == m.num_positions) {
        c.log(std::format("    ✓ Timeline integrity OK (no pts gaps; frame-index and wall-clock agree at all {} "
                          "positions)",
                          m.num_positions));
    } else if (m.num_positions > 0 && m.positions_pts_based == m.num_positions && src_ok && tgt_ok) {
        // a gap, but every place was measured by real times and none needed correcting: the offset holds
        for (const Side &side : sides)
            if (side.probe.ok == false)
                c.log(std::format("    ⓘ {}: {} has {}; all {} positions were measured from real timestamps and "
                                  "agree, so the offset is unaffected",
                                  source, side.label, slots_of(side.probe), m.num_positions));
    } else {
        c.log(std::format("  ⚠ {}: timeline integrity UNVERIFIED (timestamps unavailable for {}/{} position(s))",
                          source, m.num_positions - m.positions_pts_based, m.num_positions));
        c.log("    Offset rests on the gapless-CFR assumption - verify subs manually if the source is a web encode.");
        c.track(source + ": timeline integrity could not be verified (container timestamps unavailable) - verify subs "
                         "manually");
    }
    if (m.timeline_divergence_inconsistent) {
        c.log(std::format("  ⚠ {}: index-vs-timestamp divergence varies across positions - possible mid-file "
                          "timestamp anomaly",
                          source));
        c.track(source + ": inconsistent timeline divergence across positions - possible mid-file timestamp anomaly, "
                         "verify subs manually");
    }
}

} // namespace

void check_sliding_confidence(Check &c) {
    // the sources the matcher ran for, and those it was to run for and could not (their timing is then the
    // sound's alone, unverified)
    std::vector<const VideoVerified *> matched, fell_back;
    for (const VideoVerified &one : c.job.video_verified) {
        if (one.match.matched())
            matched.push_back(&one);
        else if (one.match.reason.starts_with("fallback"))
            fell_back.push_back(&one);
    }
    if (matched.empty() && fell_back.empty()) return;

    for (const VideoVerified *one : fell_back) {
        const analysis::FrameMatchResult &m = one->match;
        const std::string backend = m.backend.empty() ? "unknown" : m.backend;
        c.log(std::format("  ⚠ {}: video verification FAILED ({}, {})", one->source, backend, m.reason));
        if (!m.error.empty()) c.log("    Error: " + m.error);
        c.log(std::format("    Timing fell back to audio-only correlation ({:+.1f}ms) — NOT video-verified; check the "
                          "output manually",
                          m.audio_correlation_ms));
        c.track(std::format("{}: video verification FAILED ({}, {}) - timing is audio-only and unverified, check the "
                            "output manually",
                            one->source, backend, m.reason));
    }

    for (const VideoVerified *one : matched) {
        const analysis::FrameMatchResult &m = one->match;
        const std::string &source = one->source;
        const std::string confidence = m.confidence.empty() ? "UNKNOWN" : m.confidence;
        const std::string backend = !m.backend_display_name.empty() ? m.backend_display_name
                                    : !m.backend.empty()            ? m.backend
                                                                    : "unknown";
        const std::string places = std::format("{}/{} positions", m.consensus_count, m.num_positions);
        if (confidence == "LOW") {
            c.log(std::format("  ⚠ {}: LOW confidence ({}, {}, score {:.4f})", source, backend, places, m.mean_score));
            c.log(std::format("    Video offset: {:+.1f}ms, Audio correlation: {:+.1f}ms", m.video_offset_ms,
                              m.audio_correlation_ms));
            c.log("    Subtitle timing may need manual verification");
            c.track(std::format("{}: LOW confidence ({}, {}, score {:.4f}) - subtitle timing may need manual "
                                "verification",
                                source, backend, places, m.mean_score));
        } else {
            c.log(std::format("  ✓ {}: {} confidence ({}, {}, score {:.4f})", source, confidence, backend, places,
                              m.mean_score));
        }

        // the two files do not start at the same time, and the matcher allowed for it
        if (m.pts_correction_applied) {
            c.log(std::format("  ⚠ {}: PTS correction applied ({:+d}f / {:+.1f}ms)", source, m.pts_delta_frames,
                              m.pts_delta_s * 1000));
            c.log(std::format("    Source start_pts={:+.6f}s, Target start_pts={:+.6f}s", m.src_start_pts_s,
                              m.tgt_start_pts_s));
            c.log("    Source has a non-zero PTS origin — the matcher compensated and returned a wall-clock offset.");
            c.log("    Rare edge case; please verify subs manually in the output file.");
            c.track(std::format("{}: PTS correction applied ({:+d}f / {:+.1f}ms) - rare edge case, please verify subs "
                                "manually in the output file",
                                source, m.pts_delta_frames, m.pts_delta_s * 1000));
        }

        timeline(c, source, m);

        // the second backend, when one was asked: agreeing is only said, anything else is counted
        if (one->cross_check) {
            const analysis::CrossCheck &cross = *one->cross_check;
            if (cross.failed) {
                const std::string why = cross.failed_reason.empty() ? "no result" : cross.failed_reason;
                c.log(std::format("  ⚠ {}: cross-check backend {} FAILED ({}) — primary result stands unconfirmed",
                                  source, cross.backend, why));
                c.track(std::format("{}: cross-check backend {} failed ({}) - primary result unconfirmed", source,
                                    cross.backend, why));
            } else if (cross.agreed) {
                c.log(std::format("    ✓ Cross-check agreed: {} within {} frame(s)", cross.backend,
                                  cross.tolerance_frames));
            } else {
                c.log(std::format("  ⚠ {}: Cross-check disagreement (primary={:+.1f}ms vs {}={}ms)", source,
                                  m.video_offset_ms, cross.backend, py::repr_float(cross.offset_ms)));
                if (std::isfinite(cross.diff_frames))
                    c.log(std::format("    Diff: {:.1f} frames (tolerance: {})", cross.diff_frames,
                                      cross.tolerance_frames));
                c.log("    Two backends disagree — please verify subs manually in the output file.");
                c.track(std::format("{}: Cross-check disagreement (primary={:+.1f}ms vs {}={}ms) - two backends "
                                    "disagree, please verify subs manually",
                                    source, m.video_offset_ms, cross.backend, py::repr_float(cross.offset_ms)));
            }
        }
    }

    if (c.issues.empty())
        c.log("✅ All sliding-window verification checks passed.");
    else
        c.log(
            std::format("⚠️  {} sliding-window warning(s) — review sync quality for flagged sources", c.issues.size()));
}

} // namespace vsg::audit
