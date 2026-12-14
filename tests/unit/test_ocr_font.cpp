// Which OCR font a job's Source 1 gets (src/ocr/track.h, font_for_source1).

#include <string>

#include "check.h"
#include "ocr/track.h"

using vsg::ocr::font_for_source1;

TEST(a_small_source_1_gets_the_sd_font_and_a_1080_one_the_other) {
    const std::string hd = "Roboto Regular", sd = "Open Sans";
    CHECK(font_for_source1(720, 480, hd, sd) == sd);   // NTSC DVD
    CHECK(font_for_source1(720, 576, hd, sd) == sd);   // PAL DVD
    CHECK(font_for_source1(1280, 720, hd, sd) == sd);  // under 1080 lines and under 1920 wide
    CHECK(font_for_source1(1920, 1080, hd, sd) == hd); // Blu-ray
    CHECK(font_for_source1(3840, 2160, hd, sd) == hd); // UHD: the HD font for now
    CHECK(font_for_source1(1920, 800, hd, sd) == hd);  // a cropped 1080p encode is not small
    CHECK(font_for_source1(1440, 1080, hd, sd) == hd);
}

TEST(no_sd_font_set_leaves_every_source_1_with_the_one_font) {
    CHECK(font_for_source1(720, 480, "Roboto Regular", "") == "Roboto Regular");
    CHECK(font_for_source1(720, 480, "Roboto Regular", "  ") == "Roboto Regular");
    CHECK(font_for_source1(720, 480, "", "").empty());
}
