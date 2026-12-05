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
#include <string_view>
#include <vector>

#include "base/error.h"
#include "subtitles/data.h"
#include "subtitles/font_file.h"
#include "subtitles/style_ops.h"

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

// ---- the editor's document: a track with what is changed in it ----
//
// Port of the Python editor's state (vsg_qt/subtitle_editor/state/
// editor_state.py) and of what its tabs do to it (tabs/styles_tab.py,
// tabs/filtering_tab.py; editor_window.py for the font replacements). What
// the editor hands back are records kept on the set-up's row: the style
// changes, the font replacements, the filter, and the script edits (a
// resample, lines without their tags, lines given another style).
//
// The script edits are not the Python editor's to hand back: there a
// resample, "Strip Tags" and a line's "Change style..." change the editor's
// own copy of the file, which the job never sees (the plan: "Confirmed by a
// run"). Here they are a record like the others, and one function makes the
// edited track of a file and its records (apply_script_edits, then the style
// changes): the editor's document is made by it again after every such
// edit, and the job is to make its track by it, so the two cannot differ.

// A font replacement for one style.
struct FontReplacement {
    std::string style;
    std::string original_font;
    std::string new_font_name;
    std::optional<std::string> font_file_path;
    bool operator==(const FontReplacement &) const = default;
};

// Which lines a track made of another's keeps (a signs track).
struct FilterConfig {
    std::string mode = "exclude";        // "include": only the styles' lines; "exclude": all but theirs
    std::vector<std::string> styles;     // a set
    std::vector<int64_t> forced_include; // lines kept whatever their style (counted from 0), sorted
    std::vector<int64_t> forced_exclude; // lines dropped whatever their style, sorted
    bool operator==(const FilterConfig &) const = default;
};

// What is done to the script itself, kept by the place of a line (counted
// from 0, comments too).
struct ScriptEdits {
    std::optional<Size> resample;                        // the size the script is resampled to
    std::vector<int64_t> stripped;                       // lines whose style tags are taken out, sorted
    std::vector<std::pair<int64_t, std::string>> styles; // lines given another style, by line
    bool empty() const { return !resample && stripped.empty() && styles.empty(); }
    bool operator==(const ScriptEdits &) const = default;
};

// Does a text hold an override block: "{", at least one character that is
// no "}", then "}".
bool has_override_block(const std::string &text);
// "Strip Tags" on one line's text (the Styles tab's rule): in a text with
// an override block, everything from a backslash that one of these names
// follows up to the next backslash or "}" is taken out, wherever it stands:
// c 1c 2c 3c 4c fn fs bord shad b i u s an pos move fad fade org clip frx
// fry frz fax fay fscx fscy fsp fe q r t p (so \blur, \be, \iclip and
// \pbo go with \b, \i and \p; \k, \K, \alpha, \1a, \a, \xbord
// stay; capital letters are other tags). Blocks left empty are taken out.
// A text without an override block stays as it is.
std::string strip_style_tags(const std::string &text);
// The track the script edits make of a file, in this order: a line gets its
// other style (a line or a style the track has not is passed over), a
// line's tags are taken out, the script is resampled. Fails when the
// resample cannot be done (a resolution in the script that is no whole
// number). The style changes come after it.
Result<Data> apply_script_edits(const Data &file, const ScriptEdits &edits);
// A script's resolution (PlayResX, PlayResY); 0 where it has none or the
// value is no whole number.
Size script_size(const Data &data);

struct EditorDoc {
    Data data;                   // the track as it is now
    std::vector<Style> original; // its styles before the style changes: the file's, resampled when the script is
    FilterConfig filter;
    std::vector<FontReplacement> fonts;
    Data file;         // the track as it was read: what the script edits are made on anew
    ScriptEdits edits; // the script edits as they stand
};

// The document a track opens as, with the row's records of an earlier visit:
// the style changes are put on the styles (a style or a value the track has
// not is passed over), the filter is taken as it is (of its styles, those
// the track has are kept when it has any of them).
// The script edits are made first (a resample that cannot be done is left
// out of the document; its edits then have none).
EditorDoc open_editor(Data data, const std::vector<StylePatch> &style_patch = {},
                      const std::optional<FilterConfig> &filter = std::nullopt, std::vector<FontReplacement> fonts = {},
                      ScriptEdits edits = {});

