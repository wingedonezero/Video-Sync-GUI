#include "analysis/frame_match.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <set>

#include "base/npmath.h"
#include "base/pytext.h"

namespace vsg::analysis {

namespace {

constexpr const char *kTag = "[SlidingVerified] ";

struct Log {
    std::vector<Note> &notes;
    const std::function<void(const Note &)> &on_note;
    void add(Note note) const {
        if (on_note) on_note(note);
        notes.push_back(std::move(note));
    }
    void info(std::string text) const { add({LogLevel::Info, Msg::None, kTag + std::move(text)}); }
    void warn(Msg code, std::string text) const { add({LogLevel::Warning, code, kTag + std::move(text)}); }
};

double rate(const Rational &fps) {
    return static_cast<double>(fps.num()) / static_cast<double>(fps.den());
}

// collections.Counter(values).most_common(1)[0]: the value seen most often,
// the one seen first among equals.
std::pair<int64_t, int64_t> most_common(const std::vector<int64_t> &values) {
    std::vector<std::pair<int64_t, int64_t>> counts; // in the order first seen
    for (const int64_t value : values) {
        auto found = std::find_if(counts.begin(), counts.end(), [&](const auto &c) { return c.first == value; });
        if (found == counts.end())
            counts.emplace_back(value, 1);
        else
            found->second++;
    }
    auto best = counts.begin();
    for (auto it = counts.begin(); it != counts.end(); ++it)
        if (it->second > best->second) best = it;
    return *best;
}

FrameMatchResult fallback(const MatchInputs &inputs, std::string reason, std::string backend, std::string error = {}) {
    FrameMatchResult match;
    match.final_offset_ms = inputs.total_delay_ms;
    match.reason = std::move(reason);
    match.backend = std::move(backend);
    match.audio_correlation_ms = inputs.total_delay_ms - inputs.global_shift_ms;
    match.video_offset_ms = match.audio_correlation_ms;
    match.error = std::move(error);
    return match;
}

// One place's best shift in wall-clock frames, as the log and the report
// label it: by frame numbers, less the two files' start difference, plus
// what that place's real times added.
int64_t labelled_offset(const MatchLandscape &land, int64_t pos, int64_t pts_delta_frames) {
    return (land.tgt_window_start + pos) - land.src_start - pts_delta_frames + land.divergence_frames;
}

} // namespace

TimelineProbe probe_timeline(int64_t num_frames, double fps, double start_pts_s, const FrameTime &time_s) {
    if (num_frames < 2 || fps <= 0) return {true, num_frames, 0, std::nullopt, std::nullopt};
    const auto slot_of = [&](int64_t n) -> std::optional<int64_t> {
        const std::optional<double> t = time_s(n);
        if (!t) return std::nullopt;
        return py::round_half_even((*t - start_pts_s) * fps);
    };
    const std::optional<int64_t> last_slot = slot_of(num_frames - 1);
    if (!last_slot) return {std::nullopt, num_frames, 0, std::nullopt, std::nullopt};
    const int64_t missing = *last_slot - (num_frames - 1);
    if (missing == 0) return {true, num_frames, 0, std::nullopt, std::nullopt};

    // the first frame whose slot is not its number (frame 0's is, by how a slot is counted)
    int64_t lo = 0;
    int64_t hi = num_frames - 1;
    while (lo + 1 < hi) {
        const int64_t mid = (lo + hi) / 2;
        const std::optional<int64_t> mid_slot = slot_of(mid);
        if (!mid_slot) break; // no closer than this
        if (*mid_slot == mid)
            lo = mid;
        else
            hi = mid;
    }
    return {false, num_frames, missing, hi, time_s(hi)};
}

SlideScores cosine_slide(std::span<const float> source, std::span<const float> target, int64_t dim,
                         float match_threshold) {
    SlideScores out;
    if (dim <= 0) return out;
    const size_t d = static_cast<size_t>(dim);
    const size_t s_rows = source.size() / d;
    const size_t t_rows = target.size() / d;
    if (t_rows < s_rows) return out;
    const size_t slides = t_rows - s_rows + 1;

    // x / (numpy.linalg.norm(x, axis=1, keepdims=True) + 1e-8), in 32-bit floats:
    // a row's squares added up as numpy adds them, the root, the small number, the division
    const auto normalised = [d](std::span<const float> rows) {
        std::vector<float> out_rows(rows.size());
        std::vector<float> squares(d);
        for (size_t r = 0; r < rows.size() / d; r++) {
            const float *row = rows.data() + r * d;
            for (size_t i = 0; i < d; i++) squares[i] = row[i] * row[i];
            const float length = std::sqrt(np::sum(std::span<const float>(squares))) + 1e-8F;
            for (size_t i = 0; i < d; i++) out_rows[r * d + i] = row[i] / length;
        }
        return out_rows;
    };
    const std::vector<float> src = normalised(source.first(s_rows * d));
    const std::vector<float> tgt = normalised(target.first(t_rows * d));

    out.scores.assign(slides, 0.0);
    out.match_counts.assign(slides, 0);
    std::vector<float> products(d);
    std::vector<float> pair_sims(s_rows);
    for (size_t p = 0; p < slides; p++) {
        int64_t matches = 0;
        for (size_t r = 0; r < s_rows; r++) {
            const float *a = src.data() + r * d;
            const float *b = tgt.data() + (p + r) * d;
            for (size_t i = 0; i < d; i++) products[i] = a[i] * b[i];
            pair_sims[r] = np::sum(std::span<const float>(products));
            if (pair_sims[r] > match_threshold) matches++;
        }
        // numpy's mean of 32-bit floats: their 32-bit sum over the count, the
        // division done in 64 bits and the answer cut back to 32
        const float total = s_rows ? np::sum(std::span<const float>(pair_sims)) : 0.0F;
        out.scores[p] =
            static_cast<double>(static_cast<float>(static_cast<double>(total) / static_cast<double>(s_rows)));
        out.match_counts[p] = matches;
    }
    return out;
}

double score_gradient(std::span<const double> scores, int64_t best_pos) {
    const int64_t count = static_cast<int64_t>(scores.size());
    if (count < 3) return 0.0;
    const double peak = scores[static_cast<size_t>(best_pos)];
    std::vector<double> gradients;
    for (int64_t delta = 1; delta <= 5; delta++)
        for (const int64_t sign : {-1, 1}) {
            const int64_t pos = best_pos + sign * delta;
            if (pos >= 0 && pos < count)
                gradients.push_back((peak - scores[static_cast<size_t>(pos)]) / static_cast<double>(delta));
        }
    return gradients.empty() ? 0.0 : np::mean(gradients);
}

FrameMatchResult unknown_backend(const MatchInputs &inputs, const std::string &backend_name, const std::string &error) {
    FrameMatchResult match = fallback(inputs, "fallback-unknown-backend", backend_name, error);
    Log{match.log, inputs.on_note}.warn(Msg::FrameMatchFallback,
                                        std::format("Unknown backend '{}': {}", backend_name, error));
    return match;
}

FrameMatchResult match_frames(const MatchInputs &inputs, const MatchBackend &backend,
                              const std::function<Result<MatchClips>()> &open, const Clock &clock) {
    const Clock now = clock ? clock : Clock([] {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    });
    std::vector<Note> notes;
    const Log log{notes, inputs.on_note};
    const auto give_up = [&](std::string reason, std::string error = {}) {
        FrameMatchResult match = fallback(inputs, std::move(reason), backend.name, std::move(error));
        match.log = std::move(notes);
        return match;
    };

    const double total_delay_ms = inputs.total_delay_ms;
    const double global_shift_ms = inputs.global_shift_ms;
    const double pure_correlation_ms = total_delay_ms - global_shift_ms;

    log.info("=== Sliding-Window Feature Matching ===");
    log.info(std::format("Backend: {} ({})", backend.display_name, backend.name));
    log.info(std::format("Source: {}", py::path_name(inputs.source_video)));
    log.info(std::format("Target: {}", py::path_name(inputs.target_video)));
    log.info(std::format("Total delay (with global): {:+.3f}ms", total_delay_ms));
    log.info(std::format("Global shift: {:+.3f}ms", global_shift_ms));
    log.info(std::format("Pure correlation (audio): {:+.3f}ms", pure_correlation_ms));

    const int64_t window_sec = inputs.settings.video_verified_window_seconds;
    const int64_t slide_range_sec = inputs.settings.video_verified_slide_range_seconds;
    const int64_t num_positions = inputs.settings.video_verified_num_positions;
    log.info(std::format("Window: {}s, Slide: ±{}s, Positions: {}, Batch: {}", window_sec, slide_range_sec,
                         num_positions, inputs.settings.video_verified_batch_size));

    // ---- the two videos ----
    const Result<MatchClips> clips = open();
    if (!clips) {
        log.warn(Msg::FrameMatchFallback, std::format("Failed to open videos: {}", clips.error().text));
        return give_up("fallback-video-open-failed", clips.error().text);
    }
    const MatchClip &source = clips->source;
    const MatchClip &target = clips->target;
    if (source.fps.num() <= 0 || source.fps.den() <= 0 || target.fps.num() <= 0 || target.fps.den() <= 0) {
        // (the Python code would divide by zero here; ffms2 gives no such rate)
        log.warn(Msg::FrameMatchFallback, "Failed to open videos: a video has no frame rate");
        return give_up("fallback-video-open-failed", "a video has no frame rate");
    }
    const double src_fps = rate(source.fps);
    const double tgt_fps = rate(target.fps);
    const double src_frame_dur_ms = 1000.0 / src_fps;
    const double src_start_pts_s = source.start_pts_s;
    const double tgt_start_pts_s = target.start_pts_s;

    log.info(std::format("Source: {}f @ {:.3f}fps, {}x{}  start_pts={:+.6f}s", source.frames, src_fps, source.width,
                         source.height, src_start_pts_s));
    log.info(std::format("Target: {}f @ {:.3f}fps, {}x{}  start_pts={:+.6f}s", target.frames, tgt_fps, target.width,
                         target.height, tgt_start_pts_s));

    // ---- do frame numbers and times agree? ----
    // A file with missing frame slots keeps its times but its frame numbers no
    // longer stand for them. The match is measured in frame numbers, so every
    // place's answer below is turned into time with the two matched frames'
    // real times. This check is to tell which kind of file each is.
    const TimelineProbe src_probe = probe_timeline(source.frames, src_fps, src_start_pts_s, source.time_s);
    const TimelineProbe tgt_probe = probe_timeline(target.frames, tgt_fps, tgt_start_pts_s, target.time_s);
    for (const auto &[label, probe] :
         {std::pair<const char *, const TimelineProbe &>{"Source", src_probe}, {"Target", tgt_probe}}) {
        if (probe.ok && *probe.ok) {
            log.info(std::format("Timeline integrity: {} OK (no pts gaps)", label));
        } else if (!probe.ok) {
            log.warn(
                Msg::FrameMatchTimeline,
                std::format(
                    "⚠ Timeline integrity: {} timestamps unavailable — cannot verify frame-index ↔ wall-clock mapping",
                    label));
        } else {
            const std::string where = probe.first_divergence_time_s
                                          ? std::format("first gap at ~{:.3f}s (frame index {})",
                                                        *probe.first_divergence_time_s, *probe.first_divergence_index)
                                          : std::string("location unknown");
            log.warn(Msg::FrameMatchTimeline,
                     std::format("⚠ Timeline integrity: {} has {} {} frame slot(s) — {}", label,
                                 std::abs(probe.missing_slots), probe.missing_slots > 0 ? "missing" : "extra", where));
            log.info(std::format("  {} frame indices diverge from wall-clock after this point; offsets will be "
                                 "computed from real timestamps.",
                                 label));
        }
    }

    // ---- the two files' first frames at different times ----
    // Frame n of one file and frame n of the other are then not at the same
    // time. The target windows are moved by that many frames, so the search is
    // centred on equal time, and the same amount comes off the answer.
    const double pts_delta_s = src_start_pts_s - tgt_start_pts_s;
    const int64_t pts_delta_frames = py::round_half_even(pts_delta_s * src_fps);
    const bool pts_correction_applied = pts_delta_frames != 0;
    if (pts_correction_applied) {
        log.info("─────────────────────────────────────");
        log.warn(Msg::FrameMatchPtsDelta, "⚠ PTS DELTA DETECTED — applying correction");
        log.info(std::format("  Source start_pts: {:+.6f}s", src_start_pts_s));
        log.info(std::format("  Target start_pts: {:+.6f}s", tgt_start_pts_s));
        log.info(std::format("  Delta:            {:+.6f}s = {:+d} frames", pts_delta_s, pts_delta_frames));
        log.info(std::format(
            "  Action: target window center shifted by {:+d} frames so search is centered on wall-clock equality",
            pts_delta_frames));
        log.info("  Cause:  source has non-zero PTS origin (container metadata preserves a wall-clock offset)");
        log.info("  Output: matcher will return a WALL-CLOCK offset, which is what sub timing uses");
        log.info(
            "  REVIEW: this source will be flagged in the final audit — please verify subs manually in the output");
        log.info("─────────────────────────────────────");
    }

    // ---- the two rates must be the same ----
    const double fps_ratio = std::max(src_fps, tgt_fps) / std::min(src_fps, tgt_fps);
    if (fps_ratio > 1.01) {
        log.warn(Msg::FrameMatchFallback,
                 std::format("WARNING: FPS mismatch ({:.3f} vs {:.3f}), ratio={:.4f}", src_fps, tgt_fps, fps_ratio));
        log.info("Cross-fps matching not yet supported in production");
        log.info("Falling back to audio correlation");
        FrameMatchResult match = give_up("fallback-cross-fps");
        match.source_fps = src_fps;
        match.target_fps = tgt_fps;
        return match;
    }

    // ---- the descriptor maker ----
    const double t_model_start = now();
    if (backend.load) {
        if (const Result<void> loaded = backend.load(); !loaded) {
            if (loaded.error().code == Msg::FrameMatchModelMissing) {
                log.warn(Msg::FrameMatchFallback, std::format("Backend weights missing: {}", loaded.error().text));
                return give_up("fallback-backend-weights-missing", loaded.error().text);
            }
            log.warn(Msg::FrameMatchFallback, std::format("Failed to load backend: {}", loaded.error().text));
            return give_up("fallback-backend-load-failed", loaded.error().text);
        }
    }
    const double t_model = now() - t_model_start;

    // ---- the windows ----
    const int64_t src_n_frames = static_cast<int64_t>(static_cast<double>(window_sec) * src_fps);
    const int64_t slide_pad = static_cast<int64_t>(static_cast<double>(slide_range_sec) * tgt_fps);
    log.info(std::format("Source window: {} frames ({}s)", src_n_frames, window_sec));
    log.info(std::format("Slide range: ±{} frames (±{}s)", slide_pad, slide_range_sec));
    log.info(std::format("Backend load time: {:.1f}s", t_model));

    // the places: evenly over the middle 80 % of the video
    std::vector<double> positions_pct;
    for (int64_t i = 0; i < num_positions; i++)
        positions_pct.push_back(10.0 + 80.0 * (static_cast<double>(i) + 0.5) / static_cast<double>(num_positions));

    log.info("─────────────────────────────────────");
    log.info(std::format("Testing {} positions", num_positions));
    log.info("─────────────────────────────────────");

    std::vector<MatchPosition> results;
    std::vector<MatchLandscape> landscapes;
    const double t_total_start = now();

    for (size_t i = 0; i < positions_pct.size(); i++) {
        const double pct = positions_pct[i];
        const double t_pos_start = now();

        const int64_t src_start = static_cast<int64_t>(static_cast<double>(source.frames) * pct / 100.0);
        const int64_t src_end = std::min(src_start + src_n_frames, source.frames);
        std::vector<int64_t> src_frames;
        for (int64_t n = src_start; n < src_end; n++) src_frames.push_back(n);

        // The target window with room to slide on both sides. Its centre is
        // moved by the start difference, so the shift of slide_pad is the one
        // at which the two windows are at the same time.
        const int64_t tgt_center = src_start + pts_delta_frames;
        const int64_t tgt_window_start = std::max<int64_t>(0, tgt_center - slide_pad);
        const int64_t tgt_window_end = std::min(target.frames, tgt_center + src_n_frames + slide_pad);
        std::vector<int64_t> tgt_frames;
        for (int64_t n = tgt_window_start; n < tgt_window_end; n++) tgt_frames.push_back(n);

        if (tgt_frames.size() <= src_frames.size()) {
            log.info(std::format("  [{}/{}] {:.0f}% — SKIPPED (edge)", i + 1, num_positions, pct));
            continue;
        }

        // ---- the scores at every shift ----
        // (a window of no frames: the Python backends start by taking the
        // first frame number of the list, and Python's words for that failing
        // are these)
        Result<FrameDescriptors> src_desc =
            src_frames.empty()
                ? Result<FrameDescriptors>(fail(Msg::FrameMatchPositionFailed, "list index out of range"))
                : backend.describe(false, src_frames);
        Result<FrameDescriptors> tgt_desc =
            src_desc ? backend.describe(true, tgt_frames) : Result<FrameDescriptors>(std::unexpected(src_desc.error()));
        if (src_desc && tgt_desc) {
            const auto wrong = [](const FrameDescriptors &d, size_t rows) {
                return d.dim <= 0 || d.values.size() != rows * static_cast<size_t>(d.dim);
            };
            if (wrong(*src_desc, src_frames.size()) || wrong(*tgt_desc, tgt_frames.size()) ||
                src_desc->dim != tgt_desc->dim)
                tgt_desc = fail(Msg::FrameMatchPositionFailed, "the descriptors are not one row per frame");
        }
        if (!src_desc || !tgt_desc) {
            const Error &error = src_desc ? tgt_desc.error() : src_desc.error();
            log.warn(Msg::FrameMatchPositionFailed,
                     std::format("  [{}/{}] {:.0f}% — BACKEND ERROR: {}", i + 1, num_positions, pct, error.text));
            continue;
        }
        SlideScores slide = cosine_slide(src_desc->values, tgt_desc->values, src_desc->dim);
        if (slide.scores.empty()) {
            log.info(std::format("  [{}/{}] {:.0f}% — SKIPPED (no slides)", i + 1, num_positions, pct));
            continue;
        }

        // numpy.argmax: the first of the best
        const int64_t best_pos = std::max_element(slide.scores.begin(), slide.scores.end()) - slide.scores.begin();
        // Positive: the source's subtitles move later. Part of what the frame
        // numbers say may be the start difference already taken into the
        // window's centre; taking it off leaves the shift in time, as long as
        // neither file has holes.
        const int64_t raw_offset_frames = (tgt_window_start + best_pos) - src_start;
        const int64_t index_offset_frames = raw_offset_frames - pts_delta_frames;

        // Subtitles are timed by the clock, so what counts is the real time
        // difference of the two matched frames, not their numbers times a
        // frame's length (which is wrong once a file has a hole).
        const std::optional<double> src_abs = source.time_s(src_start);
        const std::optional<double> tgt_abs = target.time_s(tgt_window_start + best_pos);
        int64_t offset_frames = index_offset_frames;
        bool pts_based = false;
        if (src_abs && tgt_abs) {
            const double wallclock_ms = (*tgt_abs - *src_abs) * 1000.0;
            offset_frames = py::round_half_even(wallclock_ms / src_frame_dur_ms);
            pts_based = true;
        }
        const double offset_ms = static_cast<double>(offset_frames) * src_frame_dur_ms;
        const int64_t divergence_frames = offset_frames - index_offset_frames;

        const double gradient = score_gradient(slide.scores, best_pos);
        const double dt = now() - t_pos_start;
        const double score = slide.scores[static_cast<size_t>(best_pos)];
        const int64_t matches = slide.match_counts[static_cast<size_t>(best_pos)];
        const int64_t total = static_cast<int64_t>(src_frames.size());

        results.push_back({pct, src_start, offset_frames, offset_ms, index_offset_frames, divergence_frames, pts_based,
                           score, matches, total, gradient, dt});

        const std::string divergence_note =
            divergence_frames != 0 ? std::format(" [timeline-gap corrected from index {:+d}f]", index_offset_frames)
                                   : (pts_based ? "" : " [index-math: timestamps unavailable]");
        log.info(std::format(
            "  [{}/{}] {:.0f}% @{}f → offset={:+d}f ({:+.1f}ms) score={:.4f} match={}/{} grad={:.4f}/f ({:.1f}s){}",
            i + 1, num_positions, pct, src_start, offset_frames, offset_ms, score, matches, total, gradient, dt,
            divergence_note));
        landscapes.push_back({pct, std::move(slide.scores), std::move(slide.match_counts), best_pos, tgt_window_start,
                              src_start, divergence_frames});
    }

    const double dt_total = now() - t_total_start;
    if (backend.cleanup) backend.cleanup();

    if (results.empty()) {
        log.warn(Msg::FrameMatchFallback, "No valid positions — falling back to audio correlation");
        return give_up("fallback-no-valid-positions");
    }

    // ---- the vote ----
    std::vector<int64_t> offsets_f;
    std::vector<int64_t> index_offsets_f;
    std::vector<double> scores_list;
    std::vector<double> gradients;
    std::set<int64_t> divergences; // of the places whose real times could be read
    int64_t positions_pts_based = 0;
    for (const MatchPosition &r : results) {
        offsets_f.push_back(r.offset_frames);
        index_offsets_f.push_back(r.index_offset_frames);
        scores_list.push_back(r.score);
        gradients.push_back(r.gradient);
        if (r.pts_based) {
            divergences.insert(r.divergence_frames);
            positions_pts_based++;
        }
    }
    const auto [consensus_frames, consensus_count] = most_common(offsets_f);
    const double consensus_ms = static_cast<double>(consensus_frames) * src_frame_dur_ms;
    const int64_t count = static_cast<int64_t>(results.size());

    // how the answer by frame numbers stands to the answer by time
    const int64_t index_consensus_frames = most_common(index_offsets_f).first;
    const int64_t timeline_correction_frames = consensus_frames - index_consensus_frames;
    const bool timeline_correction_applied = timeline_correction_frames != 0;
    const bool divergence_inconsistent = divergences.size() > 1;

    const double consensus_ratio = static_cast<double>(consensus_count) / static_cast<double>(count);
    const double mean_score = np::mean(scores_list);
    const double min_score = *std::min_element(scores_list.begin(), scores_list.end());
    const double max_score = *std::max_element(scores_list.begin(), scores_list.end());
    const double mean_gradient = np::mean(gradients);
    const std::string confidence = consensus_ratio >= 0.9 && mean_score >= 0.98   ? "HIGH"
                                   : consensus_ratio >= 0.7 && mean_score >= 0.95 ? "MEDIUM"
                                                                                  : "LOW";

    log.info("═══════════════════════════════════════");
    log.info("RESULTS SUMMARY");
    log.info("═══════════════════════════════════════");
    log.info(std::format("Consensus: {:+d}f = {:+.1f}ms ({}/{} positions)", consensus_frames, consensus_ms,
                         consensus_count, count));

    // one line on the timeline in every case, so "normal" is said, not left out
    if (timeline_correction_applied) {
        log.warn(Msg::FrameMatchTimeline,
                 std::format("⚠ TIMELINE GAP CORRECTION APPLIED: frame-index match was {:+d}f ({:+.1f}ms) but real "
                             "timestamps give {:+d}f ({:+.1f}ms)",
                             index_consensus_frames, static_cast<double>(index_consensus_frames) * src_frame_dur_ms,
                             consensus_frames, consensus_ms));
        log.info("  A container has dropped/extra frame slots; the wall-clock (timestamp) offset is authoritative for "
                 "subtitles.");
    } else if (positions_pts_based == count) {
        log.info("Timeline check: OK — frame-index and wall-clock offsets agree at all positions");
    }
    if (positions_pts_based < count)
        log.warn(Msg::FrameMatchTimeline,
                 std::format("⚠ Timeline check: {}/{} position(s) had no timestamps and used frame-index math",
                             count - positions_pts_based, count));
    if (divergence_inconsistent) {
        std::string list;
        for (const int64_t d : divergences) list += (list.empty() ? "" : ", ") + std::to_string(d);
        log.warn(Msg::FrameMatchTimeline, std::format("⚠ Timeline divergence is INCONSISTENT across positions ([{}]) — "
                                                      "possible mid-file timestamp anomaly; verify output manually",
                                                      list));
    }
    log.info(std::format("Mean score: {:.4f}, Range: [{:.4f}, {:.4f}]", mean_score, min_score, max_score));
    log.info(std::format("Mean gradient: {:.4f}/frame", mean_gradient));
    log.info(std::format("Confidence: {}", confidence));
    log.info(std::format("Audio correlation: {:+.3f}ms", pure_correlation_ms));

    const double diff_ms = consensus_ms - pure_correlation_ms;
    log.info(std::format("Difference from audio: {:+.1f}ms ({:+.1f} frames)", diff_ms, diff_ms / src_frame_dur_ms));
    if (std::fabs(diff_ms) > src_frame_dur_ms / 2) log.info("VIDEO OFFSET DIFFERS FROM AUDIO CORRELATION");
    log.info(std::format("Total time: {:.1f}s ({:.1f}s/position)", dt_total, dt_total / static_cast<double>(count)));
    log.info("─────────────────────────────────────");

    // the scores around the peak, for the first three places
    for (size_t l = 0; l < landscapes.size() && l < 3; l++) {
        const MatchLandscape &land = landscapes[l];
        const int64_t slides = static_cast<int64_t>(land.scores.size());
        const int64_t best_off_f = labelled_offset(land, land.best_pos, pts_delta_frames);
        log.info(std::format("  Landscape {:.0f}%: peak {:+d}f ({:+.1f}ms) score={:.4f}", land.position_pct, best_off_f,
                             static_cast<double>(best_off_f) * src_frame_dur_ms,
                             land.scores[static_cast<size_t>(land.best_pos)]));
        for (int64_t delta = -5; delta <= 5; delta++) {
            const int64_t pos = land.best_pos + delta;
            if (pos < 0 || pos >= slides) continue;
            const int64_t off_f = labelled_offset(land, pos, pts_delta_frames);
            log.info(std::format("    {:+4d}f ({:+7.1f}ms): {:.4f}{}", off_f,
                                 static_cast<double>(off_f) * src_frame_dur_ms, land.scores[static_cast<size_t>(pos)],
                                 delta == 0 ? " ★" : ""));
        }
    }
    log.info("─────────────────────────────────────");

    FrameMatchResult match;
    match.reason = "sliding-matched";
    match.backend = backend.name;
    match.backend_display_name = backend.display_name;
    match.audio_correlation_ms = pure_correlation_ms;
    match.video_offset_ms = consensus_ms;
    match.frame_offset = consensus_frames;
    match.final_offset_ms = consensus_ms + global_shift_ms;
    match.confidence = confidence;
    match.consensus_count = consensus_count;
    match.num_positions = count;
    match.mean_score = mean_score;
    match.min_score = min_score;
    match.mean_gradient = mean_gradient;
    match.source_fps = src_fps;
    match.target_fps = tgt_fps;
    match.total_time_s = dt_total;
    match.positions = std::move(results);
    match.pts_correction_applied = pts_correction_applied;
    match.src_start_pts_s = src_start_pts_s;
    match.tgt_start_pts_s = tgt_start_pts_s;
    match.pts_delta_s = pts_delta_s;
    match.pts_delta_frames = pts_delta_frames;
    match.timeline_src = src_probe;
    match.timeline_tgt = tgt_probe;
    match.timeline_correction_applied = timeline_correction_applied;
    match.timeline_correction_frames = timeline_correction_frames;
    match.timeline_divergence_inconsistent = divergence_inconsistent;
    match.index_consensus_frames = index_consensus_frames;
    match.positions_pts_based = positions_pts_based;
    match.landscapes = std::move(landscapes);

    // ---- the report ----
    if (!inputs.debug_folder.empty()) {
        // source_key.replace(" ", "") if source_key else "unknown"
        std::string key = inputs.source_key.empty() ? std::string("unknown") : inputs.source_key;
        std::erase(key, ' ');
        const std::string path =
            py::path_join(inputs.debug_folder,
                          std::format("{}_{}_{}_sliding.txt", py::path_stem(inputs.target_video), key, backend.name));
        std::error_code failed;
        std::filesystem::create_directories(inputs.debug_folder, failed);
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << frame_match_report(inputs, match, src_frame_dur_ms);
        out.close();
        if (failed || !out) {
            log.warn(Msg::FrameMatchReportFailed, std::format("WARNING: Failed to write debug report: {}", path));
        } else {
            match.report_path = path;
            log.info(std::format("Debug report saved: {}", path));
        }
    }

    log.info(std::format("Video-verified offset: {:+.3f}ms ({})", match.video_offset_ms, backend.name));
    if (pts_correction_applied)
        log.info(std::format("  (wall-clock; raw frame-index match included {:+d}f / {:+.1f}ms of PTS label offset "
                             "which has been removed)",
                             pts_delta_frames, pts_delta_s * 1000));
    log.info(std::format("+ Global shift: {:+.3f}ms", global_shift_ms));
    log.info(std::format("= Final offset: {:+.3f}ms", match.final_offset_ms));
    log.info("═══════════════════════════════════════");

    match.log = std::move(notes);
    return match;
}

std::string frame_match_report(const MatchInputs &inputs, const FrameMatchResult &match, double src_frame_dur_ms) {
    std::vector<std::string> lines;
    const std::string heavy(80, '=');
    const std::string light(80, '-');
    lines.push_back(heavy);
    lines.push_back("SLIDING-WINDOW FEATURE MATCHING DEBUG REPORT");
    lines.push_back(heavy);
    lines.push_back(std::format("Backend: {} ({})", match.backend_display_name, match.backend));
    lines.push_back(std::format("Source: {}", inputs.source_video));
    lines.push_back(std::format("Target: {}", inputs.target_video));
    lines.push_back(std::format("Source FPS: {:.3f}", match.source_fps.value_or(0)));
    lines.push_back(std::format("Target FPS: {:.3f}", match.target_fps.value_or(0)));
    lines.push_back(std::format("Frame duration: {:.2f}ms", src_frame_dur_ms));
    lines.push_back(std::format("Audio correlation: {:+.3f}ms", match.audio_correlation_ms));
    if (match.pts_delta_frames != 0)
        lines.push_back(std::format("PTS delta correction applied: {:+d} frames", match.pts_delta_frames));
    lines.push_back("");

    // the check of frame numbers against times, so the report can be read without the job's log
    lines.push_back(light);
    lines.push_back("TIMELINE INTEGRITY (frame-index <-> wall-clock)");
    lines.push_back(light);
    for (const auto &[label, probe] : {std::pair<const char *, const TimelineProbe &>{"Source", match.timeline_src},
                                       {"Target", match.timeline_tgt}}) {
        if (!probe.ok) {
            lines.push_back(std::format("  {}: UNVERIFIED (container timestamps unavailable)", label));
        } else if (*probe.ok) {
            lines.push_back(std::format("  {}: OK (no pts gaps)", label));
        } else {
            const std::string where = probe.first_divergence_time_s
                                          ? std::format(" — first gap at ~{:.3f}s (frame index {})",
                                                        *probe.first_divergence_time_s, *probe.first_divergence_index)
                                          : std::string();
            lines.push_back(std::format("  {}: {} {} frame slot(s){}", label, std::abs(probe.missing_slots),
                                        probe.missing_slots > 0 ? "missing" : "extra", where));
        }
    }
    const double consensus_ms = match.video_offset_ms;
    if (match.timeline_correction_frames != 0) {
        lines.push_back(std::format("  GAP CORRECTION APPLIED: frame-index consensus was {:+d}f ({:+.1f}ms); real "
                                    "timestamps give {:+d}f ({:+.1f}ms)",
                                    match.index_consensus_frames,
                                    static_cast<double>(match.index_consensus_frames) * src_frame_dur_ms,
                                    match.frame_offset, consensus_ms));
        lines.push_back("  Offsets below are wall-clock (timestamp-based) values — authoritative for subtitles.");
    } else {
        lines.push_back("  No correction needed: frame-index and wall-clock offsets agree.");
    }
    lines.push_back("");
    lines.push_back(std::format("RESULT: {:+d}f = {:+.1f}ms ({}/{} consensus)", match.frame_offset, consensus_ms,
                                match.consensus_count, match.positions.size()));
    lines.push_back(std::format("Confidence: {}", match.confidence));
    lines.push_back(std::format("Mean score: {:.4f}", match.mean_score));
    lines.push_back(std::format("Total time: {:.1f}s", match.total_time_s));
    lines.push_back("");

    lines.push_back(light);
    lines.push_back("PER-POSITION RESULTS");
    lines.push_back(light);
    for (const MatchPosition &r : match.positions) {
        const std::string note = r.divergence_frames != 0
                                     ? std::format(" [gap-corrected from index {:+d}f]", r.index_offset_frames)
                                     : (r.pts_based ? "" : " [index-math]");
        lines.push_back(std::format(
            "  {:5.1f}% @{:6d}f: offset={:+4d}f ({:+8.1f}ms) score={:.4f} match={}/{} grad={:.4f}/f ({:.1f}s){}",
            r.position_pct, r.src_start, r.offset_frames, r.offset_ms, r.score, r.matches, r.total, r.gradient,
            r.time_s, note));
    }
    lines.push_back("");

    lines.push_back(light);
    lines.push_back("SCORE LANDSCAPES (all positions)");
    lines.push_back(light);
    for (const MatchLandscape &land : match.landscapes) {
        const int64_t slides = static_cast<int64_t>(land.scores.size());
        const int64_t best_off_f = labelled_offset(land, land.best_pos, match.pts_delta_frames);
        lines.push_back("");
        lines.push_back(std::format("  Position {:.0f}% (src={}) — peak: {:+d}f ({:+.1f}ms) score={:.4f}",
                                    land.position_pct, land.src_start, best_off_f,
                                    static_cast<double>(best_off_f) * src_frame_dur_ms,
                                    land.scores[static_cast<size_t>(land.best_pos)]));
        for (int64_t delta = -15; delta <= 15; delta++) {
            const int64_t pos = land.best_pos + delta;
            if (pos < 0 || pos >= slides) continue;
            const int64_t off_f = labelled_offset(land, pos, match.pts_delta_frames);
            const double score = land.scores[static_cast<size_t>(pos)];
            // a bar as long as the score is above 0.3
            const double bar_value = std::max(0.0, (score - 0.3) * 60);
            std::string bar;
            for (int64_t b = 0; b < static_cast<int64_t>(bar_value); b++) bar += "█";
            lines.push_back(std::format("    {:+4d}f ({:+7.1f}ms): {:.4f} {}{}", off_f,
                                        static_cast<double>(off_f) * src_frame_dur_ms, score, bar,
                                        delta == 0 ? " ★" : ""));
        }
    }
    std::string text;
    for (size_t i = 0; i < lines.size(); i++) text += (i ? "\n" : "") + lines[i];
    return text;
}

bool wants_cross_check(const FrameMatchResult &primary, const std::string &primary_backend,
                       const std::string &cross_backend, std::vector<Note> &log) {
    if (primary.reason.starts_with("fallback")) {
        log.push_back({LogLevel::Warning, Msg::FrameMatchFallback,
                       std::format("[VideoVerified] ⚠ Video verification FAILED ({}) — using audio-only correlation; "
                                   "skipping cross-check",
                                   primary.reason)});
        return false;
    }
    if (cross_backend == "none" || cross_backend == primary_backend) return false;
    log.push_back(
        {LogLevel::Info, Msg::None,
         std::format("[VideoVerified] Cross-check enabled — running second pass with backend={}", cross_backend)});
    return true;
}

CrossCheck cross_check(const FrameMatchResult &primary, const FrameMatchResult &cross,
                       const std::string &primary_backend, const std::string &cross_backend, int64_t tolerance_frames,
                       std::vector<Note> &log) {
    CrossCheck out;
    out.backend = cross_backend;
    out.offset_ms = cross.final_offset_ms;
    out.tolerance_frames = tolerance_frames;
    out.failed = cross.reason.starts_with("fallback");
    out.failed_reason = out.failed ? cross.reason : std::string();
    out.diff_frames = std::numeric_limits<double>::quiet_NaN();
    // float(details.get("source_fps", 23.976) or 23.976)
    double src_fps = primary.source_fps.value_or(23.976);
    if (src_fps == 0) src_fps = 23.976;
    if (!out.failed && src_fps > 0) {
        const double frame_dur_ms = 1000.0 / src_fps;
        out.diff_frames = std::fabs(primary.final_offset_ms - cross.final_offset_ms) / frame_dur_ms;
        out.agreed = out.diff_frames <= static_cast<double>(tolerance_frames);
    }
    if (out.failed) {
        log.push_back(
            {LogLevel::Warning, Msg::FrameMatchCrossCheck,
             std::format("[VideoVerified] ⚠ Cross-check backend {} FAILED ({}) — primary result stands unconfirmed",
                         cross_backend, cross.reason.empty() ? "no result" : cross.reason)});
    } else if (!out.agreed) {
        log.push_back({LogLevel::Warning, Msg::FrameMatchCrossCheck,
                       std::format("[VideoVerified] ⚠ Cross-check disagreement: primary={} {:+.1f}ms vs cross={} {}ms "
                                   "(diff={:.1f} frames, tolerance={})",
                                   primary_backend, primary.final_offset_ms, cross_backend,
                                   py::repr_float(cross.final_offset_ms), out.diff_frames, tolerance_frames)});
    } else {
        log.push_back(
            {LogLevel::Info, Msg::None,
             std::format("[VideoVerified] ✓ Cross-check agreed: both backends within {} frame(s)", tolerance_frames)});
    }
    return out;
}

std::string frame_match_skip(const std::string &codec_name, const std::string &content_type) {
    if (codec_name == "mpeg2video" || codec_name == "mpeg1video") return "MPEG-2";
    if (content_type == "interlaced") return "interlaced";
    return "";
}

} // namespace vsg::analysis
