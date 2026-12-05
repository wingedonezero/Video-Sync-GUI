// VideoDiff: the delay between two videos from the pictures themselves.
// Port of the Python app's python/vsg_core/analysis/videodiff.py.
//
// Every frame of both videos is shrunk to 32 x 32 grey pixels (ffmpeg) and
// reduced to a 64-bit fingerprint (a difference hash: which of two
// neighbouring patches is the brighter). Frames of the two videos whose
// fingerprints differ in few bits are taken as the same picture; the delay
// is the difference of their times that most pairs agree on (RANSAC: try the
// difference of one pair picked at random, count the pairs within reach of
// it, 2,000 times over, then average the best set).
//
// Split so that everything after the frames are read can be run and tested
// on its own: extract_frame_hashes reads a video, analyze_frames does the
// rest.

#ifndef VSG_ANALYSIS_VIDEODIFF_H
#define VSG_ANALYSIS_VIDEODIFF_H

#include <atomic>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "analysis/note.h"
#include "base/error.h"
#include "base/types.h"
#include "media/run_tool.h"

namespace vsg::analysis {

// The settings VideoDiff reads, under the Python app's names and defaults.
struct VideoDiffSettings {
    double videodiff_sample_fps = 0;              // frames looked at per second; 0: every frame
    int64_t videodiff_match_threshold = 5;        // bits two fingerprints may differ in
    int64_t videodiff_min_matches = 50;           // fewer matched frames than this is a failure
    double videodiff_inlier_threshold_ms = 100.0; // how far a pair may be from the delay tried and still count
};

inline constexpr int kHashFrameSide = 32; // the frames are shrunk to this many pixels a side

// The fingerprint of one 32 x 32 grey frame (1,024 bytes, row by row): the
// frame averaged down to 8 rows of 9 patches; bit r * 8 + c is set when the
// patch right of (r, c) is the brighter one.
uint64_t dhash(std::span<const uint8_t> frame);

// ffmpeg's arguments for a video's frames as 32 x 32 grey pictures at fps
// frames per second, one after the other on its standard output.
std::vector<std::string> frame_command(const std::string &ffmpeg, const std::string &video, double fps);

struct FrameHashes {
    std::vector<uint64_t> hashes;
    std::vector<double> timestamps_ms; // frame number times the frame length
    std::vector<Note> log;
};

// A video's own frame rate, as the Python app's _probe_fps finds it: ffprobe
// is asked for the first video stream's r_frame_rate ("24000/1001") and the
// two numbers are divided. When that line is anything else the rate is taken
// to be 23.976, without a word. That includes a line with a comma after it,
// which is what ffprobe prints for a stream that carries side data
// ("30000/1001,"): such a video is read at 23.976 whatever its rate is.
inline constexpr double kFallbackFps = 23.976;
std::vector<std::string> probe_fps_command(const std::string &ffprobe, const std::string &video);
double parse_probe_fps(std::string_view ffprobe_output);
double probe_fps(const std::string &video, const std::string &ffprobe, const media::ToolLogOptions &log,
                 const std::atomic<bool> *cancel = nullptr);

// Reads a video's frames. sample_fps above 0: that many frames per second;
// otherwise every frame, at native_fps (probe_fps). A failing ffmpeg is a
// warning: what it gave before is used.
// extracting_note is the line to log before the read starts (the tool runner
// logs ffmpeg's command as it runs); the result's log holds what follows.
Note extracting_note(const std::string &video, double sample_fps, double native_fps);
FrameHashes extract_frame_hashes(const std::string &video, double sample_fps, double native_fps,
                                 const std::string &ffmpeg, const std::atomic<bool> *cancel = nullptr);

// A frame of the reference and the frame of the target taken as the same picture.
struct FrameMatch {
    double ref_ms = 0;
    double target_ms = 0;
};

// For each target frame in order, the reference frame not yet taken whose
// fingerprint is nearest (at most max_hamming bits apart). Among reference
// frames equally near, the earliest: the Python app takes whichever numpy's
// sort happens to put first, which is not a fixed rule (it differs between
// CPUs).
std::vector<FrameMatch> match_frames(std::span<const uint64_t> ref_hashes, std::span<const double> ref_ms,
                                     std::span<const uint64_t> target_hashes, std::span<const double> target_ms,
                                     int64_t max_hamming);

struct RansacOffset {
    double offset_ms = 0;        // reference time minus target time
    std::vector<bool> inliers;   // per match: within reach of the offset
    double mean_residual_ms = 0; // how far the inliers are from it, on average
};
RansacOffset ransac_offset(std::span<const FrameMatch> matches, int64_t iterations, double inlier_threshold_ms);

// The inliers' distance from the offset grows or shrinks with time (their
// correlation is beyond 0.7): the videos run at different speeds.
bool detect_speed_drift(std::span<const FrameMatch> matches, const std::vector<bool> &inliers, double offset_ms);

struct VideoDiffResult {
    Ms offset{0};             // for mkvmerge
    double raw_offset_ms = 0; // unrounded
    int64_t matched_frames = 0;
    int64_t inlier_count = 0;
    double inlier_ratio = 0;
    double mean_residual_ms = 0;
    std::string confidence; // "HIGH", "MEDIUM", "LOW"
    int64_t ref_frames_extracted = 0;
    int64_t target_frames_extracted = 0;
    bool speed_drift_detected = false;
};

// The lines that open a run, before the frames are read.
std::vector<Note> videodiff_intro(const VideoDiffSettings &settings);

// Everything after the frames are read. The lines for the log are added to
// log, also when it fails. ref_path and target_path are for the error's
// words. VideoDiffNoFrames when a video gave none, VideoDiffTooFewMatches
// when fewer frames matched than the settings ask.
Result<VideoDiffResult> analyze_frames(const FrameHashes &ref, const FrameHashes &target,
                                       const VideoDiffSettings &settings, const std::string &ref_path,
                                       const std::string &target_path, std::vector<Note> &log);

} // namespace vsg::analysis

#endif