// "Resample..." to a size (each side from 1 to 9999): the script is
// resampled from the file anew, whatever it was resampled to before, and the
// style values that were changed go along scaled as the script is from the
// size it has now. The file's own size takes the resample away.
Result<void> resample_script(EditorDoc &doc, Size size);
// "Strip Tags" on these lines: how many lost a tag (a line that is not
// there, has no tag to lose or was stripped before is none).
size_t strip_tags(EditorDoc &doc, const std::vector<int64_t> &lines);
// A stripped line gets the tags of the file back: how many did.
size_t restore_tags(EditorDoc &doc, const std::vector<int64_t> &lines);
// A line's "Change style...": false for a line or a style the track has not.
// The style the file has for the line takes the change away.
bool set_line_style(EditorDoc &doc, int64_t line, const std::string &style);
// What "Strip Tags" says of what it did, and whether it did anything.
struct StripSaid {
    std::string text;
    bool done = false;
};
StripSaid strip_tags_said(size_t selected, size_t changed);

// What the Styles tab's controls hold for a style. The controls cannot hold
// every value a file can: the size is kept between 1 and 500 and the border
// and the shadow between 0 and 20, each with two decimals (base/numbox.h);
// a margin between 0 and 9999; a switch is on for anything but 0; a colour
// is #AARRGGBB.
struct StyleForm {
    std::string fontname;
    double fontsize = 0;
    std::string primary, secondary, outline_color, back;
    bool bold = false, italic = false, underline = false, strikeout = false;
    double outline = 0, shadow = 0;
    int64_t margin_l = 0, margin_r = 0, margin_v = 0;
    bool operator==(const StyleForm &) const = default;
};
// Nothing for a style with a colour that is no hex number (the Python tab
// stops with an error when such a style is picked).
std::optional<StyleForm> style_form(const Style &style);
// A control changed: every control's value is written to the style, as the
// Python tab does it (so the size, the borders, the margins, the switches
// and the colours of the style become what the controls can hold, changed
// or not). False for a style the track has not, or a colour that is none.
bool apply_style_form(EditorDoc &doc, const std::string &style, const StyleForm &form);
// "Reset": the style as the file has it.
bool reset_style(EditorDoc &doc, const std::string &style);

// "Apply Replacements" with these (none: "Clear All"): a style named gets
// the new font's name (an empty name leaves it as it is); every other style
// gets the font the file has for it back, a name typed in the Styles tab
// included.
void set_font_replacements(EditorDoc &doc, std::vector<FontReplacement> replacements);

// The filter. The mode is "include" or "exclude" (false for another).
bool set_filter_mode(EditorDoc &doc, const std::string &mode);
// The styles ticked: those of them the track has. Ticking what is ticked
// already changes nothing (a style the track has not, taken over from an
// earlier visit, then stays in the filter).
void set_filter_styles(EditorDoc &doc, const std::vector<std::string> &styles);
// A line forced in, forced out, or left to its style again. A line that is
// not there is passed over.
void force_include(EditorDoc &doc, int64_t line);
void force_exclude(EditorDoc &doc, int64_t line);
void clear_forced(EditorDoc &doc, int64_t line);
// The lines the filter keeps, counted from 0: comments always.
std::vector<int64_t> kept_lines(const EditorDoc &doc);

// ---- what the lines table works out (events_table.py; the count line of
// tabs/filtering_tab.py) ----

// The lines that are on screen together with a line (its row is picked):
// every other line that is no comment and starts before the line ends and
// ends after it starts. None for a line that is not there.
std::vector<int64_t> overlapping_lines(const Data &data, int64_t line);
// Does a text hold a tag that makes a sign, a karaoke or an effect of it:
// \pos( \move( \org( \fad( \fade( \t( \clip( \iclip( (spaces may
// stand before the bracket), \k \kf \ko with a digit, \an1 to \an9,
// \p1 to \p9; in any case of letters, as Python's re matches them (the
// Kelvin sign is a k, the long s an s, the dotless i an i; a digit is any
// decimal digit).
bool has_effect_tags(const std::string &text);
// "Flag excluded lines with effects": the lines the filter drops that hold
// such a tag (a sign or a song that may be styled as dialogue), in order.
std::vector<int64_t> flagged_lines(const EditorDoc &doc);
// "Next": the first flagged line after the line picked (-1: none is
// picked), from the top again after the last. -1 when none is flagged.
int64_t next_flagged(const std::vector<int64_t> &flagged, int64_t picked);
// The filter's count line: "Result: N events kept, M events removed
// (total: T)" ("included" in include mode), comments left out of all three.
std::string filter_said(const EditorDoc &doc);

