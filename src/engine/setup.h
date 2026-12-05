// The rules of a job's set-up, for a front end. A window (or the command
// line) is given a set-up by Engine::setup, changes it with these, and
// hands it to Engine::setup_save. They hold nothing and run nothing, so
// they are plain calls and not commands: what each does is in jobs/setup.h.

#ifndef VSG_ENGINE_SETUP_H
#define VSG_ENGINE_SETUP_H

#include "jobs/layout.h"
#include "jobs/setup.h"
#include "jobs/track_names.h"

namespace vsg::setup {

using jobs::add_external;          // a subtitle file that is in no source, among those to take from
using jobs::add_generated_track;   // a signs track: a second row made of a text subtitle track
using jobs::add_track;             // a source's track as a new last row
using jobs::available_sources;     // the sources in the order they are listed in
using jobs::can_make_signs;        // ... of which tracks one can be made
using jobs::clear_source_settings; // "Clear Source Settings"
using jobs::click_default;         // a click on a row's Default
using jobs::click_forced;          // a click on a subtitle row's Forced
using jobs::click_name;            // a click on a row's Set Name
using jobs::copy_style_edits;      // "Copy Style Edits" of a subtitle row
using jobs::edit_request;          // what the style editor needs of a subtitle row, or why it does not open
using jobs::EditRequest;
using jobs::find_track_names;  // the saved names that hold a text
using jobs::is_blocked_video;  // video is taken from Source 1 only
using jobs::issues_tip;        // the tip of a job whose layout no longer fits its files
using jobs::language_choices;  // the languages the track settings offer
using jobs::move_row;          // a row one place up or down
using jobs::paste_style_edits; // "Paste Style Edits" onto a subtitle row
using jobs::remove_row;
using jobs::script_edit_marks; // a row's script edits as a few words each ("Resampled 1920x1080", ...)
using jobs::set_attachments;
using jobs::set_chapter_source;
using jobs::set_source_settings;   // a source's settings: the window's values
using jobs::set_style_edits;       // the style editor closed with OK: its records onto the row
using jobs::set_sync_to;           // an external subtitle row timed to a source
using jobs::set_track_settings;    // a row's track settings: the window's values onto the row
using jobs::source_settings_of;    // ... what the window opens with
using jobs::source_settings_offer; // ... the source's audio tracks to choose from
using jobs::sync_to_choices;       // ... the sources it can be timed to
using jobs::track_settings_of;     // ... what the window opens with
using jobs::track_settings_offer;  // ... what it shows for a kind of track

using jobs::job_id;      // a job's id: its layout's file is named after it
using jobs::layout_text; // a layout as its file's text (JSON)
using jobs::rows_text;   // rows as JSON text

} // namespace vsg::setup

#endif
