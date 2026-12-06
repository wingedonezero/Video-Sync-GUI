// Two videos' frames round a seam lined up as sequences of pictures (the
// app's own; the Python app has no such step).
//
// Where a stepped source's delay changes, its video as a rule has frames
// Source 1's has not, or lacks some: a black frame more, a still held
// longer, a card of its own. A block of frames of each video round the
// seam the audio found is made small grey pictures, and the two rows are
// lined up as two texts are compared: a frame is paired with a frame (dear
// when the pictures differ, but never dearer than a limit, so that a
// redrawn picture does not look like a missing one), or a frame of one
// side is left without a partner (dear to begin, cheap to go on). What is
// cheapest over the block is taken.
//
// How far the source's frames are from Source 1's is first measured on each
// side of the seam by itself (side_offset: the offset at which that side's
// frames are most alike, and whether it is clearly the one: frames of a
// still picture fit at any offset and say nothing). The row is then lined
// up from the one offset to the other, so that the frames between them
// have to be accounted for inside the block and cannot be pushed out of
// its ends.
//
// The result: what each side has alone at each place, told as runs of one
// picture (2 white frames against 1; a still held 66 frames against 54),
// and the frame of each side at which the same sequence goes on.

#ifndef VSG_STEPPING_SEQUENCE_H
#define VSG_STEPPING_SEQUENCE_H

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace vsg::stepping {

inline constexpr int kSmallWidth = 64, kSmallHeight = 36;
using SmallPicture = std::array<uint8_t, kSmallWidth * kSmallHeight>;

// A frame's first plane (rows from the top, no padding, `bytes` 1 or 2 to
// a sample of `depth` bits) as a small grey picture: each of its cells the
// mean of the samples it covers, brought to 8 bits.
SmallPicture small_picture(std::span<const uint8_t> plane, int width, int height, int bytes, int depth);

// How far apart two pictures are: the mean difference of their cells.
double picture_distance(const SmallPicture &a, const SmallPicture &b);

// Frames in a row that are one picture.
struct PictureRun {
    int64_t first = 0; // the frame's number in its video
    int64_t length = 0;
    double brightness = 0; // the first frame's mean, 0 to 255
};

// A place where the two rows are not the same sequence.
struct SequenceDifference {
    int64_t ref_alone = 0, src_alone = 0;       // frames each side has there without a partner
    int64_t ref_resumes = 0, src_resumes = 0;   // the frames at which the same sequence goes on
    std::vector<PictureRun> ref_runs, src_runs; // the pictures round the place, as runs
};

struct SequenceComparison {
    int64_t paired = 0;    // frames that have a partner
    int64_t same = 0;      // of them: the same picture on both sides
    double noise = 0;      // how far apart the same frame is on the two sides (the median over the pairs)
    double same_limit = 0; // a pair is the same picture from here down (four times the noise)
    int64_t offset_before = 0,
            offset_after = 0; // the source's frame number less Source 1's, of the first pair and the last
    std::vector<SequenceDifference> differences;
    // the source's frames less Source 1's over all differences: under 0, the source lacks frames
    int64_t net() const {
        int64_t n = 0;
        for (const SequenceDifference &d : differences) n += d.src_alone - d.ref_alone;
        return n;
    }
};

// How far the source's row is from Source 1's over some of the source's
// pictures (src_from up to, not with, src_to): the offset (the source's
// place in its row less Source 1's in its own, -reach to reach) at which
// they are most alike.
struct SideOffset {
    int64_t offset = 0;
    double distance = 0;  // the mean distance there
    double next_best = 0; // and at the best other offset
    bool clear = false;   // the best is the same picture and the next best is not
};
SideOffset side_offset(std::span<const SmallPicture> ref, std::span<const SmallPicture> src, int64_t src_from,
                       int64_t src_to, int64_t reach = 60);

// ref: Source 1's block, its first picture frame ref_first of the video;
// src: the source's, from its frame src_first. start_offset, end_offset:
// the offsets (as side_offset gives them) the lining up begins and ends at.
SequenceComparison compare_sequences(std::span<const SmallPicture> ref, int64_t ref_first,
                                     std::span<const SmallPicture> src, int64_t src_first, int64_t start_offset,
                                     int64_t end_offset);

// A video opened for blocks of small pictures, kept open for one seam
// after another (the frames are read through media's frame reader, by the
// video's index).
class PictureSource {
  public:
    PictureSource(const std::string &video, const std::string &index_path, const std::atomic<bool> *cancel = nullptr);
    ~PictureSource();
    PictureSource(PictureSource &&) noexcept;
    bool ok() const;
    const std::string &error() const; // why it did not open
    double fps() const;
    // The frames shown from start_s up to, not with, end_s.
    struct Block {
        int64_t first = 0; // the first picture's frame number
        std::vector<SmallPicture> pictures;
    };
    Block block(double start_s, double end_s);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace vsg::stepping

#endif
