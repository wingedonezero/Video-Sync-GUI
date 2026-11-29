// The results of a track's pictures made into a subtitle track: styles,
// events, the OCR records, repeats merged.
//
// Port of the Python app's
//   python/vsg_core/subtitles/ocr/output.py    create_subtitle_data_from_ocr, _fit_tag,
//                                              _merge_consecutive_duplicate_events
//   python/vsg_core/subtitles/ocr/line_fit.py  text_width, box_scale_percent
// (the branches of output.py that only the removed OCR engines reached,
// through "line_regions", are not ported).
//
// What a result becomes:
//   a positioned line   style Default, with {\an4\pos(x,y)} in front: its left
//                       edge and its middle height on the frame. When the
//                       font's widths are known, also \fscx and \fscy, so that
//                       the text is as wide as it was on the disc.
//   a bottom group      style Default, lines joined with \N
//   a top group         style Top, the same
// and a kept colour as {\1c&HBBGGRR&}.
//
// A disc shows a sign again in every picture while the dialogue under it
// changes (and the other way round). Such repeats come out as one event
// each, a few milliseconds apart, and would flicker: events of one style
// with the same text, from different pictures, no more than 200 ms apart
// (and no more than 3 pixels, when positioned) are made one.

#ifndef VSG_OCR_OUTPUT_H
#define VSG_OCR_OUTPUT_H

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ocr/reading.h"
#include "subtitles/data.h"

namespace vsg::ocr {

// The Python app's OutputConfig, the fields that are read.
struct OutputConfig {
    bool preserve_positions = true;         // merge repeats
    double bottom_threshold_percent = 75.0; // a box starting above this much of the frame counts as positioned
    std::string font_name = "Arial";
    int64_t font_size = 48;
    std::string primary_color = "&H00FFFFFF";
    std::string outline_color = "&H00000000";
    double outline_width = 2.0;
    double shadow_depth = 1.0;
    int64_t margin_v = 30;
};

// A font's widths: how far each character moves the pen, in the font's own
// units, and how many of those units the font size stands for (as libass
// sizes a font).
struct FontWidths {
    std::map<char32_t, int64_t> advances;
    int64_t height_units = 0;
};

// The width of a text at a font size, or nothing when the font lacks one of its characters.
std::optional<double> text_width(const FontWidths &widths, std::string_view text, double font_size);

// The scale (in percent) that makes a positioned line as wide as its box on
// the disc; never wider than the room libass wraps at (the frame less the
// style's margins) or the room to the frame's right edge. Nothing when no
// tag is wanted (nothing to measure, no room, or exactly 100).
std::optional<int64_t> box_scale_percent(double width, int64_t pos_x, int64_t box_width, int64_t play_res_x, int64_t margin_l, int64_t margin_r);

struct TrackSource {
    std::string source_file;
    std::string engine = "paddleocr-vl";
    std::string language = "eng";
    std::string source_format = "vobsub"; // "vobsub" or "pgs"
    std::pair<int64_t, int64_t> source_resolution = {720, 480};
    std::pair<int64_t, int64_t> output_resolution = {1920, 1080}; // PlayResX and PlayResY
};

// The track. `widths`: the OCR font's, for sizing positioned lines; null
// leaves them at the style's size. `pixel_verification`: the pixel check's
// counts, kept in the track's record.
subtitles::Data track_from_results(const std::vector<OcrResult> &results, const TrackSource &source, const OutputConfig &config, const FontWidths *widths,
                                   const std::vector<std::pair<std::string, int64_t>> &pixel_verification);

// The merging on its own: repeats are taken out of `events`, the first of
// each run kept with its end moved to the last one's.
void merge_repeated_events(std::vector<subtitles::Event> &events);

} // namespace vsg::ocr

#endif
