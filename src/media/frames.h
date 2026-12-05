// A video's pictures as 8-bit RGB, one frame at a time, in any order.
//
// This is how the Python app's frame matcher gets its pictures
// (python/vsg_core/subtitles/sync_mode_plugins/video_verified/sliding_core.py,
// open_clip):
//
//     clip = core.ffms2.Source(source=video, cachefile=index)
//     rgb  = core.resize.Bicubic(clip, format=vs.RGB24, matrix_in_s="170m")
//
// Neither line needs VapourSynth. The first is ffms2 called as its
// VapourSynth plugin calls it (libs/ffms2/src/vapoursynth/vapoursource4.cpp):
// the decoded picture in the video's own pixel format when that is planar and
// in this machine's byte order, else in the nearest such format. The second is
// zimg called with the settings VapourSynth's resize builds for each frame
// (vsresize.cpp of VapourSynth R73, the release the Python app runs). Both
// are followed call for call here, so a frame's bytes are the Python app's.
//
// The rules of the second line, since they decide the colours:
//   * the video's own matrix is used when the video names one; "170m"
//     (BT.601) only when it names none, whatever the picture's size;
//   * limited range unless the video says full;
//   * the chroma samples sit where the video says, at the left when it does
//     not say; they are brought to full size with zimg's bicubic filter;
//   * transfer and primaries are carried over, never converted;
//   * a frame the decoder marks interlaced is converted as two fields, each
//     of half the height;
//   * no dither: a value is rounded to the nearest of the 256.

#ifndef VSG_MEDIA_FRAMES_H
#define VSG_MEDIA_FRAMES_H

#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "base/error.h"
#include "base/types.h"
#include "media/frame_index.h"

namespace vsg::media {

// One picture: the R, G and B planes one after the other, each width * height
// bytes, rows from the top, no padding. 0 is black and 255 is white.
struct RgbFrame {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> planes;

    std::span<const uint8_t> plane(int which) const {
        const size_t size = static_cast<size_t>(width) * static_cast<size_t>(height);
        return std::span<const uint8_t>(planes).subspan(static_cast<size_t>(which) * size, size);
    }
};

// What the decoder says of one frame, as the ffms2 plugin hands it to
// VapourSynth (the numbers are H.273's, 2 meaning "not said").
struct FrameMarks {
    int matrix = 2;
    int transfer = 2;
    int primaries = 2;
    int range = -1;           // 1 limited, 0 full, -1 not said (VapourSynth's _ColorRange)
    int chroma_location = -1; // 0 left, 1 centre, 2 top left, 3 top, 4 bottom left, 5 bottom; -1 not said
    int field_based = 0;      // 0 a whole picture, 1 two fields bottom first, 2 two fields top first
};

// A frame's first plane as the clip has it (of a YUV picture: its
// brightness), rows from the top, no padding; `bytes` to a sample, in this
// machine's byte order. What numpy sees of `frame[0]` of the plugin's clip.
struct PlaneFrame {
    int width = 0;
    int height = 0;
    int bytes = 1;
    std::vector<uint8_t> data;
};

class FrameReader {
  public:
    // Opens `video` with its index at `index_path` (read, or built and
    // written: see read_frame_index). Fails with FrameIndexFailed or
    // FrameIndexCancelled, and with FrameReadFailed when the first picture
    // cannot be decoded or its pixel format is one VapourSynth has no clip
    // format for.
    static Result<FrameReader> open(const std::string &video, const std::string &index_path,
                                    const std::atomic<bool> *cancel = nullptr);

    FrameReader(FrameReader &&) noexcept;
    FrameReader &operator=(FrameReader &&) noexcept;
    ~FrameReader();

    const FrameIndex &index() const;
    int64_t frames() const; // the clip's num_frames
    int width() const;      // the clip's width and height: the first picture's,
    int height() const;     // less the odd column or row a subsampled format cannot hold
    // The clip's fps (ffms2's own figure for the track, reduced).
    Rational fps() const;
    // The pixel format the pictures are decoded to, by FFmpeg's name.
    const std::string &pixel_format() const;
    // The clip is YUV (not grey, not RGB).
    bool yuv() const;

    // Frame n's time in seconds as the plugin's _AbsoluteTime property has it.
    // (The Python app decodes the frame to read it; here it is the index's.)
    double time_s(int64_t n) const;

    // Frame n as RGB. Fails with FrameReadFailed when n is not a frame, the
    // frame cannot be decoded, or zimg refuses the conversion (a matrix it
    // does not know, RGB marked as the matrix of a YUV picture, ...).
    Result<FrameMarks> read_rgb(int64_t n, RgbFrame &out);

    // Frame n's first plane, not converted. Fails with FrameReadFailed when
    // n is not a frame or the frame cannot be decoded.
    Result<void> read_first_plane(int64_t n, PlaneFrame &out);

  private:
    struct Impl;
    explicit FrameReader(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace vsg::media

#endif
