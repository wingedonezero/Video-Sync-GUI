// What the style editor shows of a subtitle track when it opens: the lines
// of its table, and the styles with how many lines use each. Port of the
// Python app's vsg_qt/subtitle_editor: events_table.py (_populate_row),
// utils/cps.py, utils/time_format.py, tabs/filtering_tab.py
// (_populate_styles) and the colours of tabs/styles_tab.py
// (_load_style_attributes).

#ifndef VSG_SUBTITLES_EDITOR_H
#define VSG_SUBTITLES_EDITOR_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/error.h"
#include "subtitles/data.h"

namespace vsg::subtitles {

// A time as the lines table shows it: "H:MM:SS.cc", cut (not rounded) to
// centiseconds; a time before 0 is shown as 0.
std::string editor_time(double ms);

// How many characters of a line are read in a second: the text without its
// override blocks ({...}), with \N, \n and \h counted as one space each and
// the spaces at both ends left out, over the line's length. 0 for a line
// that has no length (or ends before it starts).
double chars_per_second(const std::string &text, double duration_ms);

// The table's CPS cell: the number without decimals ("-" when it is not
// above 0), the cell's colour (green below 15, light grey below 20, orange
// below 25, red from there; grey when not above 0) and what is shown when
// the mouse rests on it (nothing when not above 0).
struct CpsCell {
    std::string text;
    int red = 128, green = 128, blue = 128;
    std::string tip;
};
CpsCell cps_cell(double cps);

// One row of the lines table.
struct EditorLine {
    int64_t number = 0; // counted from 1
    int64_t layer = 0;
    std::string start; // as shown
    std::string end;
    double start_ms = 0.0;
    double end_ms = 0.0;
    CpsCell cps;
    std::string style;
    std::string actor;
    std::string text;     // as shown: "* " before a text that has an override block
    bool comment = false; // the row is drawn in grey
};

// One style: its values, how many lines that are no comment use it, and its
// four colours as the Styles tab holds them (#AARRGGBB; nothing for a
// colour that is no hex number, where the Python tab stops with an error).
struct EditorStyle {
    Style style;
    int64_t lines = 0;
    std::optional<std::string> primary;
    std::optional<std::string> secondary;
    std::optional<std::string> outline;
    std::optional<std::string> back;
};

struct EditorView {
    std::vector<EditorStyle> styles; // in the file's order
    std::vector<EditorLine> lines;   // every line, comments too, in the file's order
};

EditorView editor_view(const Data &data);

// A track as the editor holds it, of the track as its file was read (path:
// that file). SubRip is edited as ASS: written as an ASS file and read
// again, as the Python app does on disk before its editor opens (times cut
// to centiseconds, the writer's style); here no file is written, and
// `converted` says that it was done. Everything else is held as it was read.
Result<Data> editor_data(Data read, const std::string &path, bool *converted = nullptr);

} // namespace vsg::subtitles

#endif
