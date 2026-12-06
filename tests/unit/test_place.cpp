// Where in a seam the correction's edit goes (src/stepping/place.h).

#include <cmath>
#include <string>
#include <vector>

#include "check.h"
#include "stepping/place.h"

using namespace vsg::stepping;

namespace {

constexpr int64_t kRate = 48000;

// Ten seconds of a tone, silent from `quiet_from` to `quiet_to` (seconds).
std::vector<float> track(double quiet_from, double quiet_to) {
    std::vector<float> out(10 * kRate);
    for (size_t i = 0; i < out.size(); i++) {
        const double t = static_cast<double>(i) / kRate;
        out[i] = t >= quiet_from && t < quiet_to ? 0.0F : static_cast<float>(0.3 * std::sin(t * 2764.6));
    }
    return out;
}

Seam seam(double from, double to, double before_ms, double after_ms) {
    Seam s;
    s.index = 1;
    s.found = true;
    s.before_end_s = from;
    s.after_start_s = to;
    s.delay_before_ms = before_ms;
    s.delay_after_ms = after_ms;
    return s;
}

} // namespace

TEST(silence_goes_in_where_every_track_is_quiet) {
    // the seam's own track is quiet from 4.0 s to 5.0 s; the other only from 4.6 s to 5.0 s
    const std::vector<float> one = track(4.0, 5.0), two = track(4.6, 5.0);
    const std::vector<PlaceTrack> tracks = {{"jpn", one}, {"eng", two}};
    const std::vector<Seam> seams = {seam(4.0, 5.0, 0, 500)};
    std::vector<std::string> log;
    const std::vector<Placement> placed = place_edits(seams, tracks, kRate, log);
    CHECK_EQ(placed.size(), 1U);
    CHECK(placed[0].placed);
    // the middle of what is quiet in both
    CHECK(std::abs(placed[0].src_time_s - 4.8) < 0.012);
    CHECK(std::abs(placed[0].quiet_from_s - 4.6) < 0.012);
}

TEST(a_seam_that_is_quiet_in_no_place_for_every_track_is_not_placed) {
    const std::vector<float> one = track(4.0, 5.0), two = track(8.0, 9.0); // the other track sounds right through it
    const std::vector<PlaceTrack> tracks = {{"jpn", one}, {"eng", two}};
    const std::vector<Seam> seams = {seam(4.0, 5.0, 0, 500)};
    std::vector<std::string> log;
    const std::vector<Placement> placed = place_edits(seams, tracks, kRate, log);
    CHECK(!placed[0].placed);
    CHECK_EQ(placed[0].reason, std::string("no_quiet_place"));
    CHECK(placed[0].quietest_db.size() == 2 && placed[0].quietest_db[1].second > -30);
}

TEST(audio_is_taken_out_where_both_its_ends_are_quiet) {
    // 300 ms go; the seam is a second of quiet: what goes begins and ends inside it
    const std::vector<float> one = track(4.0, 5.0);
    const std::vector<PlaceTrack> tracks = {{"jpn", one}};
    std::vector<std::string> log;
    const std::vector<Seam> fits = {seam(4.0, 5.0, 300, 0)};
    const Placement placed = place_edits(fits, tracks, kRate, log)[0];
    CHECK(placed.placed);
    CHECK(placed.src_time_s > 4.0 && placed.src_time_s + 0.3 < 5.0);
    // 1.5 s cannot go out of a seam of one
    const std::vector<Seam> too_long = {seam(4.0, 5.0, 1500, 0)};
    const Placement not_placed = place_edits(too_long, tracks, kRate, log)[0];
    CHECK(!not_placed.placed);
    CHECK_EQ(not_placed.reason, std::string("seam_too_short"));
}
