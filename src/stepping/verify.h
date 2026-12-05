// The two checks of a stepping correction against Source 1.
//
// Each cut by itself (port of
// python/vsg_core/correction/stepping/verify_splices.py and of the lines
// run.py writes for what it finds): one-second windows of the source 5, 3
// and 1 seconds before a cut must line up with Source 1 at the delay before
// it, and windows 1, 3 and 5 seconds after it at the delay after it. A
// window lines up when the lag of the best match within 50 ms is under 3 ms
// and the match is over 30 %. A window that does not, and matches over
// 10 %, is a failure of its side; a window that matches under that says
// nothing. Failures are reported; they stop nothing.
//
// And the trial track as a whole (port of
// python/vsg_core/correction/stepping/qa_check.py's verdict and of
// assemble_check_track in audio_assembly.py): the source's audio with the
// edits made, correlated against Source 1 window by window as the analysis
// does. Only when enough windows match, their median delay is near 0 and
// they do not scatter, does the correction go ahead.
//
// A window's match here is the plain sum of products at every lag. The
// Python code takes it through a Fourier transform (scipy), whose sums
// differ in digits far past those logged; where a signal's samples are
// whole numbers small enough to add exactly, the two agree.

#ifndef VSG_STEPPING_VERIFY_H
#define VSG_STEPPING_VERIFY_H

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "analysis/delay_selection.h"
#include "base/error.h"
#include "stepping/types.h"

namespace vsg::stepping {

// The lag (ms) at which w2 best matches w1 within search_radius_s either
// way, and how good the match is (0 to 100; 100: the same signal). Windows
// of one length. (0, 0) for empty windows.
struct LagResult {
    double lag_ms = 0;
    double conf_pct = 0;
};
LagResult xcorr_lag(std::span<const double> w1, std::span<const double> w2, int64_t sample_rate,
                    double search_radius_s = 0.05);

// One window of the source at src2_time_s against Source 1 at that time
// plus offset_ms. Nothing when either audio does not reach that far.
struct WindowCheck {
    double time_s = 0;
    double lag_ms = 0;
    double conf_pct = 0;
    bool passed = false;
};
std::optional<WindowCheck> check_window(std::span<const float> ref_pcm, std::span<const int32_t> src2_pcm,
                                        int64_t sample_rate, double src2_time_s, double offset_ms, double window_s,
                                        double lag_tolerance_ms, double conf_threshold);

// A cut one of whose sides does not line up.
struct SpliceIssue {
    int64_t transition_index = 0; // from 1
    double src2_time_s = 0;
    int64_t before_failures = 0;
    int64_t after_failures = 0;
    std::vector<std::string> details; // "BEFORE 597.3s: lag +12ms (conf 64%)"
};

struct VerifySettings {
    std::vector<double> check_offsets_s = {-5.0, -3.0, -1.0, 1.0, 3.0, 5.0};
    double window_s = 1.0;
    double lag_tolerance_ms = 3.0;
    double conf_threshold = 30.0;
};

// Every cut checked; the cuts with a failure. ref_pcm: Source 1's audio
// (mono, as the analysis decodes it); src2_pcm: the source's (mono, at the
// same sample rate).
std::vector<SpliceIssue> verify_splice_points(std::span<const float> ref_pcm, std::span<const int32_t> src2_pcm,
                                              int64_t sample_rate, std::span<const SplicePoint> points,
                                              std::vector<std::string> &log, const VerifySettings &settings = {});

// What the job says of the result (run.py): one line when every cut lines
// up, else a line and its details for each cut that does not, and for each
// a note for the job's report.
struct QualityNote {
    std::string issue_type; // "boundary_mismatch", ...
    std::string severity;   // "high", "medium"
    std::string message;
    int64_t segment_index = 0;
    double expected_silence_at = 0;
};
std::vector<QualityNote> report_splice_issues(std::span<const SpliceIssue> issues, std::vector<std::string> &log);

// The check as a job runs it (run.py's _run_splice_verification): Source
// 1's audio decoded as the analysis decodes it (mono, 48 kHz), the cuts
// checked, the result said. Not checked, and said so: Source 1 has no audio
// stream, its audio does not decode, or the source's audio is at another
// sample rate than Source 1's is decoded at.
struct SourceOneAudio {
    bool has_stream = true;
    std::string file_name; // without its folder, for the log
    int64_t sample_rate = 48000;
    std::function<Result<std::vector<float>>()> decode;
};
struct VerificationRun {
    bool checked = false;
    std::vector<SpliceIssue> issues;
    std::vector<QualityNote> notes;
};
VerificationRun run_splice_verification(const SourceOneAudio &source1, std::span<const int32_t> src2_pcm,
                                        int64_t src2_sr, std::span<const SplicePoint> points,
                                        std::vector<std::string> &log);

// ---- the trial track

// The source's samples with the edit list's edits made (one channel), and
// the Python app's lines about it but for the last ("[Assembly] ✓ ..." is
// written once the file is). A list that gives no edits is the error.
Result<std::vector<int32_t>> assemble_check_samples(std::span<const Segment> edl, std::span<const int32_t> pcm,
                                                    int64_t sample_rate, const std::string &output_name,
                                                    std::vector<std::string> &log);
// ffmpeg's arguments to make a FLAC of raw 32-bit samples in a file (the
// program first). The Python app hands the samples over on ffmpeg's
// standard input; here they are in `raw_path`.
std::vector<std::string> qa_encode_command(const std::string &ffmpeg, const std::string &raw_path,
                                           const std::string &out_path, int64_t sample_rate, int64_t channels,
                                           const std::string &channel_layout);

// The verdict on the trial track's windows.
struct QaOutcome {
    bool passed = false;
    std::string reason; // "", "insufficient_accepted", "median_mismatch", "unstable"
    int64_t accepted = 0;
    int64_t total = 0;
    double median_delay = 0;
    double std_dev = 0;
};
// base_delay_ms: the delay the trial track should show (0: it is made on
// Source 1's time). qa_min_pct: how many of the windows must match. A
// trial of a correction that left pieces out (skip_mode) is held to wider
// limits.
QaOutcome evaluate_qa(std::span<const analysis::WindowResult> results, int64_t base_delay_ms, double qa_min_pct,
                      bool skip_mode, std::vector<std::string> &log);

} // namespace vsg::stepping

#endif
