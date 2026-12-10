// The picture map (analysis/picture_map.h) and what it is fed with, on made-up videos: a telecined Source 1 whose
// film pictures are known, so where every frame of the other video has to begin is known too.

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "analysis/picture_map.h"
#include "check.h"
#include "media/gray_pipe.h"

namespace {

using namespace vsg;
using namespace vsg::analysis;

constexpr double kHalf = 1001.0 / 60000.0;

// A film of `pictures` pictures as a telecined Source 1 (each picture three halves, then two, in turn) and as
// another video with one frame a picture at 23.976. A half differs from its own picture by 1 and from any other
// by 20. first[k]: the half picture k begins on.
PictureTable telecined(int64_t pictures, std::vector<int64_t> &first) {
    std::vector<int64_t> shows; // per half: its picture
    for (int64_t k = 0; k < pictures; k++) {
        first.push_back(static_cast<int64_t>(shows.size()));
        for (int i = 0; i < (k % 2 == 0 ? 3 : 2); i++) shows.push_back(k);
    }
    PictureTable table;
    const int64_t span = 2 * table.reach + 1;
    const auto frames = static_cast<int64_t>(shows.size() / 2);
    for (int64_t f = 0; f < frames; f++) {
        table.times.push_back(static_cast<double>(f) * 2 * kHalf);
        table.base.push_back(shows[static_cast<size_t>(2 * f)]);
        for (int64_t c = 0; c < span; c++)
            for (int64_t h = 0; h < 2; h++) {
                const int64_t k = table.base.back() - table.reach + c;
                table.differences.push_back(k < 0 || k >= pictures ? std::numeric_limits<float>::quiet_NaN()
                                            : shows[static_cast<size_t>(2 * f + h)] == k ? 1.0F
                                                                                         : 20.0F);
            }
    }
    for (int64_t k = 0; k < pictures; k++) {
        table.other_times.push_back(static_cast<double>(k) * 2.5 * kHalf);
        table.other_change.push_back(30.0F);
    }
    return table;
}

} // namespace

TEST(every_frame_begins_on_the_half_its_picture_begins_on) {
    std::vector<int64_t> first;
    const PictureTable table = telecined(400, first);
    std::vector<std::string> log;
    const PictureMap map = map_pictures(table, PictureMapSettings{}, log);
    CHECK_EQ(map.first_half.size(), first.size());
    int64_t wrong = 0;
    for (size_t k = 5; k + 5 < first.size(); k++) wrong += map.first_half[k] != first[k];
    CHECK_EQ(wrong, int64_t{0});
    // a picture of three halves and one of two lie in mixed frames: the map says the half, not the frame
    CHECK_EQ(map.first_half[5], int64_t{13}); // (the second half of stored frame 6)
    CHECK(map.held_to_distance);
}

TEST(a_frame_source_1_repeats_a_half_of_is_three_halves_long) {
    PictureTable table;
    table.base = {0, 1};
    table.times = {0.0, 0.05};
    table.other_times = {0.0, 0.05, 0.1};
    table.other_change = {0.0F, 30.0F, 30.0F};
    table.differences.assign(2 * 21 * 2, 5.0F);
    table.top_first = {1, 0};
    table.repeat_first = {1, 0};
    const PlayedHalves halves = played_halves(table);
    CHECK_EQ(halves.frame.size(), size_t{5});
    CHECK_EQ(halves.frame[2], int64_t{0}); // the first frame's third half
    CHECK(std::abs(halves.time[2] - 2 * kHalf) < 1e-12);
}

TEST(the_rough_offset_follows_what_fits_and_changes_only_for_good) {
    std::vector<double> ours, theirs;
    for (int i = 0; i < 6000; i++) ours.push_back(i * 0.033);
    for (int i = 0; i < 6400; i++) theirs.push_back(i * 0.033);
    const RoughPlan plan = rough_plan(ours, theirs);
    CHECK_EQ(plan.offsets.size(), size_t{720});
    // the first half of the file fits at +1 s, the second at +3 s; one stray row fits elsewhere
    std::vector<float> d(plan.frames.size() * 720, 1.0F);
    const auto column = [&](double offset) { return static_cast<size_t>(std::lround((offset + 15.0) / 0.0417)); };
    for (size_t row = 0; row < plan.frames.size(); row++)
        d[row * 720 + column(row < plan.frames.size() / 2 ? 1.0 : 3.0)] = 0.1F;
    d[20 * 720 + column(1.0)] = 1.0F;
    d[20 * 720 + column(-7.0)] = 0.1F;
    std::vector<std::string> log;
    const std::vector<int64_t> opposite = rough_opposite(plan, d, ours, theirs, log);
    CHECK(std::abs(theirs[static_cast<size_t>(opposite[120])] - ours[120] - 1.0) <
          0.06); // the stray row changes nothing
    CHECK(std::abs(theirs[static_cast<size_t>(opposite[5000])] - ours[5000] - 3.0) < 0.06);
    for (size_t f = 1; f < opposite.size(); f++) CHECK(opposite[f] >= opposite[f - 1]); // never back
}

