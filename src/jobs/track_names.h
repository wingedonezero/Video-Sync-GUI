// The saved track names: a list of names a user keeps to give to tracks
// (a naming habit for subtitle tracks, say), in track_names.json in the
// config folder. The track settings offer it for a subtitle track's custom
// name; the settings window has it to be looked after.
//
// Audio tracks have a list of their own, with the same rules, in
// audio_track_names.json beside it ("English (Funimation)", "Japanese
// (Bandai Visual)": names that tell one release's audio from another's).
// That list is this app's own; the Python app has none.
//
// A port of the Python app's vsg_core/track_names.py (TrackNamesManager)
// and of the list's search in vsg_qt/track_names_dialog.py: the same file,
// the same rules (a name is kept without the space around it; two names
// that differ only by case are one; the list is shown sorted without regard
// to case).

#ifndef VSG_JOBS_TRACK_NAMES_H
#define VSG_JOBS_TRACK_NAMES_H

#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"

namespace vsg::jobs {

// The subtitle tracks' list, or the audio tracks'.
std::string track_names_file(const std::string &config_dir, bool audio = false);

// The names as the file keeps them (in the order they were added). No file:
// none. A file that cannot be read or is not what it must be: an error (the
// Python app then starts with none and leaves the file where it is).
Result<std::vector<std::string>> load_track_names(const std::string &file);
// The file's text, as the Python app writes it.
std::string track_names_text(const std::vector<std::string> &names);
Result<void> save_track_names(const std::string &file, const std::vector<std::string> &names);

// The names in the order they are shown: without regard to case.
std::vector<std::string> sorted_track_names(std::vector<std::string> names);
// Those of them that hold the text searched for, without regard to case
// (the space around what was typed does not count; nothing typed: all).
std::vector<std::string> find_track_names(const std::vector<std::string> &names, std::string_view query);

// Each says whether the list was changed. A name is added without the space
// around it, and not when it is empty or there already (whatever its case);
// removed by its exact text; renamed unless the new name is empty or is
// another name of the list (a change of case alone is a rename).
bool add_track_name(std::vector<std::string> &names, std::string_view name);
bool remove_track_name(std::vector<std::string> &names, std::string_view name);
bool rename_track_name(std::vector<std::string> &names, std::string_view old_name, std::string_view new_name);

} // namespace vsg::jobs

#endif
