// What a front end shows a subtitle track with in the style editor, and the
// rules its controls ask: the engine's names for them. A window holds the
// document the engine gave it (Engine::edit_row, an EventEditTrack) and
// changes it only through these; the pictures of its preview are the
// engine's (Engine::preview_open, preview_show).

#ifndef VSG_ENGINE_EDITOR_H
#define VSG_ENGINE_EDITOR_H

#include <string>
#include <vector>

#include "media/subtitle_draw.h"
#include "subtitles/editor.h"
#include "subtitles/files.h"
#include "subtitles/font_file.h"

namespace vsg::editor {

using subtitles::EditorDoc;   // a track with what is changed in it
using subtitles::EditorLine;  // one row of the lines table
using subtitles::EditorStyle; // a style with its line count and colours
using subtitles::EditorView;  // what the table and the lists show of a track
using subtitles::FontChoice;  // one entry of a style's list of fonts
using subtitles::FontFile;    // a font file of the user's fonts folder, with its names
using subtitles::FontRow;     // one row of the Fonts panel: a style, its font, its list
using subtitles::StyleForm;   // what the Styles tab's controls hold for a style

using subtitles::apply_editor_step;      // one thing done in the editor (a JSON object: a control set, Reset, ...)
using subtitles::editor_time;            // a time as the window shows it
using subtitles::editor_view;            // the table and the lists of a document's track
using subtitles::filter_config_json;     // the records the editor hands back at OK ...
using subtitles::filter_said;            // the filter's count line
using subtitles::flagged_lines;          // the lines the filter drops that hold an effect tag
using subtitles::font_replacements_json; // ...
using subtitles::font_rows;              // the Fonts panel's rows
using subtitles::kept_lines;             // the lines the filter keeps
using subtitles::next_flagged;           // "Next": the flagged line after the one picked
using subtitles::overlapping_lines;      // the lines on screen together with a line
using subtitles::picked_fonts;           // "Apply Replacements": the rows' picks as replacements
using subtitles::replacement_font_files; // the font files the preview draws the replacements with
using subtitles::style_changes;          // the values that are not the file's
using subtitles::style_form;             // a style in the controls
using subtitles::style_patch_json;       // ...

using media::first_frame_from; // the first frame from a time on: where a line that starts then is first seen
using media::frame_shown_at;   // the frame on screen at a time

// The document as the script the preview draws (an ASS file's text).
inline Result<std::string> script_of(const EditorDoc &doc) {
    return subtitles::ass_bytes(doc.data);
}

// The styles the track's lines use: kept with a signs track's filter (jobs::StyleEdits).
inline std::vector<std::string> styles_in_use(const EditorDoc &doc) {
    std::vector<std::string> names;
    // (as the file's lines use them: a line given another style here is no change of the file)
    for (const auto &[name, count] : doc.file.style_counts()) names.push_back(name);
    return names;
}

using subtitles::has_override_block; // does a line hold an override block: style edits may then not show on it
using subtitles::script_edits_json;  // the script edits (resample, stripped lines, lines' styles) as a row keeps them
using subtitles::script_size;        // a script's resolution: what "Resample..." starts from
using subtitles::strip_tags_said;    // what "Strip Tags" says of what it did

} // namespace vsg::editor

#endif
