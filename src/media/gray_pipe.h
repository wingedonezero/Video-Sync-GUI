// A video read from its first stored frame to its last as brightness pictures
// of one size, in the order they are stored, by the `ffmpeg` program: what the
// picture map reads its two videos with (src/analysis/picture_map.h).
//
// Why a pipe and not the frame reader (frames.h): every frame is wanted once,
// in order, at a size both videos are brought to, and ffmpeg does that in one
// pass with all its threads. A pipe has no index, so which frame a picture is
// follows from counting alone; the caller holds the count against the frame
// times it has of the file (picture_times) and stops when they differ.
//
// A picture is `width * height` bytes, rows from the top: the video's own
// brightness when it has that size, else brought to it (lanczos). A video
// stored as two fields a frame (interlaced) is brought to the size with its
// fields kept apart (taken apart, each made half the height, put together
// again), so a field's rows stay that field's.

#ifndef VSG_MEDIA_GRAY_PIPE_H
#define VSG_MEDIA_GRAY_PIPE_H

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "base/error.h"

namespace vsg::media {

// What a picture pipe has to know of a video before it reads it.
struct PipeVideo {
    int width = 0, height = 0;
    bool fields = false; // stored as two fields a frame
};
// The ffprobe command that asks for it, and what its answer means (nothing: no video stream).
std::vector<std::string> pipe_video_command(const std::string &ffprobe, const std::string &video);
Result<PipeVideo> pipe_video(std::string_view ffprobe_output, const std::string &video);

// "-vf <filter>" when the video is not of that size already, else nothing.
std::vector<std::string> gray_size_filter(const PipeVideo &video, int width, int height);

// Every stored frame, from the first.
std::vector<std::string> gray_pipe_command(const std::string &ffmpeg, const std::string &video, const PipeVideo &is,
                                           int width, int height);
// The one stored frame shown at a time (ffmpeg seeks to 4 ms before it).
std::vector<std::string> gray_still_command(const std::string &ffmpeg, const std::string &video, const PipeVideo &is,
                                            int width, int height, double time_s);

// The time of every stored frame, in order: the ffprobe command that lists the packets' times, and its answer
// read (sorted: packets are stored in the order they are decoded, not shown).
std::vector<std::string> picture_times_command(const std::string &ffprobe, const std::string &video);
std::vector<double> picture_times(std::string_view ffprobe_output);

// How a video stores each frame, in the order shown: its time, whether its top field is first, and how many
// times its first field is shown again (the repeat flag of soft telecine). The command decodes the whole video.
struct StoredFrames {
    std::vector<double> times;
    std::vector<uint8_t> top_first;
    std::vector<uint8_t> repeats;
};
std::vector<std::string> stored_frames_command(const std::string &ffprobe, const std::string &video);
StoredFrames stored_frames(std::string_view ffprobe_output);

// The pipe: the command runs on a thread of its own and is at most `ahead` pictures ahead of the reader.
class GrayPipe {
  public:
    GrayPipe(std::vector<std::string> command, size_t picture_bytes, const std::atomic<bool> *cancel,
             size_t ahead = 256);
    ~GrayPipe(); // stops the command when it is still running
    GrayPipe(const GrayPipe &) = delete;
    GrayPipe &operator=(const GrayPipe &) = delete;

    // The next pictures, at most `count`, written to `into`; fewer (or none) when the video has ended.
    int64_t take(int64_t count, uint8_t *into);
    // After the last take: how the command ended.
    Result<void> finish();
    // The reader wants no more: the command is stopped (it may be waiting for room to hand over more pictures,
    // which would never come). finish() then says it did not fail.
    void stop();

  private:
    void run(std::vector<std::string> command);

    size_t picture_bytes_;
    size_t ahead_;
    const std::atomic<bool> *cancel_;
    std::atomic<bool> stop_{false};
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<uint8_t> held_; // what has come and is not taken yet, from taken_ on
    size_t taken_ = 0;
    bool ended_ = false;
    Result<void> outcome_;
    std::thread thread_;
};

} // namespace vsg::media

#endif