TEST(a_video_of_another_size_is_brought_to_size_with_its_fields_apart) {
    const auto dvd = media::pipe_video("720,480,tt\n", "a.mkv");
    CHECK(dvd.has_value() && dvd->fields && media::gray_size_filter(*dvd, 720, 480).empty());
    const auto disc = media::pipe_video("1920,1080,tt,\n", "b.mkv");
    CHECK(disc.has_value());
    const std::vector<std::string> for_disc = media::gray_size_filter(*disc, 720, 480);
    CHECK_EQ(for_disc.back(), std::string("il=l=d:c=d,scale=720:480:flags=lanczos,il=l=i:c=i"));
    const auto encode = media::pipe_video("1280,720,progressive\n", "c.mkv");
    const std::vector<std::string> for_encode = media::gray_size_filter(*encode, 720, 480);
    CHECK_EQ(for_encode.back(), std::string("scale=720:480:flags=lanczos"));
    CHECK(!media::pipe_video("\n", "none.mkv").has_value());
}

TEST(frame_times_are_put_in_the_order_shown_and_stored_frames_read) {
    // packets come in the order decoded; one has no time
    const std::vector<double> times = media::picture_times("0.000000\n0.100000,\nN/A\n0.033000\n0.067000\n");
    CHECK(times == (std::vector<double>{0.0, 0.033, 0.067, 0.1}));
    const media::StoredFrames stored = media::stored_frames("0.000000,1,1,0\n0.033000,0,1,1,\n0.083000,0,0,0\n");
    CHECK_EQ(stored.times.size(), size_t{3});
    CHECK(stored.top_first == (std::vector<uint8_t>{1, 1, 0}));
    CHECK(stored.repeats == (std::vector<uint8_t>{0, 1, 0}));
}

#include "subtitles/picture_map_move.h"

namespace {

// A Source 1 of 40 halves, a half every 1001/60 ms, two a stored frame; the other video's frame k begins on
// half 2k + 1 (the second half of stored frame k) and is on screen from k * 40 ms.
subtitles::PictureTimes small_map() {
    subtitles::PictureTimes map;
    for (int h = 0; h < 40; h++) {
        map.half_time_s.push_back(h * 1001.0 / 60000.0);
        map.half_frame.push_back(h / 2);
    }
    for (int k = 0; k < 15; k++) {
        map.other_time_s.push_back(k * 0.040);
        map.first_half.push_back(2 * k + 1);
    }
    map.distance_ms = 20.0;
    return map;
}

} // namespace

TEST(a_line_moved_by_the_map_keeps_everything_but_its_times) {
    subtitles::Data data;
    subtitles::Event line;
    line.start_ms = 80.0; // the other video's frame 2
    line.end_ms = 200.0;  // its frame 5
    line.text = "{\\pos(10,20)}A sign";
    line.style = "Signs";
    subtitles::Event note = line;
    note.is_comment = true;
    data.events = {line, note};
    const subtitles::PictureMapMove moved = subtitles::move_by_picture_map(data, small_map(), 10);
    CHECK_EQ(moved.moved, int64_t{1});
    CHECK_EQ(moved.other_changes, int64_t{0});
    CHECK_EQ(moved.read_back_wrong, int64_t{0});
    CHECK_EQ(data.events[0].text, std::string("{\\pos(10,20)}A sign"));
    CHECK_EQ(data.events[1].start_ms, 80.0); // a comment is not moved
    // frame 2 begins on half 5 (83.4 ms), the second half of stored frame 2: the time lies after half 4
    // (66.7 ms) and at or before half 5, a whole number of centiseconds
    CHECK_EQ(moved.lines[0].start.half, int64_t{5});
    CHECK_EQ(moved.lines[0].start.half_of_frame, int64_t{1});
    CHECK_EQ(data.events[0].start_ms, 80.0);
    CHECK_EQ(moved.lines[0].end.half, int64_t{11});
    CHECK(data.events[0].end_ms > 10 * 1001.0 / 60.0 && data.events[0].end_ms <= 11 * 1001.0 / 60.0);
}

