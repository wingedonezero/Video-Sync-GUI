// One subtitle picture read: the model's lines checked against the picture's
// own pixels, each line's box shrunk to its pixels, the lines grouped into
// what becomes one subtitle event each.
//
// Port of the per-subtitle part of the Python app's
//   python/vsg_core/subtitles/ocr/pipeline.py   OCRPipeline._process_subtitles_vlm
// (steps 1 to 3.5 and 6, with _can_group, _group_lines, _group_lines_pgs and
// _extract_line_dominant_color). The model is not called from here: the
// caller hands in two functions that give its answer for a picture, so this
// runs and is tested without a GPU.
//
// What happens to a picture:
//   1. The model is asked for the lines of text and their boxes; the lines
//      are put in reading order (top to bottom, then left to right).
//   2. The picture's pixels (alpha above 10) are checked against the boxes:
//        empty         no pixels and no lines: nothing to do
//        paddle_empty  pixels but no lines: the model is asked again for the
//                      text alone, which then gets the box of all pixels
//        outside       50 or more pixels lie more than 5 outside every box
//        bleed         ... but within 13 of one
//        clean         everything else
//      The check only labels the picture; a picture that is not clean is
//      read like any other.
//   3. Each box is shrunk to the pixels inside it (the model's boxes are in
//      thousandths of the frame, so they are a pixel or two off).
//   4. The lines are grouped: "bot" (dialogue at the bottom, one event of
//      several lines), "top" (the same at the top), "pos" (anything else:
//      a sign, one event per line with its own position). A DVD picture is
//      grouped by walking up from the bottom line and down from the top
//      one; a Blu-ray picture by the disc's own objects.
//   5. Every line's text goes through the fix-ups (a function handed in),
//      and each group becomes one result.

#ifndef VSG_OCR_READING_H
#define VSG_OCR_READING_H

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "base/error.h"
#include "ocr/spotting.h"
#include "subtitles/image_subs.h"

namespace vsg::ocr {

// The model, as two questions about a picture. Each gives the model's answer
// as it wrote it (src/gpu/paddle_ocr.h), or the reason it could not be asked.
struct Recogniser {
    std::function<Result<std::string>(const subtitles::RgbaImage &)> spotting;  // lines of text with boxes
    std::function<Result<std::string>(const subtitles::RgbaImage &)> text_only; // the text alone; may be empty
};

// A line of text with its box.
struct Line {
    int64_t x1 = 0;
    int64_t y1 = 0;
    int64_t x2 = 0;
    int64_t y2 = 0;
    int64_t line_id = 0; // from 1, in reading order
    std::string text;

    int64_t center_x() const { return floor_half(x1 + x2); }
    int64_t center_y() const { return floor_half(y1 + y2); }
    int64_t height() const { return y2 - y1; }
    int64_t width() const { return x2 - x1; }

    // Python's // 2
    static int64_t floor_half(int64_t sum) { return sum >= 0 ? sum / 2 : -((-sum + 1) / 2); }
};

// Lines that become one event.
struct Region {
    std::string zone; // "bot", "top" or "pos"
    std::vector<Line> lines;
    double confidence = 1.0;          // how well the lines of a group fit together, 1 for a single line
    std::vector<std::string> reasons; // why the lines were grouped so

