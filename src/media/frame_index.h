// The frames of a video and when each is shown, read from the file itself.
//
// The times come from an ffms2 index: ffms2 reads the file once, without
// decoding pictures, and records every frame's position and presentation
// time. The index is kept in a file, so a video is read once per job.
//
// Port of what the Python app gets from VapourSynth's ffms2 plugin in
//   python/vsg_core/subtitles/frame_utils/frame_table.py   (build_frame_table)
//   python/vsg_core/subtitles/frame_utils/video_reader.py  (the index's file name)
// The plugin's Source() is these calls of ffms2's own interface, made here
// directly: read the index file, or index the video (every video track,
// a track that cannot be read left empty) and write the file; take the
// first video track; open the video.
//
// Differences from the Python app, on purpose:
//   * an index file that belongs to another video is not used (the plugin
//     does not look when it is given the file's name): it is built again;
//   * there is no fallback to the system's temporary folder for the index:
//     the caller names the folder;
//   * indexing can be cancelled.

#ifndef VSG_MEDIA_FRAME_INDEX_H
#define VSG_MEDIA_FRAME_INDEX_H

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"

namespace vsg::media {

struct FrameIndex {
    int track = -1; // the video track, as ffms2 numbers them
    // Every frame's presentation time, in the order the frames are shown, in
    // units of the time base: a time is pts * time_base_num / time_base_den
    // milliseconds. Frames the file marks as not to be shown are not here.
    std::vector<int64_t> pts;
    int64_t time_base_num = 0;
    int64_t time_base_den = 0;
    // The count of frames the opened video gives. The Python app refuses the
    // times when this is not the count of times; frame_times_ms' caller does
    // the same.
    int64_t source_frames = 0;
    bool built = false;   // no index file was there: the video was indexed now
    bool rebuilt = false; // one was there and could not be used
};

// Reads the frame index of `video`, from `index_path` when that file holds a
// usable index of it, else by indexing the video (and writing the file).
// Fails with FrameIndexFailed when the video cannot be indexed or opened or
// has no video track, with FrameIndexCancelled when cancel was set.
Result<FrameIndex> read_frame_index(const std::string &video, const std::string &index_path,
                                    const std::atomic<bool> *cancel = nullptr);

// Each frame's time in milliseconds as the Python app has it. ffms2 writes a
// "timecodes" file with every time printed to two decimals, and the Python
// app reads that file: so a time is the number nearest to those two
// decimals. Whole milliseconds in Matroska; in a container with finer times
// (MP4, M2TS) the time rounded to a hundredth of a millisecond.
std::vector<double> frame_times_ms(const FrameIndex &index);

// The index file's name for a video (without a folder), as the Python app
// builds it: "<folder name>_<file name without ending>_<size>_<mtime>.ffindex",
// so the same episode number from two sources gets two indexes, and a file
// that changed gets a new one. A video with no folder in its path gets eight
// hex digits of its full path's MD5 in the folder name's place.
std::string frame_index_name(std::string_view video_path, std::string_view full_path, int64_t size, int64_t mtime);

// The same for a file on disk: its size and time looked up. In `folder`.
Result<std::string> frame_index_path(const std::string &video, const std::string &folder);

} // namespace vsg::media

#endif