TEST(a_time_the_map_does_not_cover_takes_the_one_distance_and_is_named) {
    subtitles::Data data;
    subtitles::Event line;
    line.start_ms = 80.0;
    line.end_ms = 5000.0; // after the other video's last frame
    data.events = {line};
    const subtitles::PictureMapMove moved = subtitles::move_by_picture_map(data, small_map(), 10);
    CHECK_EQ(moved.not_placed, int64_t{1});
    CHECK_EQ(data.events[0].end_ms, 4980.0);
    CHECK(!moved.lines[0].flags.empty());
}

TEST(a_time_is_written_clear_of_the_half_before_as_a_player_times_it) {
    // Stored frames at 433 and 467 ms: a deinterlacing player shows the first one's second half at the middle,
    // 450.0 ms, a little after the 449.68 ms it has here. A line the other video's frame of 500 ms begins,
    // timed 29 ms before it, cannot be written 450: it would be on screen with the half before.
    subtitles::PictureTimes map;
    map.half_time_s = {0.433, 0.433 + 1001.0 / 60000.0, 0.467, 0.467 + 1001.0 / 60000.0};
    map.half_frame = {0, 0, 1, 1};
    map.other_time_s = {0.500, 0.542};
    map.first_half = {2, 3};
    map.distance_ms = 33.0;
    subtitles::Data data;
    subtitles::Event line;
    line.start_ms = 471.0;
    line.end_ms = 542.0;
    data.events = {line};
    const subtitles::PictureMapMove moved = subtitles::move_by_picture_map(data, map, 10);
    CHECK_EQ(moved.lines[0].start.half, int64_t{2});
    CHECK_EQ(data.events[0].start_ms, 460.0);
    CHECK_EQ(moved.read_back_wrong, int64_t{0});
}

TEST(with_the_shift_first_a_frame_out_of_place_is_not_followed_but_a_change_of_scene_is) {
    // Film at 24 pictures a second on a telecined Source 1: frame k begins on half 2.5 k, rounded up. Frame 20 is
    // out of place by two halves in the map (as an encode's frame can be).
    const auto map_of = [](std::vector<int64_t> sharp) {
        subtitles::PictureTimes map;
        for (int h = 0; h < 110; h++) {
            map.half_time_s.push_back(h * 1001.0 / 60000.0);
            map.half_frame.push_back(h / 2);
        }
        for (int k = 0; k < 40; k++) {
            map.other_time_s.push_back(k * 1001.0 / 24000.0);
            map.first_half.push_back((5 * k + 1) / 2);
        }
        map.first_half[20] += 2;
        map.knows_sharp = true;
        map.sharp_frames = std::move(sharp);
        return map;
    };
    const auto start_half = [&](bool shift_first, std::vector<int64_t> sharp) {
        subtitles::Data data;
        subtitles::Event line, layer;
        line.start_ms = 20 * 1001.0 / 24.0 - 10.0; // frame 20
        line.end_ms = 30 * 1001.0 / 24.0;
        layer = line; // a second line of the same times
        data.events = {line, layer};
        const subtitles::PictureMapMove moved =
            subtitles::move_by_picture_map(data, map_of(std::move(sharp)), 10, shift_first);
        CHECK_EQ(moved.read_back_wrong, int64_t{0});
        CHECK_EQ(data.events[0].start_ms, data.events[1].start_ms);
        CHECK_EQ(data.events[0].end_ms, data.events[1].end_ms);
        return moved.lines[0].start.half;
    };
    CHECK_EQ(start_half(false, {}), int64_t{52});  // the map alone: where it has the frame
    CHECK_EQ(start_half(true, {}), int64_t{50});   // the shift first: where the frame belongs
    CHECK_EQ(start_half(true, {20}), int64_t{52}); // a change of scene is exact
}
