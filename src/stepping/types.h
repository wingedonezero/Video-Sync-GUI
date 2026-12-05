// What stepping correction works with. A source is "stepped" when its delay
// against Source 1 is not one number but changes at a few places (a few
// frames more or fewer between two parts of an episode). The analysis finds
// that (analysis/diagnosis.h); the correction cuts the source's audio at
// those places and puts each piece at its own delay.
//
// Port of the types of python/vsg_core/correction/stepping/types.py that the
// first part needs (the analysis' data kept, the places where the delay
// changes, the edit list); the others come with the parts that fill them.
//
// Two time lines are spoken of: Source 1's ("ref") and the stepped source's
// own ("src2"). timeline.h goes from one to the other.

#ifndef VSG_STEPPING_TYPES_H
#define VSG_STEPPING_TYPES_H

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "analysis/delay_selection.h"
#include "analysis/diagnosis.h"
#include "base/types.h"

namespace vsg::stepping {

// One entry of the edit list: from start_s on (the source's own time), the
// source's delay is this. (Python: AudioSegment; its drift rate, which only
// the disconnected drift correction set, is not carried.)
struct Segment {
    double start_s = 0;
    double end_s = 0;     // the Python app sets it to start_s and reads it nowhere
    Ms delay{0};          // the delay rounded to whole milliseconds
    double delay_raw = 0; // the delay with its fraction: what the audio and the subtitles are moved by
};

// What the analysis found of a stepped source, as it is kept for the
// correction: every window's result and the groups of delays.
struct SteppingData {
    std::string source_key; // "Source 2"
    int64_t track_id = 0;   // the track that was correlated
    std::vector<analysis::WindowResult> windows;
    std::vector<analysis::ClusterDiagnostic> clusters;
    std::vector<std::pair<double, double>> noise_points; // (place in s, delay in ms) of windows in no group
};

// The stretch of Source 1's time between the last window of one group and
// the first of the next: the delay changes somewhere in it.
struct TransitionZone {
    double ref_start_s = 0;
    double ref_end_s = 0;
    double delay_before_ms = 0;
    double delay_after_ms = 0;
    double correction_ms = 0; // delay_after - delay_before
};

// A quiet stretch of the source's audio (its own time).
struct SilenceZone {
    double start_s = 0;
    double end_s = 0;
    double center_s = 0;
    double avg_db = 0; // the mean of its windows' levels
    double duration_ms = 0;
    std::string source = "rms"; // how it was found
};

// One audio track of the source looked at where the cut falls (filled by
// the speech detector's part).
struct TrackValidation {
    std::string track_name;
    double db = 0;
    bool is_speech = false;
    std::string status; // "TRUE SILENCE", "SILENCE", "QUIET", "CROSSFADE", "⚠ SPEECH", "DECODE_ERROR"
};

// Another audio track of the source is not quiet at the very place of the
// cut: what was measured, and the quietest place the silence would have had
// for all tracks. Reported only; the cut is not moved.
struct MultitrackResidual {
    std::string loudest_track;
    double loudest_db = 0;
    std::vector<std::pair<std::string, double>> per_track_db_at_splice; // in the tracks' order
    double best_alternative_t_s = 0;
    double best_alternative_worst_db = 0;
    std::vector<std::pair<std::string, double>> best_alternative_per_track_db;
    double shift_ms_would_be = 0;
    double improvement_db_would_be = 0;
};

// A change of scene in the source's video: a frame whose brightness
// histogram differs from the frame before it by more than the threshold.
struct SceneCut {
    double time_s = 0; // the frame's number over the clip's frame rate
    int64_t frame = 0;
    double diff = 0;      // 0 to 1
    double mean = 0;      // the frame's mean brightness
    std::string cut_type; // "HARD_CUT", or "BLACK" when the frame is black
};

// A run of black frames.
struct BlackZone {
    double start_s = 0;
    double end_s = 0;
    double dur_ms = 0;
};

struct SceneDetectResult {
    std::vector<SceneCut> cuts;
    std::vector<BlackZone> black_zones;
};

// What choosing the place found, for the log and the final audit.
struct BoundaryResult {
    std::optional<SilenceZone> zone; // the silence chosen; none: the cut is the zone's middle
    double score = 0;                // the silence's length in ms (0 without one)
    bool near_transient = false;     // a sudden loud moment within 50 ms of the place
    bool overlaps_speech = false;    // some track has speech there (the speech detector's part)
    std::vector<TrackValidation> track_validations;
    // The video layer: what was found in the stretch (none: not looked at),
    // and where a scene cut and a silence meet.
    std::optional<SceneDetectResult> video_scene;
    std::optional<double> overlap_start_s, overlap_end_s;
    double overlap_dur_ms = 0;
    // How far the correction is longer than the silence: 0 when the silence
    // takes all of it, above 0 when that many ms of sound are cut or pushed.
    double zone_overflow_ms = 0;
};

// What frame refinement made of one place (frame_refine.h). `mode` says how
// it ended: "refined" (the place is now the exact first frame of the later
// part), or why not: "skipped_disabled", "skipped_no_video", "skipped_gate",
// "skipped_low_confidence", "skipped_jump_mismatch",
// "fallback_no_first_after", "fallback_outside_silence".
struct FrameRefinementResult {
    std::string mode;
    std::string reason;
    // how many frames the source's pictures are from Source 1's, before and after the place, and how sure
    std::optional<int64_t> before_anchor_offset_frames, after_anchor_offset_frames;
    double before_anchor_score = 0, after_anchor_score = 0;
    // the jump the audio's delays say there is, the one the pictures show, and whether they agree within a frame
    std::optional<int64_t> audio_expected_jump_frames, measured_jump_frames;
    bool jump_confirmed = false;
    // the frames of the source on either side of the seam
    std::optional<int64_t> last_before_frame, first_after_frame;
    double audio_src2_time_s = 0;            // the place the audio gave
    std::optional<double> video_src2_time_s; // the place the pictures give (when refined)
    double frame_drift_ms = 0;               // the second less the first
    std::optional<double> target_fps;
};

// The place to cut for one transition zone.
struct SplicePoint {
    double ref_time_s = 0;  // on Source 1's time line
    double src2_time_s = 0; // on the source's own
    double delay_before_ms = 0;
    double delay_after_ms = 0;
    double correction_ms = 0;
    std::optional<SilenceZone> silence_zone;
    BoundaryResult boundary;
    // (Python: snap_metadata)
    bool video_snapped = false; // moved to a keyframe of Source 1's video
    double video_snap_offset_s = 0;
    std::optional<MultitrackResidual> multitrack_residual;
    std::optional<FrameRefinementResult> frame_refinement; // none: the refinement did not run
};

} // namespace vsg::stepping

#endif