// ---- the Fonts panel (tabs/fonts_tab.py) ----

// One entry of a style's list of fonts to put in its place.
struct FontChoice {
    std::string shown;       // as the list shows it
    std::string path;        // the font's file; empty for "(none)" and for a name that is in no file of the folder
    std::string libass_name; // the name the script is given for it; empty where there is no file
    bool operator==(const FontChoice &) const = default;
};
// What every style's list offers: "(none)", then the fonts of the user's
// fonts folder by their family's name (in small letters; fonts of one name
// in the order they are given: scan_fonts' order, by path). A font is shown
// by its full name when that says more than the family's, else by its
// family's name with its style in brackets when that is not "Regular". A
// file that could not be read as a font is in the list too, named by its
// file.
std::vector<FontChoice> font_choices(const std::vector<FontFile> &fonts);
// One row of the panel: a style that names a font (in the file: a font name
// typed in the Styles tab is not what is shown), with its list and what is
// picked in it. A style that has a replacement shows it: the entry of that
// replacement's file, else the first entry whose name starts with the
// replacement's name (the Python tab's rule), else an entry added for the
// name alone.
struct FontRow {
    std::string style, original_font;
    std::vector<FontChoice> choices;
    size_t current = 0;
};
std::vector<FontRow> font_rows(const EditorDoc &doc, const std::vector<FontFile> &fonts);
// "Apply Replacements": a replacement for every row with a font picked (a
// row at "(none)" has none), named as the script is to name the font, with
// the font's file. Given to set_font_replacements.
std::vector<FontReplacement> picked_fonts(const std::vector<FontRow> &rows);
// The font files a document's replacements name, each once, in the
// replacements' order: what the preview is drawn with beside the track's
// own fonts, as the output will carry them.
std::vector<std::string> replacement_font_files(const EditorDoc &doc);

// The style changes: for every style, the values that are not the file's.
std::vector<StylePatch> style_changes(const EditorDoc &doc);

// The three records as the layout file holds them (JSON; the names are the
// Python app's), and read from it. Empty text for no style changes and for
// no replacements; the filter always has a text.
std::string style_patch_json(const std::vector<StylePatch> &patch);
std::string font_replacements_json(const std::vector<FontReplacement> &fonts);
std::string filter_config_json(const FilterConfig &filter);
Result<std::vector<StylePatch>> style_patch_of(std::string_view json);
Result<std::vector<FontReplacement>> font_replacements_of(std::string_view json);
// Nothing for no text, null, or an empty object. The older names ("mode",
// "styles") are read too.
Result<std::optional<FilterConfig>> filter_config_of(std::string_view json);
// The script edits: {"resample": [1920, 1080], "stripped_lines": [3, 7],
// "line_styles": {"5": "Signs"}}, each name there only when it has
// something. Empty text for none.
std::string script_edits_json(const ScriptEdits &edits);
Result<ScriptEdits> script_edits_of(std::string_view json);

// One step done to a document, as a user does it in the editor (a JSON
// object with one name):
//   {"style": ["Default", {"fontsize": 60, "bold": true, "primarycolor": "#FF102030"}]}
//        the style picked and controls set: fontname, fontsize, primarycolor,
//        secondarycolor, outlinecolor, backcolor, bold, italic, underline,
//        strikeout, outline, shadow, marginl, marginr, marginv. A number is
//        what its control makes of it; a control set to what it holds is no
//        change (a name typed and a colour picked always are one)
//   {"reset": "Default"}
//   {"fonts": [{"style": "Default", "original_font": "Arial", "new_font_name": "Lato", "font_file_path":
//   "/f/Lato.ttf"}]}
//        the font replacements applied; none: cleared
//   {"filter-mode": "include"}   {"filter-styles": ["Signs", "OP"]}
//   {"force-include": 3}   {"force-exclude": 4}   {"clear-forced": 3}     lines counted from 0
//   {"resample": [1920, 1080]}
//   {"strip-tags": [3, 4]}   {"restore-tags": [3]}   {"line-style": [5, "Signs"]}
// A step that cannot be done (a style the track has not, a colour that is
// none, a name that is no step) is an error (EditStepRefused) and changes
// nothing.
Result<void> apply_editor_step(EditorDoc &doc, std::string_view step_json);
// {"steps": [...]}: each in turn, to the first that cannot be done.
Result<void> apply_editor_steps(EditorDoc &doc, std::string_view steps_json);

} // namespace vsg::subtitles

#endif
