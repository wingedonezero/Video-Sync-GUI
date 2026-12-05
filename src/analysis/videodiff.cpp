#include "analysis/videodiff.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <format>
#include <unordered_map>

#include "analysis/diagnosis.h"
#include "base/npmath.h"
#include "base/nprandom.h"
#include "base/pytext.h"
#include "media/stream_tool.h"

namespace vsg::analysis {

namespace {

Note info(std::string text) {
    return {LogLevel::Info, Msg::None, std::move(text)};
}

const std::string kRule(60, '=');

} // namespace

uint64_t dhash(std::span<const uint8_t> frame) {
    constexpr int side = kHashFrameSide, rows = 8, cols = 9;
    // The frame averaged into 8 x 9 patches. The patches' edges are where
    // Python's int(i * 32 / 9) puts them; the mean is kept as a 32-bit float.
    float patch[rows][cols];
    const double block_h = static_cast<double>(side) / rows, block_w = static_cast<double>(side) / cols;
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            const int r0 = static_cast<int>(r * block_h), r1 = static_cast<int>((r + 1) * block_h);
            const int c0 = static_cast<int>(c * block_w), c1 = static_cast<int>((c + 1) * block_w);
            int64_t sum = 0;
            for (int y = r0; y < r1; y++)
                for (int x = c0; x < c1; x++) sum += frame[static_cast<size_t>(y * side + x)];
            patch[r][c] = static_cast<float>(static_cast<double>(sum) / static_cast<double>((r1 - r0) * (c1 - c0)));
        }
    }
    uint64_t hash = 0;
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < cols - 1; c++)
            if (patch[r][c + 1] > patch[r][c]) hash |= uint64_t{1} << (r * 8 + c);
    return hash;
}

std::vector<std::string> frame_command(const std::string &ffmpeg, const std::string &video, double fps) {
    return {
        ffmpeg,
        "-i",
        video,
        "-vf",
        std::format("fps={},scale={}:{}:flags=area,format=gray", py::repr_float(fps), kHashFrameSide, kHashFrameSide),
        "-f",
        "rawvideo",
        "-pix_fmt",
        "gray",
        "-v",
        "error",
        "-nostdin",
        "pipe:1"};
}

std::vector<std::string> probe_fps_command(const std::string &ffprobe, const std::string &video) {
    return {ffprobe, "-v",      "error", "-select_streams", "v:0", "-show_entries", "stream=r_frame_rate",
            "-of",   "csv=p=0", video};
}

namespace {

// float(text) for what ffprobe can print here: digits, with a fraction or an
// exponent, spaces around them allowed. Empty for anything else.
bool to_float(std::string_view text, double &out) {
    const std::string stripped = py::strip(text);
    std::string_view s = stripped;
    if (!s.empty() && s.front() == '+') s.remove_prefix(1);
    if (s.empty() || !(s.front() == '-' || s.front() == '.' || (s.front() >= '0' && s.front() <= '9'))) return false;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc() && end == s.data() + s.size();
}

} // namespace

double parse_probe_fps(std::string_view ffprobe_output) {
    const std::string rate = py::strip(ffprobe_output);
    const size_t slash = rate.find('/');
    double value = 0;
    if (slash == std::string::npos) return to_float(rate, value) ? value : kFallbackFps;
    // exactly two numbers around one slash; a second slash, a comma, or a zero below the line is no rate
    double num = 0, den = 0;
    if (rate.find('/', slash + 1) != std::string::npos || !to_float(std::string_view(rate).substr(0, slash), num) ||
        !to_float(std::string_view(rate).substr(slash + 1), den) || den == 0)
        return kFallbackFps;
    return num / den;
}

double probe_fps(const std::string &video, const std::string &ffprobe, const media::ToolLogOptions &log,
                 const std::atomic<bool> *cancel) {
    const auto printed = media::run_tool(probe_fps_command(ffprobe, video), log, cancel);
    const double fps = printed ? parse_probe_fps(*printed) : kFallbackFps;
    // (a rate of nothing would stop the Python app with a division by zero; the stand-in is used)
    return fps > 0 && std::isfinite(fps) ? fps : kFallbackFps;
}

Note extracting_note(const std::string &video, double sample_fps, double native_fps) {
    return info(sample_fps <= 0 ? std::format("[VideoDiff] Extracting at native rate ({:.3f}fps) from: {}", native_fps,
                                              py::path_name(video))
                                : std::format("[VideoDiff] Extracting frames at {}fps from: {}",
                                              py::repr_float(sample_fps), py::path_name(video)));
}

