// A frame table made from a frame index (subtitles/frame_grid.h,
// media/frame_index.h), for what no real file gives on demand: an index whose
// count of times is not the count of frames the video hands out, and a time
// base finer than a millisecond. Expected values worked out by hand.

#include "check.h"
#include "media/frame_index.h"
#include "subtitles/frame_grid.h"

using vsg::media::FrameIndex;

TEST(frame_times_are_two_decimals_of_a_millisecond) {
    // Matroska: a time base of 1 ms
    FrameIndex mkv;
    mkv.pts = {0, 42, 83};
    mkv.time_base_num = mkv.time_base_den = 1000;
    CHECK(vsg::media::frame_times_ms(mkv) == (std::vector<double>{0.0, 42.0, 83.0}));
    // MP4 at 24000/1001: a time is pts / 24000 s = pts * 1000 / 24000 ms; frame n is at n * 1001
    FrameIndex mp4;
    mp4.pts = {0, 1001, 2002, 12012, 13013};
    mp4.time_base_num = 1000;
    mp4.time_base_den = 24000;
    // 41.7083.., 83.4166.., 500.5, 542.2083..: to two decimals (500.5 stays as it is)
    CHECK(vsg::media::frame_times_ms(mp4) == (std::vector<double>{0.0, 41.71, 83.42, 500.5, 542.21}));
    // AVI at 24000/1001 counts frames: a time is pts * 1001 / 24000 s
    FrameIndex avi;
    avi.pts = {0, 1, 2, 12, 13};
    avi.time_base_num = 1001000;
    avi.time_base_den = 24000;
    CHECK(vsg::media::frame_times_ms(avi) == (std::vector<double>{0.0, 41.71, 83.42, 500.5, 542.21}));
}

TEST(a_frame_table_needs_as_many_times_as_the_video_has_frames) {
    FrameIndex index;
    index.pts = {0, 42, 83, 125};
    index.time_base_num = index.time_base_den = 1000;
    index.source_frames = 4;
    const auto table = vsg::subtitles::frame_table_of(index);
    CHECK(table.has_value());
    if (table) {
        CHECK_EQ(table->size(), 4);
        CHECK_EQ(table->origin(), std::string("ffms2 index"));
        CHECK_EQ(table->frame_of(42.0), 1);
    }
    for (const int64_t frames : {3, 5, 0}) {
        index.source_frames = frames;
        const auto refused = vsg::subtitles::frame_table_of(index);
        CHECK(!refused.has_value());
        if (!refused) {
            CHECK(refused.error().code == vsg::Msg::FrameTimesInvalid);
            CHECK_EQ(refused.error().text,
                     std::format("timestamp count 4 != {} frames in the index - not using real timestamps", frames));
        }
    }
    // one frame is no timeline
    index.pts = {0};
    index.source_frames = 1;
    const auto one = vsg::subtitles::frame_table_of(index);
    CHECK(!one.has_value() && one.error().code == vsg::Msg::FrameTimesInvalid);
}
