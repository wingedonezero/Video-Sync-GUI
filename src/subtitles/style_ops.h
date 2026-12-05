// What a job may do to a track's styles and layout: change style values,
// swap fonts, scale font sizes, keep or drop lines by style, and move the
// whole script onto another video's picture ("rescale").
//
// Port of python/vsg_core/subtitles/operations/style_ops.py, and of the two
// colour conversions of style_engine.py that a style patch uses.
//
// Rescale is Aegisub's resolution resampler, with the aspect handling chosen
// from the two videos' displayed shapes: the same shape is a plain scale,
// a different shape adds borders (positions and margins move by the border).
// Every position, size, clip and drawing in the lines' override tags is
// scaled with it.
//
// Differences from the Python app, on purpose:
//   * a style patch names a field and gives a value of that field's kind
//     (a number for a size, a text for a font); the Python app stores
//     whatever it is given, a text in a number's place included, and fails
//     later when the file is written. A value of the wrong kind is refused
//     here with a warning in the log, as is a name that is no field;
//   * the lists of styles a filter reports (found, missing) are in
//     alphabetical order; the Python app's come out in an order that
//     changes from run to run.

#ifndef VSG_SUBTITLES_STYLE_OPS_H
#define VSG_SUBTITLES_STYLE_OPS_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/error.h"
#include "subtitles/data.h"

namespace vsg::subtitles {

// A ratio of two whole numbers (a display or pixel aspect).
struct Ratio {
    int64_t num = 1;
    int64_t den = 1;
};

using Size = std::pair<int64_t, int64_t>; // width, height

// Where a script's coordinates land in the target script: a point (x, y) at
// (x * scale_x + offset_x, y * scale_y + offset_y). Sizes follow scale_y
// (Aegisub's convention), the explicitly horizontal \xbord and \xshad
// scale_x. text_x multiplies a style's ScaleX and \fscx so that glyphs keep
// their displayed shape when a script pixel's shape changes.
//
// Some sizes are not in script pixels but in LayoutRes pixels (the video's
// stored pixels when the script has no LayoutRes): \blur and \be always,
// borders and shadows when ScaledBorderAndShadow is off. layout_res is the
// LayoutRes that keeps them the same relative to the text; those tags then
// only take video_x / video_y, the small correction for it being whole
// pixels.
struct RescaleGeometry {
    double scale_x = 1.0;
    double scale_y = 1.0;
    double offset_x = 0.0;
    double offset_y = 0.0;
    double text_x = 1.0;
    std::optional<double> video_x;
    std::optional<double> video_y;
    bool scaled_borders = true;
    std::optional<Size> layout_res;

    // The factor of a size tag (its name in small letters, no backslash); nothing when it is no size tag.
    std::optional<double> size_factor(std::string_view tag) const;
    // Nothing in the script moves or changes size.
    bool is_identity() const;
};

// A script covering one picture mapped onto another, by displayed shape,
// worked out in exact fractions. play_res: the script's PlayRes; target: the
// target video's stored size; source_dar: the display aspect of the script's
// own video (nothing: PlayRes is taken as square pixels); target_sar: the
// pixel aspect of the target's stored pixels; layout_res: the script's
// LayoutRes; source_size: the stored size of the script's own video. Every
// size must be above 0.
RescaleGeometry rescale_geometry(Size play_res, Size target, std::optional<Ratio> source_dar = std::nullopt,
                                 Ratio target_sar = {1, 1}, std::optional<Size> layout_res = std::nullopt,
                                 std::optional<Size> source_size = std::nullopt, bool scaled_borders = true);

// The parts of a rescale that work on one text:
// a line's text, every override tag scaled (drawings after \p too);
std::string scale_override_tags(const std::string &text, const RescaleGeometry &geometry);
// a drawing's coordinates (the numbers alternate x and y, a command letter starts again at x);
std::string scale_drawing(const std::string &drawing, double scale_x, double scale_y, double offset_x = 0.0,
                          double offset_y = 0.0);
// the pixel values of a "Scroll up", "Scroll down" or "Banner" effect.
std::string scale_effect(const std::string &effect, const RescaleGeometry &geometry);

// Rescales a track to the target video's stored size. A script without a
// PlayRes only gets one. Fails (SubtitleValueInvalid) when PlayResX or
// PlayResY is no whole number, where the Python app stops with an error.
Result<OperationResult> apply_rescale(Data &data, Size target, std::vector<std::string> &log,
                                      std::optional<Ratio> source_dar = std::nullopt, Ratio target_sar = {1, 1},
                                      std::optional<Size> source_size = std::nullopt);

// One style's changes: the style's name, and field names with their new values, in order.
using StylePatch = std::pair<std::string, Fields>;
OperationResult apply_style_patch(Data &data, const std::vector<StylePatch> &patches, std::vector<std::string> &log);

// Font names replaced in the styles: old name, new name.
OperationResult apply_font_replacement(Data &data, const std::vector<std::pair<std::string, std::string>> &replacements,
                                       std::vector<std::string> &log);

// A font given to styles by their names: style name, new font name (the style editor's font replacements, as a
// job keeps them on a row). A style that has the font already, and a style the list does not name, is left.
// (The Python job hands the same record to the operation above, which looks a style's font name up in it and
// so finds nothing: fixed here, the plan.)
OperationResult apply_font_replacement_by_style(Data &data,
                                                const std::vector<std::pair<std::string, std::string>> &by_style,
                                                std::vector<std::string> &log);

// Every style's font size times a factor between 0.1 and 10.
OperationResult apply_size_multiplier(Data &data, double multiplier, std::vector<std::string> &log);

// Keeps only the lines of these styles (mode "include") or drops them (any
// other mode). A line whose place is in forced_exclude always goes, one in
// forced_include always stays.
OperationResult apply_style_filter(Data &data, const std::vector<std::string> &styles, const std::string &mode,
                                   const std::vector<int64_t> &forced_include,
                                   const std::vector<int64_t> &forced_exclude, std::vector<std::string> &log);

// A colour as the style editor has it (#AARRGGBB, alpha 255 opaque) and as
// ASS has it (&HAABBGGRR, alpha 0 opaque). Nothing for a text whose first two
// characters are no hex number (the Python app stops with an error there).
std::optional<std::string> qt_color_to_ass(std::string_view qt_color);
std::optional<std::string> ass_color_to_qt(std::string_view ass_color);

} // namespace vsg::subtitles

#endif
