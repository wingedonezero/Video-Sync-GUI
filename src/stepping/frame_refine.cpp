#include "stepping/frame_refine.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "base/npmath.h"
#include "base/pytext.h"

namespace vsg::stepping {

namespace {

// Python's int() of a float: toward zero.
int64_t whole_part(double x) {
    if (!std::isfinite(x)) return 0;
    return static_cast<int64_t>(std::trunc(std::clamp(x, -9.0e18, 9.0e18)));
}

std::string lower(const std::string &text) {
    return py::lower(text);
}

// _stamp_all
std::vector<SplicePoint> stamp_all(std::vector<SplicePoint> points, const std::string &mode,
                                   const std::string &reason) {
    for (SplicePoint &sp : points) {
        FrameRefinementResult fr;
        fr.mode = mode;
        fr.reason = reason;
        fr.audio_src2_time_s = sp.src2_time_s;
        sp.frame_refinement = std::move(fr);
    }
    return points;
}

// What is known when a place is left as it is (_annotate_unchanged).
struct Known {
    std::optional<int64_t> before_off, after_off;
    double before_score = 0, after_score = 0;
    std::optional<int64_t> measured_jump, first_after, last_before;
};

SplicePoint unchanged(SplicePoint sp, const std::string &mode, const std::string &reason, double audio_src2_t,
                      double fps, int64_t expected_jump, const Known &known = {}) {
    FrameRefinementResult fr;
    fr.mode = mode;
    fr.reason = reason;
    fr.before_anchor_offset_frames = known.before_off;
    fr.after_anchor_offset_frames = known.after_off;
    fr.before_anchor_score = known.before_score;
    fr.after_anchor_score = known.after_score;
    fr.audio_expected_jump_frames = expected_jump;
    fr.measured_jump_frames = known.measured_jump;
    fr.jump_confirmed = known.measured_jump && std::llabs(*known.measured_jump - expected_jump) <= 1;
    fr.last_before_frame = known.last_before;
    fr.first_after_frame = known.first_after;
    fr.audio_src2_time_s = audio_src2_t;
    fr.target_fps = fps;
    sp.frame_refinement = std::move(fr);
    return sp;
}

std::vector<int64_t> frames_from(int64_t first, int64_t last) {
    std::vector<int64_t> out;
    for (int64_t n = first; n <= last; ++n) out.push_back(n);
    return out;
}

// _refine_one. A descriptor that cannot be made is an error (the whole pass then keeps the audio's places).
Result<SplicePoint> refine_one(const SplicePoint &sp, size_t idx, const RefineClips &clips, double fps,
                               double period_ms, std::vector<std::string> &log) {
    const std::string name = std::format("T{}", idx + 1);
    const double audio_src2_t = sp.src2_time_s;
    const int64_t audio_jump_f = py::round_half_even(sp.correction_ms / period_ms);

    const int64_t src2_silence_frame = whole_part(audio_src2_t * fps);
    const int64_t anchor_frames = whole_part(kAnchorWidthS * fps);
    const int64_t gap_frames = whole_part(kAnchorGapS * fps);

    const int64_t b_end = src2_silence_frame - gap_frames;
    const int64_t b_start = b_end - anchor_frames + 1;
    if (b_start < 0)
        return unchanged(sp, "skipped_gate", "BEFORE anchor below frame 0", audio_src2_t, fps, audio_jump_f);
    const int64_t a_start = src2_silence_frame + gap_frames;
    const int64_t a_end = a_start + anchor_frames - 1;
    if (a_end >= clips.src2_frames)
        return unchanged(sp, "skipped_gate", "AFTER anchor past clip end", audio_src2_t, fps, audio_jump_f);

    // one window of the source against Source 1's frames around where the delay puts it
    struct Anchor {
        int64_t offset = 0;
        double score = 0;
    };
    const auto anchor = [&](int64_t start, int64_t end, double delay_ms,
                            const char *which) -> Result<std::optional<Anchor>> {
        const int64_t delay_f = py::round_half_even(delay_ms / period_ms);
        const int64_t lo = std::max<int64_t>(0, start + delay_f - kSlideRangeFrames);
        const int64_t hi =
            std::min<int64_t>(clips.src1_frames - 1, start + delay_f + anchor_frames + kSlideRangeFrames);
        if (hi < lo + anchor_frames) return std::optional<Anchor>();
        (void)which;
        const auto src2_desc = clips.describe(true, frames_from(start, end));
        if (!src2_desc) return std::unexpected(src2_desc.error());
        const auto src1_desc = clips.describe(false, frames_from(lo, hi));
        if (!src1_desc) return std::unexpected(src1_desc.error());
        const auto [pos, score] = confirm_offset_via_sliding(*src2_desc, *src1_desc);
        return std::optional<Anchor>(Anchor{(lo + pos) - start, score});
    };

    const auto before = anchor(b_start, b_end, sp.delay_before_ms, "BEFORE");
    if (!before) return std::unexpected(before.error());
    if (!*before) return unchanged(sp, "skipped_gate", "BEFORE src1 window too small", audio_src2_t, fps, audio_jump_f);
    const auto after = anchor(a_start, a_end, sp.delay_after_ms, "AFTER");
    if (!after) return std::unexpected(after.error());
    if (!*after) return unchanged(sp, "skipped_gate", "AFTER src1 window too small", audio_src2_t, fps, audio_jump_f);

    const int64_t abs_off_before = (*before)->offset, abs_off_after = (*after)->offset;
    const double b_score = (*before)->score, a_score = (*after)->score;
    const int64_t measured_jump = abs_off_after - abs_off_before;
    log.push_back(std::format("[FrameRefine] {} @ src2_t={:.3f}s — BEFORE +{:+d}f (score {:.3f}), AFTER +{:+d}f (score "
                              "{:.3f}), jump {:+d}f (audio {:+d}f)",
                              name, audio_src2_t, abs_off_before, b_score, abs_off_after, a_score, measured_jump,
                              audio_jump_f));

    Known known;
    known.before_off = abs_off_before;
    known.after_off = abs_off_after;
    known.before_score = b_score;
    known.after_score = a_score;
    known.measured_jump = measured_jump;

    // both windows sure of their place
    if (std::min(b_score, a_score) < kMinAnchorScore)
        return unchanged(sp, "skipped_low_confidence",
                         std::format("anchor score < 0.85 (BEFORE {:.2f}, AFTER {:.2f})", b_score, a_score),
                         audio_src2_t, fps, audio_jump_f, known);
    // the pictures' jump is the audio's, within a frame
    if (std::llabs(measured_jump - audio_jump_f) > 1)
        return unchanged(
            sp, "skipped_jump_mismatch",
            std::format("jump {:+d}f vs audio +{:+d}f (difference > 1 frame)", measured_jump, audio_jump_f),
            audio_src2_t, fps, audio_jump_f, known);

    // ---- the frames between the windows
    const int64_t dead_start = b_end + 1;
    const int64_t dead_end = a_start - 1;
    if (dead_end <= dead_start)
        return unchanged(sp, "skipped_gate", "dead zone too small", audio_src2_t, fps, audio_jump_f, known);
    const int64_t src1_dead_lo = std::max<int64_t>(0, dead_start + std::min(abs_off_before, abs_off_after) - 5);
    const int64_t src1_dead_hi =
        std::min<int64_t>(clips.src1_frames - 1, dead_end + std::max(abs_off_before, abs_off_after) + 5);
    const auto s2_dd = clips.describe(true, frames_from(dead_start, dead_end));
    if (!s2_dd) return std::unexpected(s2_dd.error());
    const auto s1_dd = clips.describe(false, frames_from(src1_dead_lo, src1_dead_hi));
    if (!s1_dd) return std::unexpected(s1_dd.error());
    // every source frame against every Source 1 frame (s2 @ s1.T: of +-1/32 values, exact in any order)
    const int64_t dim = s2_dd->dim;
    const int64_t rows = dim > 0 ? static_cast<int64_t>(s2_dd->values.size()) / dim : 0;
    const int64_t cols = dim > 0 && s1_dd->dim == dim ? static_cast<int64_t>(s1_dd->values.size()) / dim : 0;
    std::vector<float> sim(static_cast<size_t>(rows * cols));
    for (int64_t i = 0; i < rows; ++i) {
        for (int64_t j = 0; j < cols; ++j) {
            float sum = 0;
            const float *a = s2_dd->values.data() + i * dim, *b = s1_dd->values.data() + j * dim;
            for (int64_t k = 0; k < dim; ++k) sum += a[k] * b[k];
            sim[static_cast<size_t>(i * cols + j)] = sum;
        }
    }
    const int64_t rel_off_b = (dead_start + abs_off_before) - src1_dead_lo;
    const int64_t rel_off_a = (dead_start + abs_off_after) - src1_dead_lo;
    const auto [lb_rel, fa_rel] = find_seam_edges(sim, rows, cols, rel_off_b, rel_off_a);
    if (fa_rel < 0)
        return unchanged(sp, "fallback_no_first_after", "could not identify first-AFTER frame in dead zone",
                         audio_src2_t, fps, audio_jump_f, known);

    const int64_t first_after_frame = dead_start + fa_rel;
    const std::optional<int64_t> last_before_frame = lb_rel >= 0 ? std::optional(dead_start + lb_rel) : std::nullopt;
    const double video_src2_t = static_cast<double>(first_after_frame) / fps;

    // the pictures' place must be inside the silence chosen for this place
    if (sp.silence_zone && !(sp.silence_zone->start_s <= video_src2_t && video_src2_t <= sp.silence_zone->end_s)) {
        known.first_after = first_after_frame;
        known.last_before = last_before_frame;
        return unchanged(sp, "fallback_outside_silence",
                         std::format("video frame {} (t={:.3f}s) lies outside silence zone [{:.3f}, {:.3f}]",
                                     first_after_frame, video_src2_t, sp.silence_zone->start_s, sp.silence_zone->end_s),
                         audio_src2_t, fps, audio_jump_f, known);
    }

    const double frame_drift_ms = (video_src2_t - audio_src2_t) * 1000.0;
    FrameRefinementResult fr;
    fr.mode = "refined";
    fr.before_anchor_offset_frames = abs_off_before;
    fr.after_anchor_offset_frames = abs_off_after;
    fr.before_anchor_score = b_score;
    fr.after_anchor_score = a_score;
    fr.audio_expected_jump_frames = audio_jump_f;
    fr.measured_jump_frames = measured_jump;
    fr.jump_confirmed = true;
    fr.last_before_frame = last_before_frame;
    fr.first_after_frame = first_after_frame;
    fr.audio_src2_time_s = audio_src2_t;
    fr.video_src2_time_s = video_src2_t;
    fr.frame_drift_ms = frame_drift_ms;
    fr.target_fps = fps;
    log.push_back(std::format("[FrameRefine] {} → refined splice src2_time: {:.3f}s → {:.3f}s (drift {:+.1f} ms, "
                              "first-AFTER frame {})",
                              name, audio_src2_t, video_src2_t, frame_drift_ms, first_after_frame));
    SplicePoint refined = sp;
    refined.src2_time_s = video_src2_t;
    refined.frame_refinement = std::move(fr);
    return refined;
}

} // namespace

std::pair<bool, std::string> progressive_pair(const std::optional<VideoFacts> &src1,
                                              const std::optional<VideoFacts> &src2) {
    if (!src1 || !src2) return {false, "video properties not available"};
    const std::string s1_codec = lower(src1->codec_name), s2_codec = lower(src2->codec_name);
    const auto mpeg = [](const std::string &codec) { return codec == "mpeg2video" || codec == "mpeg1video"; };
    if (mpeg(s1_codec) || mpeg(s2_codec))
        return {false, std::format("MPEG-2 source (s1={}, s2={})", s1_codec, s2_codec)};
    const std::string s1_ct = lower(src1->content_type), s2_ct = lower(src2->content_type);
    if (s1_ct != "progressive" || s2_ct != "progressive")
        return {false, std::format("non-progressive (s1={}, s2={})", s1_ct, s2_ct)};
    const double s1_fps = src1->fps, s2_fps = src2->fps;
    if (!(s1_fps > 0) || !(s2_fps > 0)) return {false, "missing fps"};
    if (std::fabs(s1_fps - s2_fps) / std::max(s1_fps, s2_fps) > kFpsTolerancePct / 100.0)
        return {false, std::format("fps mismatch (s1={:.3f}, s2={:.3f})", s1_fps, s2_fps)};
    return {true, ""};
}

std::pair<int64_t, double> confirm_offset_via_sliding(const analysis::FrameDescriptors &src2,
                                                      const analysis::FrameDescriptors &src1) {
    const int64_t dim = src2.dim;
    const int64_t s = dim > 0 ? static_cast<int64_t>(src2.values.size()) / dim : 0;
    const int64_t t = dim > 0 && src1.dim == dim ? static_cast<int64_t>(src1.values.size()) / dim : 0;
    if (t < s) return {0, 0.0};
    int64_t best_pos = 0;
    double best_score = -2.0;
    std::vector<float> products(static_cast<size_t>(dim)), row_sims(static_cast<size_t>(s));
    for (int64_t p = 0; p <= t - s; ++p) {
        // np.sum(src2 * src1[p : p + S], axis=1).mean(), in 32-bit floats as numpy does it
        for (int64_t i = 0; i < s; ++i) {
            const float *a = src2.values.data() + i * dim, *b = src1.values.data() + (p + i) * dim;
            for (int64_t k = 0; k < dim; ++k) products[static_cast<size_t>(k)] = a[k] * b[k];
            row_sims[static_cast<size_t>(i)] = np::sum(std::span<const float>(products));
        }
        const double sim = s > 0
                               ? static_cast<double>(np::sum(std::span<const float>(row_sims)) / static_cast<float>(s))
                               : std::nan("");
        if (sim > best_score) {
            best_score = sim;
            best_pos = p;
        }
    }
    return {best_pos, best_score};
}

std::pair<int64_t, int64_t> find_seam_edges(std::span<const float> sim, int64_t rows, int64_t cols,
                                            int64_t offset_before, int64_t offset_after, double match_threshold,
                                            double reject_threshold) {
    enum class Kind { Before, After, Unmatched, Ambiguous };
    const auto at = [&](int64_t i, int64_t j) -> double {
        return j >= 0 && j < cols ? static_cast<double>(sim[static_cast<size_t>(i * cols + j)]) : -1.0;
    };
    std::vector<Kind> kinds;
    for (int64_t i = 0; i < rows; ++i) {
        const double s_b = at(i, i + offset_before), s_a = at(i, i + offset_after);
        if (s_b >= match_threshold && s_a < reject_threshold)
            kinds.push_back(Kind::Before);
        else if (s_a >= match_threshold && s_b < reject_threshold)
            kinds.push_back(Kind::After);
        else if (std::max(s_b, s_a) < reject_threshold)
            kinds.push_back(Kind::Unmatched);
        else
            kinds.push_back(Kind::Ambiguous); // (both match: a fade, black)
    }
    int64_t first_after = -1;
    for (int64_t i = 0; i < rows && first_after < 0; ++i)
        if (kinds[static_cast<size_t>(i)] == Kind::After) first_after = i;
    // the last "before" frame ahead of it; without an "after" frame, the last there is
    int64_t last_before = -1;
    for (int64_t i = (first_after >= 0 ? first_after : rows) - 1; i >= 0 && last_before < 0; --i)
        if (kinds[static_cast<size_t>(i)] == Kind::Before) last_before = i;
    return {last_before, first_after};
}

std::vector<SplicePoint> refine_splice_points(std::vector<SplicePoint> points, const FrameRefineInputs &inputs,
                                              std::vector<std::string> &log) {
    if (!inputs.enabled) return stamp_all(std::move(points), "skipped_disabled", "setting off");
    if (!inputs.has_src1_video || !inputs.has_src2_video)
        return stamp_all(std::move(points), "skipped_no_video", "missing source video path");
    const auto [ok, reason] = progressive_pair(inputs.src1, inputs.src2);
    if (!ok) {
        log.push_back(std::format("[FrameRefine] gated — {}", reason));
        return stamp_all(std::move(points), "skipped_gate", reason);
    }
    const double fps = inputs.src2->fps;
    if (!(fps > 0)) return stamp_all(std::move(points), "skipped_gate", "bad fps");

    // What the Python app's own process reports when the pass fails as a
    // whole: every place keeps the audio's time.
    const auto failed = [&](const std::string &why) {
        log.push_back(std::format("[FrameRefine] ERROR: {} — keeping audio-derived splice points", why));
        return stamp_all(points, "skipped_no_video", "subprocess failed: " + why);
    };
    if (!inputs.open) return failed("the videos cannot be opened");
    const auto clips = inputs.open();
    if (!clips) {
        log.push_back(
            std::format("[FrameRefine] failed to open clips ({}) — skipping all transitions", clips.error().text));
        return stamp_all(std::move(points), "skipped_no_video", "open_clip failed: " + clips.error().text);
    }

    const double period_ms = 1000.0 / fps;
    std::vector<SplicePoint> refined;
    for (size_t idx = 0; idx < points.size(); ++idx) {
        auto one = refine_one(points[idx], idx, *clips, fps, period_ms, log);
        if (!one) return failed(one.error().text);
        refined.push_back(std::move(*one));
    }
    return refined;
}

} // namespace vsg::stepping
