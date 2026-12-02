// The rules of a job's set-up, for a front end. A window (or the command
// line) is given a set-up by Engine::setup, changes it with these, and
// hands it to Engine::setup_save. They hold nothing and run nothing, so
// they are plain calls and not commands: what each does is in jobs/setup.h.

#ifndef VSG_ENGINE_SETUP_H
#define VSG_ENGINE_SETUP_H

#include "jobs/layout.h"
#include "jobs/setup.h"

namespace vsg::setup {

using jobs::add_track;          // a source's track as a new last row
using jobs::available_sources;  // the sources in the order they are listed in
using jobs::click_default;      // a click on a row's Default
using jobs::click_forced;       // a click on a subtitle row's Forced
using jobs::click_name;         // a click on a row's Set Name
using jobs::is_blocked_video;   // video is taken from Source 1 only
using jobs::move_row;           // a row one place up or down
using jobs::remove_row;
using jobs::set_attachments;
using jobs::set_chapter_source;
using jobs::set_row_options;    // the track settings of a row
using jobs::set_source_settings;

using jobs::job_id;      // a job's id: its layout's file is named after it
using jobs::layout_text; // a layout as its file's text (JSON)
using jobs::rows_text;   // rows as JSON text

} // namespace vsg::setup

#endif
