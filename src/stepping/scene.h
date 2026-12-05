// Scene cuts and black frames of the source's video around a transition
// zone. Port of python/vsg_core/correction/stepping/scene_detect.py.
//
// The Python code opens the video through VapourSynth's ffms2 plugin and
// takes each frame's first plane; here ffms2 is asked directly
// (media/frames.h), which gives the same plane. A frame's brightness values
// are counted into 256 bins; a frame whose counts differ from the frame
// before by more than 15 % of both frames' counts is a scene cut ("BLACK"
// when the frame's mean brightness is under 20, else "HARD_CUT"); frames
// under 20 in a row are a black zone.
//
// Only video the detection is sure of is looked at: progressive H.264,
// H.265, AV1 and VP9. MPEG-1/2 and interlaced video are passed over.

#ifndef VSG_STEPPING_SCENE_H
#define VSG_STEPPING_SCENE_H

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "stepping/types.h"

namespace vsg::stepping {

// ffprobe's arguments for the first video stream's codec and field order
// (the program first), and whether its answer names a video the detection
// reads. No answer, or one that cannot be read: no.
std::vector<std::string> video_probe_command(const std::string &ffprobe, const std::string &video);
bool can_detect_scenes(std::string_view ffprobe_json);

// What the detection needs of one frame.
struct LumaStats {
    std::array<int64_t, 256> hist{}; // how many samples have each value from 0 to 255
    double mean = 0;                 // of every sample
};
// Of a plane's samples (`bytes` 1 or 2 to a sample). As numpy's histogram
// over 0 to 256 counts them: a value above 256 is in no bin (so of a 10-bit
// picture only its darkest quarter is counted), and 256 itself is in the
// last one.
LumaStats luma_stats(std::span<const uint8_t> plane, int bytes);

// The cuts and black zones between two times. fps: the clip's frame rate;
// num_frames: its frame count; frame(n): frame n's figures, or nothing when
// it cannot be read (the frame is passed over). Frames from the first after
// scan_start_s (never frame 0) up to, not with, the one at scan_end_s are
// looked at; a time is a frame's number over fps.
SceneDetectResult detect_scenes(double fps, int64_t num_frames, double scan_start_s, double scan_end_s,
                                const std::function<std::optional<LumaStats>(int64_t)> &frame,
                                std::vector<std::string> &log, double cut_threshold = 0.15,
                                double black_threshold = 20.0);

// A video opened for the detection, kept open for one zone after another.
class SceneSource {
  public:
    // index_path: the video's ffms2 index (media/frame_index.h). A video
    // that does not open still gives a SceneSource: each detection then
    // says so and finds nothing, as the Python code does.
    SceneSource(const std::string &video, const std::string &index_path, const std::atomic<bool> *cancel = nullptr);
    ~SceneSource();
    SceneSource(SceneSource &&) noexcept;

    SceneDetectResult detect(double scan_start_s, double scan_end_s, std::vector<std::string> &log);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace vsg::stepping

#endif