FrameHashes extract_frame_hashes(const std::string &video, double sample_fps, double native_fps,
                                 const std::string &ffmpeg, const std::atomic<bool> *cancel) {
    FrameHashes out;
    // (at the video's own rate the fps filter still runs: it evens out
    // uneven frame times and drops the repeated frames of a pulldown)
    const double fps = sample_fps <= 0 ? native_fps : sample_fps;
    const size_t frame_size = static_cast<size_t>(kHashFrameSide) * kHashFrameSide;
    const double ms_per_frame = 1000.0 / fps;
    std::vector<uint8_t> pending;
    const auto ran = media::run_tool_bytes(
        frame_command(ffmpeg, video, fps),
        [&](std::span<const uint8_t> bytes) {
            pending.insert(pending.end(), bytes.begin(), bytes.end());
            size_t at = 0;
            for (; at + frame_size <= pending.size(); at += frame_size) {
                out.timestamps_ms.push_back(static_cast<double>(out.hashes.size()) * ms_per_frame);
                out.hashes.push_back(dhash(std::span<const uint8_t>(pending).subspan(at, frame_size)));
            }
            pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(at));
        },
        cancel);
    // (the tool runner has logged what ffmpeg wrote and how it ended)
    if (!ran)
        out.log.push_back({LogLevel::Warning, Msg::VideoDiffExtractWarning,
                           std::format("[VideoDiff] ffmpeg warning: {}", ran.error().text)});
    const double duration_s = fps > 0 ? static_cast<double>(out.hashes.size()) / fps : 0.0;
    out.log.push_back(info(std::format("[VideoDiff] Extracted {} frames ({:.1f}s)", out.hashes.size(), duration_s)));
    return out;
}

std::vector<FrameMatch> match_frames(std::span<const uint64_t> ref_hashes, std::span<const double> ref_ms,
                                     std::span<const uint64_t> target_hashes, std::span<const double> target_ms,
                                     int64_t max_hamming) {
    // the reference frames by fingerprint, for the common case of an identical frame
    std::unordered_map<uint64_t, std::vector<size_t>> same;
    for (size_t i = 0; i < ref_hashes.size(); i++) same[ref_hashes[i]].push_back(i);
    std::vector<bool> used(ref_hashes.size(), false);
    std::vector<FrameMatch> matches;
    for (size_t t = 0; t < target_hashes.size(); t++) {
        const uint64_t hash = target_hashes[t];
        int64_t best_distance = max_hamming + 1;
        size_t best = ref_hashes.size();
        if (const auto found = same.find(hash); found != same.end()) {
            for (size_t r : found->second)
                if (!used[r]) {
                    best_distance = 0;
                    best = r;
                    break;
                }
        }
        if (best == ref_hashes.size()) {
            // the nearest reference frame not taken; the earliest of equals
            for (size_t r = 0; r < ref_hashes.size(); r++) {
                if (used[r]) continue;
                const int64_t distance = std::popcount(ref_hashes[r] ^ hash);
                if (distance < best_distance) best_distance = distance, best = r;
            }
        }
        if (best != ref_hashes.size() && best_distance <= max_hamming) {
            matches.push_back({ref_ms[best], target_ms[t]});
            used[best] = true;
        }
    }
    return matches;
}

RansacOffset ransac_offset(std::span<const FrameMatch> matches, int64_t iterations, double inlier_threshold_ms) {
    RansacOffset out;
    const size_t n = matches.size();
    if (n == 0) return out;
    std::vector<double> offsets(n);
    for (size_t i = 0; i < n; i++) offsets[i] = matches[i].ref_ms - matches[i].target_ms;
    out.inliers.assign(n, false);
    int64_t best_count = 0;
    np::Generator random(42); // the Python app's fixed seed: the same picks every run
    std::vector<bool> inliers(n);
    for (int64_t it = 0; it < iterations; it++) {
        const double candidate = offsets[static_cast<size_t>(random.integers(0, static_cast<int64_t>(n)))];
        int64_t count = 0;
        for (size_t i = 0; i < n; i++) {
            inliers[i] = std::fabs(offsets[i] - candidate) < inlier_threshold_ms;
            count += inliers[i];
        }
        if (count > best_count) best_count = count, out.inliers = inliers;
    }
    if (best_count > 0) {
        std::vector<double> kept;
        for (size_t i = 0; i < n; i++)
            if (out.inliers[i]) kept.push_back(offsets[i]);
        out.offset_ms = np::mean(kept);
        for (double &v : kept) v = std::fabs(v - out.offset_ms);
        out.mean_residual_ms = np::mean(kept);
    }
    return out;
}

bool detect_speed_drift(std::span<const FrameMatch> matches, const std::vector<bool> &inliers, double offset_ms) {
    std::vector<double> times, residuals;
    for (size_t i = 0; i < matches.size(); i++) {
        if (!inliers[i]) continue;
        times.push_back(matches[i].ref_ms);
        residuals.push_back((matches[i].ref_ms - matches[i].target_ms) - offset_ms);
    }
    if (times.size() < 20) return false;
    if (np::std(residuals) == 0.0) return false; // every pair the same distance out: nothing to correlate
    return std::fabs(correlation(times, residuals)) > 0.7;
}

