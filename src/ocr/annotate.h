// The pictures of the OCR debug folder: a subtitle's picture with the lines'
// boxes drawn on it and numbered, and with the groups' boxes drawn on it in
// the colour of where each group goes (bottom, top, positioned). Drawn with
// OpenCV, as the Python app draws them: this is the one file of the app
// that includes it.
//
// Port of python/vsg_core/subtitles/ocr/annotator.py (annotate_image,
// rgba_to_rgb_on_black) and of _draw_region_debug in ocr/pipeline.py.
//
// The Python app does not say which OpenCV it wants and gets the newest when
// it is set up. Boxes come out the same from every release; the small text
// of the labels does not (4.x, 5.0 and 5.1 each draw it differently). Ours is
// 5.1.0 (libs/opencv); the pictures are the Python app's with that release.

#ifndef VSG_OCR_ANNOTATE_H
#define VSG_OCR_ANNOTATE_H

#include <cstdint>
#include <vector>

#include "ocr/reading.h"
#include "subtitles/image_subs.h"

namespace vsg::ocr {

// A picture of three bytes a pixel (R, G, B), row after row from the top.
struct RgbImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;
};

// The picture laid on black: each colour times its alpha, cut off to a whole number.
RgbImage rgba_on_black(const subtitles::RgbaImage &image);

// Each line's box, four pixels out on every side, in one of six colours by
// the line's number, with the number above it (inside when there is no room above).
RgbImage annotate_lines(const RgbImage &picture, const std::vector<Line> &lines);

// Each group's outline (green: bottom, blue: top, red: positioned; thicker
// for a group of several lines), every line's own box in it, a label (the
// zone, the number of lines, how sure the grouping was), and beside a group
// of several lines the gap between each two of them in pixels.
RgbImage draw_regions(const RgbImage &picture, const std::vector<Region> &regions, int64_t frame_width,
                      int64_t frame_height);

} // namespace vsg::ocr

#endif
