// The lining up of two rows of pictures round a seam (src/stepping/sequence.h).

#include <cstdint>
#include <vector>

#include "check.h"
#include "stepping/sequence.h"

using namespace vsg::stepping;

namespace {

// A picture all of one grey with one cell of its own, so that no two frames of a moving stretch are alike.
SmallPicture picture(int grey, int mark) {
    SmallPicture p;
    p.fill(static_cast<uint8_t>(grey));
    for (int k = 0; k < 400; k++)
        p[static_cast<size_t>((mark * 37 + k * 5) % static_cast<int>(p.size()))] =
            static_cast<uint8_t>((grey + 120) % 256);
    return p;
}

// 100 moving frames, then `flash` white frames, then 100 moving frames
std::vector<SmallPicture> row(int flash) {
    std::vector<SmallPicture> out;
    for (int f = 0; f < 100; f++) out.push_back(picture(90, f));
    for (int f = 0; f < flash; f++) out.push_back(picture(255, 0));
    for (int f = 0; f < 100; f++) out.push_back(picture(60, 500 + f));
    return out;
}

} // namespace

TEST(a_flash_held_a_frame_longer_is_found_where_it_is) {
    const std::vector<SmallPicture> ref = row(2), src = row(1);
    // each side by itself: the source is level before the flash and a frame early after it
    const SideOffset before = side_offset(ref, src, 0, 80), after = side_offset(ref, src, 121, 201);
    CHECK(before.clear && after.clear);
    CHECK_EQ(before.offset, 0);
    CHECK_EQ(after.offset, -1);
    const SequenceComparison found = compare_sequences(ref, 1000, src, 2000, before.offset, after.offset);
    CHECK_EQ(found.net(), -1);
    CHECK_EQ(found.differences.size(), 1U);
    if (found.differences.size() == 1) {
        const SequenceDifference &d = found.differences[0];
        CHECK_EQ(d.ref_alone, 1);
        CHECK_EQ(d.src_alone, 0);
        // the sequence goes on a frame apart, inside the flash or with the first frame after it (which of the
        // two white frames is the one too many cannot be told, and does not matter)
        CHECK_EQ(d.ref_resumes - 1000, d.src_resumes - 2000 + 1);
        CHECK(d.ref_resumes == 1000 + 101 || d.ref_resumes == 1000 + 102);
        // and the flash is told as 2 frames against 1
        CHECK(!d.ref_runs.empty() && !d.src_runs.empty());
        int64_t ref_white = 0, src_white = 0;
        for (const PictureRun &r : d.ref_runs)
            if (r.brightness > 230) ref_white += r.length;
        for (const PictureRun &r : d.src_runs)
            if (r.brightness > 230) src_white += r.length;
        CHECK_EQ(ref_white, 2);
        CHECK_EQ(src_white, 1);
    }
}

TEST(a_side_that_stands_still_cannot_count_frames) {
    std::vector<SmallPicture> still(120, picture(100, 7));
    const SideOffset side = side_offset(still, still, 0, 80);
    CHECK(!side.clear);
}
