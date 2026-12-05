// Frame refinement: the place to cut made exact by the pictures. Port of
// python/vsg_core/correction/stepping/frame_refinement.py (the pass itself;
// the Python app runs it in a process of its own, which here is the GPU
// worker's part).
//
// A step is a thing of the video: one release has frames the other has
// not. So the two videos' pictures know the seam exactly, and the audio's
// silence is the check that a cut there is not heard. For every place:
//
//   - five seconds of the source's frames ending three seconds before the
//     place, and five seconds beginning three seconds after it, are each
//     slid over Source 1's frames around where the audio's delay puts them
//     (60 frames either way); the best mean likeness gives how many frames
//     the source is from Source 1 before the place, and after it;
//   - both must be sure (a likeness of 0.85) and their difference must be
//     the audio's jump within one frame;
//   - the six seconds between are then walked frame by frame: a frame that
//     matches Source 1 at the "before" distance and not at the "after" one
//     is before the seam, the other way round after it, anything else is
//     not counted; the first "after" frame is the seam;
//   - when that frame's time lies inside the silence chosen for the place,
//     the place becomes that time; when not, the audio's place stays.
//
// Only for a pair of progressive videos, neither MPEG-1/2, of one frame
// rate (within 0.1 %). Pictures are compared by pHash descriptors of 32 x
// 32 bits (the frame matcher's, from the GPU worker): each value is +1/32
// or -1/32, so a likeness is an exact count of agreeing bits.
//
// A frame's time is its number over the frame rate. The log lines are the
// Python app's.

#ifndef VSG_STEPPING_FRAME_REFINE_H
#define VSG_STEPPING_FRAME_REFINE_H

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "analysis/frame_match.h"
#include "base/error.h"
#include "stepping/types.h"

namespace vsg::stepping {

inline constexpr double kAnchorWidthS = 5.0;     // how long each of the two windows is
inline constexpr double kAnchorGapS = 3.0;       // between a window and the place
inline constexpr int64_t kSlideRangeFrames = 60; // how far around the audio's distance is searched
inline constexpr double kMatchThreshold = 0.85;  // a likeness that counts as a match
inline constexpr double kRejectThreshold = 0.55; // one under which it is no match
inline constexpr double kMinAnchorScore = 0.85;
inline constexpr double kFpsTolerancePct = 0.1;
inline constexpr int64_t kRefineHashSize = 32;

// What the gate reads of a video (media/video_properties.h).
struct VideoFacts {
    std::string codec_name;
    std::string content_type; // "progressive", ...
    double fps = 0;
};
// Whether a pair of videos may be refined, and why not.
std::pair<bool, std::string> progressive_pair(const std::optional<VideoFacts> &src1,
                                              const std::optional<VideoFacts> &src2);

// The source's window (S frames) slid over Source 1's (T frames): the place
// of the best mean likeness of the paired frames, the first of equals, and
// that likeness. (0, 0) when Source 1's window is the shorter.
std::pair<int64_t, double> confirm_offset_via_sliding(const analysis::FrameDescriptors &src2,
                                                      const analysis::FrameDescriptors &src1);

// The source's frames between the windows against Source 1's (`sim`: one
// row a source frame, `cols` likenesses to Source 1 frames): the last frame
// strictly before the seam and the first strictly after it, -1 for none.
std::pair<int64_t, int64_t> find_seam_edges(std::span<const float> sim, int64_t rows, int64_t cols,
                                            int64_t offset_before, int64_t offset_after,
                                            double match_threshold = kMatchThreshold,
                                            double reject_threshold = kRejectThreshold);

// The two videos open for the pass: their frame counts, and the pHash
// descriptors of frames of either.
struct RefineClips {
    int64_t src1_frames = 0;
    int64_t src2_frames = 0;
    std::function<Result<analysis::FrameDescriptors>(bool of_src2, std::span<const int64_t> frames)> describe;
};

struct FrameRefineInputs {
    bool enabled = true; // stepping_frame_refinement_enabled
    bool has_src1_video = false, has_src2_video = false;
    std::optional<VideoFacts> src1, src2;
    // Opens both videos and makes the descriptors ready; asked only when
    // the gates let the pass run.
    std::function<Result<RefineClips>()> open;
};

// Every place refined where it can be; each comes back with a
// FrameRefinementResult saying how it ended. Nothing here fails: what goes
// wrong is said in the result and the audio's place stays.
std::vector<SplicePoint> refine_splice_points(std::vector<SplicePoint> points, const FrameRefineInputs &inputs,
                                              std::vector<std::string> &log);

} // namespace vsg::stepping

#endif
