// The OCR model's answer as lines of text with their boxes.
//
// Asked "Spotting:", the model (src/gpu/paddle_ocr.h) answers with one line
// of text per line it sees, each followed by eight position tokens:
//
//   Hello there<|LOC_201|><|LOC_856|><|LOC_796|><|LOC_856|><|LOC_796|><|LOC_914|><|LOC_201|><|LOC_914|>
//
// the four corners of the line's box (x and y of each, clockwise from the
// top left), in thousandths of the frame. Asked "OCR:", it answers with the
// text alone.
//
// Port of the Python app's
//   python/vsg_core/subtitles/ocr/vlm_backends/paddleocr_vl.py        _parse_spotting_output
//   python/vsg_core/subtitles/ocr/vlm_backends/paddleocr_vl_torch.py  what _generate, spotting_direct and
//                                                                     ocr_single do to the model's text

#ifndef VSG_OCR_SPOTTING_H
#define VSG_OCR_SPOTTING_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vsg::ocr {

// A box in pixels of the frame: left, top, right, bottom (the last two one past the box).
struct Box {
    int64_t x1 = 0;
    int64_t y1 = 0;
    int64_t x2 = 0;
    int64_t y2 = 0;

    bool operator==(const Box &) const = default;
};

struct SpottedLine {
    std::string text;
    std::optional<Box> box; // nothing: the model gave fewer than eight position tokens
};

// A "Spotting:" answer as the model wrote it (end token included) into its
// lines, in the answer's order. A line with no text is left out. The box is
// the upright box around the four corners, in pixels, each edge cut down to
// a whole number.
// Not matched: a position number above a thousand billion (the model's go to 1000).
std::vector<SpottedLine> parse_spotting(std::string_view answer, int64_t frame_width, int64_t frame_height);

// An "OCR:" answer as the model wrote it into its text: the end token and
// anything else written "<|...|>" taken out, whitespace trimmed.
std::string text_only_answer(std::string_view answer);

} // namespace vsg::ocr

#endif