std::vector<Note> videodiff_intro(const VideoDiffSettings &settings) {
    const std::string rate =
        settings.videodiff_sample_fps <= 0 ? "native" : py::repr_float(settings.videodiff_sample_fps) + "fps";
    return {info(kRule), info("[VideoDiff] Starting native frame-based analysis"), info(kRule),
            info(std::format("\n[VideoDiff] Step 1: Frame extraction (sample rate: {})", rate))};
}

Result<VideoDiffResult> analyze_frames(const FrameHashes &ref, const FrameHashes &target,
                                       const VideoDiffSettings &settings, const std::string &ref_path,
                                       const std::string &target_path, std::vector<Note> &log) {
    if (ref.hashes.empty())
        return fail(Msg::VideoDiffNoFrames,
                    std::format("[VideoDiff] No frames extracted from reference: {}", ref_path));
    if (target.hashes.empty())
        return fail(Msg::VideoDiffNoFrames,
                    std::format("[VideoDiff] No frames extracted from target: {}", target_path));
    const int64_t max_hamming = settings.videodiff_match_threshold;
    log.push_back(info(std::format("\n[VideoDiff] Step 2: Frame matching (max hamming distance: {})", max_hamming)));
    const std::vector<FrameMatch> matches =
        match_frames(ref.hashes, ref.timestamps_ms, target.hashes, target.timestamps_ms, max_hamming);
    log.push_back(
        info(std::format("[VideoDiff] Matched {} frame pairs (threshold ≤{} bits)", matches.size(), max_hamming)));
    const int64_t matched = static_cast<int64_t>(matches.size());
    const int64_t ref_frames = static_cast<int64_t>(ref.hashes.size()),
                  target_frames = static_cast<int64_t>(target.hashes.size());
    if (matched < settings.videodiff_min_matches)
        return fail(Msg::VideoDiffTooFewMatches,
                    std::format("[VideoDiff] Insufficient frame matches: {} (minimum: {})\n"
                                "  Reference frames: {}\n"
                                "  Target frames: {}\n"
                                "  Match threshold: {} bits\n\n"
                                "Possible causes:\n"
                                "  - Videos are not from the same source material\n"
                                "  - Heavy cropping or aspect ratio differences\n"
                                "  - Extreme color grading or processing differences\n\n"
                                "Solutions:\n"
                                "  - Increase 'VideoDiff Match Threshold' in settings\n"
                                "  - Try Audio Correlation mode instead\n"
                                "  - Verify the files are different versions of the same content",
                                matched, settings.videodiff_min_matches, ref_frames, target_frames, max_hamming));

    log.push_back(info(std::format("\n[VideoDiff] Step 3: RANSAC offset estimation (inlier threshold: {:.0f}ms)",
                                   settings.videodiff_inlier_threshold_ms)));
    const RansacOffset fit = ransac_offset(matches, 2000, settings.videodiff_inlier_threshold_ms);
    VideoDiffResult r;
    r.inlier_count = std::count(fit.inliers.begin(), fit.inliers.end(), true);
    r.inlier_ratio = matched > 0 ? py::int_true_divide(r.inlier_count, matched) : 0.0;
    r.raw_offset_ms = fit.offset_ms;
    r.offset = Ms{py::round_half_even(fit.offset_ms)};
    r.matched_frames = matched;
    r.mean_residual_ms = fit.mean_residual_ms;
    r.ref_frames_extracted = ref_frames;
    r.target_frames_extracted = target_frames;
    r.speed_drift_detected = detect_speed_drift(matches, fit.inliers, fit.offset_ms);
    r.confidence = r.inlier_count >= 100 && r.inlier_ratio >= 0.85 && r.mean_residual_ms < 30.0  ? "HIGH"
                   : r.inlier_count >= 50 && r.inlier_ratio >= 0.70 && r.mean_residual_ms < 50.0 ? "MEDIUM"
                                                                                                 : "LOW";

    const int64_t fewer = std::min(ref_frames, target_frames);
    log.push_back(info("\n" + kRule));
    log.push_back(info("[VideoDiff] RESULTS"));
    log.push_back(info(kRule));
    log.push_back(info(std::format("  Offset: {}ms (raw: {:.3f}ms)", r.offset.value, r.raw_offset_ms)));
    log.push_back(info(
        std::format("  Matched frames: {} / {} ({:.1f}%)", matched, fewer, py::int_true_divide(matched, fewer) * 100)));
    log.push_back(info(std::format("  Inliers: {} / {} ({:.1f}%)", r.inlier_count, matched, r.inlier_ratio * 100)));
    log.push_back(info(std::format("  Mean residual: {:.1f}ms", r.mean_residual_ms)));
    log.push_back(info(std::format("  Confidence: {}", r.confidence)));
    if (r.speed_drift_detected)
        log.push_back(info(
            "  WARNING: Speed drift detected - videos may have different frame rates (e.g. PAL vs NTSC). Offset is "
            "still valid but timing may drift over the duration of the video."));
    log.push_back(info(kRule));
    return r;
}

} // namespace vsg::analysis