    int64_t top_y() const;
    int64_t bot_y() const;
    int64_t left_x() const;
    int64_t right_x() const;
    int64_t center_x() const { return Line::floor_half(left_x() + right_x()); }
    int64_t center_y() const { return Line::floor_half(top_y() + bot_y()); }
};

// What the pixel check called the picture, with the counts it went by.
struct PixelCheck {
    std::string status;                                   // "empty", "paddle_empty", "outside", "bleed", "clean"
    std::vector<std::pair<std::string, int64_t>> details; // "max_pixel", "total_pixels", "outside_pixels"
};

struct Reading {
    // One check, or two when nothing was read at first and the second
    // question gave a text: "paddle_empty", then what the picture is with
    // that text's box.
    std::vector<PixelCheck> checks;
    bool recovered = false;           // the text came from the second question
    std::vector<SpottedLine> spotted; // the model's lines in reading order
    std::vector<Line> model_lines;    // the same as lines with the model's own boxes
    std::vector<Line> lines;          // with the boxes shrunk to the pixels
    std::vector<Region> regions;      // empty: the picture gives no event
    std::string raw_text;             // every line's text, one per line
};

// Reads one picture. `pgs_objects`: the disc's objects of a Blu-ray
// subtitle (it may be an empty list); null for a DVD subtitle. Fails only
// when the first question to the model fails; a failed second question
// counts as no text.
Result<Reading> read_picture(const subtitles::RgbaImage &image, const std::vector<subtitles::PgsObject> *pgs_objects,
                             const Recogniser &recogniser);

// The two groupings on their own.
std::vector<Region> group_lines(const std::vector<Line> &lines, int64_t frame_width, int64_t frame_height);
std::vector<Region> group_lines_pgs(const std::vector<Line> &lines, const std::vector<subtitles::PgsObject> &objects,
                                    int64_t frame_width, int64_t frame_height);
// Where a Blu-ray object as a whole sits: "bot", "top" or "pos".
std::string pgs_object_zone(const subtitles::PgsObject &object, int64_t frame_width, int64_t frame_height);

// The colour of a line: the middle value of each of R, G and B over the
// pixels in the box whose alpha is above 30. Empty when there are none.
std::vector<int> line_colour(const subtitles::RgbaImage &image, int64_t x1, int64_t y1, int64_t x2, int64_t y2);

// ---- from a reading to results ----

// What the fix-ups made of one line (the Python app's ProcessResult).
struct TextFix {
    std::string text;
    std::vector<std::pair<std::string, int64_t>> fixes_applied; // by name, in the order they were first applied
    std::vector<std::string> unknown_words;
    bool was_modified = false;
};

// The fix-ups: a line's text as read, the confidence the pipeline gives
// every line (90), the subtitle's start as text. A failure leaves the line
// as it was read.
using TextProcessor =
    std::function<Result<TextFix>(const std::string &text, double confidence, const std::string &timestamp)>;

// Which Blu-ray lines keep the colour they have on the disc, by zone.
struct KeepColours {
    bool bot = false;
    bool top = false;
    bool pos = false;
};

// One line through the fix-ups, for the report and the debug folder.
struct ProcessedLine {
    std::string raw;
    TextFix fix;       // as the processor gave it; empty when it failed
    std::string error; // the processor's failure, when it failed
};

// One event to be (the Python app's OCRSubtitleResult, the fields the
// pipeline fills).
struct OcrResult {
    int64_t index = 0;
    double start_ms = 0;
    double end_ms = 0;
    std::string text; // the group's lines after the fix-ups, "\n" between them
    double confidence = 0;
    std::string raw_ocr_text;
    std::vector<std::pair<std::string, int64_t>> fixes_applied;
    std::vector<std::string> unknown_words;
    int64_t x = 0; // the group's box
    int64_t y = 0;
    int64_t width = 0;
    int64_t height = 0;
    int64_t frame_width = 0;
    int64_t frame_height = 0;
    bool is_forced = false;
    std::vector<std::vector<int>> subtitle_colors; // each line's colour, when kept
    std::vector<int> dominant_color;               // the first of them
    std::string zone;
    int64_t pos_x = 0; // a positioned line: its left edge and its middle height; 0 and 0 otherwise
    int64_t pos_y = 0;

    std::vector<ProcessedLine> lines; // not in the Python record: each line's way through the fix-ups
};

// HH:MM:SS.mmm of a time in ms (a negative time as 0): how a subtitle's
// times are written in the log, the report and the debug files.
std::string timestamp_text(int64_t ms);

// The results of one read picture, one per region. `subtitle` gives the
// number, times and forced mark; `image` is the picture that was read.
std::vector<OcrResult> results_of(const Reading &reading, const subtitles::ImageSubtitle &subtitle,
                                  const subtitles::RgbaImage &image, bool is_pgs, const KeepColours &keep,
                                  const TextProcessor &process);

} // namespace vsg::ocr

#endif
