// A job's set-up: the rows a user puts together from the tracks of the
// job's sources, and the rules of doing so. The window that shows it and the
// command that does the same from a file of steps both go through these.
//
// A port of the rules of the Python app's set-up window
// (vsg_qt/manual_selection_dialog: logic.py, widgets.py and ui.py;
// vsg_qt/track_widget: logic.py get_config and init_ui_state): video only
// from Source 1, one Default per type, at most one Forced subtitle, what a
// row keeps for its kind of track, a saved layout put back onto the job's
// tracks as they are now.
//
// Not as the Python app has it (see "Fixed here" in the plan): there a tick
// on Default or Forced is undone when a row above already has it, and a
// Default cannot be unticked. Here the row that is ticked gets it.

#ifndef VSG_JOBS_SETUP_H
#define VSG_JOBS_SETUP_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "jobs/layout.h"
#include "media/run_tool.h"

namespace vsg::jobs {

// ---- the rules, one by one ----

// The sources in the order the window lists them: by the number in the name.
std::vector<std::string> available_sources(const TrackInfo &tracks);

// Video is taken from Source 1 only.
bool is_blocked_video(std::string_view type, std::string_view source);

// A track of a source as a new row: nothing ticked, nothing done to it.
LayoutItem item_of(const media::ListedTrack &track);

// A size multiplier as the window's number box holds it: two decimals,
// from 0.1 to 10.
double size_box(double value);

// A row as it is saved (track_widget's get_config): Forced, OCR, to ASS,
// rescale and the size multiplier are a subtitle's, to FLAC is an audio
// track's, and only an external subtitle is timed to a source.
void clean_item(LayoutItem &item);

// One Default per type among the rows: the first that has it keeps it; with
// none and force_if_none, the first row of the type gets it.
void normalize_single_default(std::vector<LayoutItem> &rows, std::string_view type, bool force_if_none);
// At most one Forced subtitle: the first that has it.
void normalize_forced_subtitles(std::vector<LayoutItem> &rows);
// The rows as the window hands them on when it is accepted: every row
// cleaned, one Default audio track (the first when none is marked), at most
// one Default subtitle, at most one Forced.
std::vector<LayoutItem> final_rows(std::vector<LayoutItem> rows);

// A saved layout put back onto a job's tracks as they are now: each row
// takes the track that has its place among those of its source and type; a
// row whose track is not there is dropped, and so is video of another source
// than Source 1. A generated track is kept as long as the track it is made
// of is there. (A row of no source, an external subtitle, has no track to
// take and is dropped: as in the Python app.)
std::vector<LayoutItem> prepopulate(const std::vector<LayoutItem> &saved, const TrackInfo &tracks);

// ---- the set-up as a whole ----

// A source chapters can be taken from, or why not.
struct ChapterChoice {
    std::string source; // a source's name, or "None"
    bool usable = true;
    std::string why_not; // "donor is MPEG-2/DVD", ...; "" for a probe that gave nothing
    bool probed = true;  // false: the video could not be looked at
};

struct Setup {
    TrackInfo tracks;
    std::vector<LayoutItem> rows;
    std::vector<std::string> attachment_sources;
    std::string chapter_source = "Source 1";
    std::vector<ChapterChoice> chapter_choices; // every source in the window's order, then "None"
    std::vector<SourceSettings> source_settings;
    // subtitle files that are in no source, added to be taken ("External"); each is its own track, numbered 0
    std::vector<media::ListedTrack> external;
    bool from_saved = false; // the rows are a saved layout's
    // "Copy Style Edits": what was copied, until the set-up is closed
    struct StyleClip {
        JsonText style_patch, font_replacements;
        JsonText resample; // the size the copied row's script is resampled to ("[w,h]"; empty for none)
        std::string source_name;
    };
    std::optional<StyleClip> style_clip;
};

// The set-up a job opens with: empty, or its saved layout put back.
// chapter_choices: one for every source (the engine looks at the videos);
// "None" is added here. A saved chapter source that cannot be used any more
// falls back to Source 1.
Setup open_setup(TrackInfo tracks, const LayoutData *saved, std::vector<ChapterChoice> chapter_choices);

// What a user does. A row is counted from 0.
// A source's track by its id; for "External" the number is the file's place
// among the files added (each of them is track 0 of its own file).
Result<void> add_track(Setup &setup, std::string_view source, int64_t id);

// ---- subtitle files that are in no source (the Python window's "Add
// External Subtitle(s)...": _add_external_subtitles) ----

// A subtitle file as a track to take, from what ffprobe says of its first
// subtitle stream (-select_streams s:0 -show_entries
// stream=codec_name,codec_long_name,codec_type:stream_tags=language -of
// json; empty: ffprobe failed or said nothing). Refused, with the Python
// app's words, when the file has no subtitle stream.
Result<media::ListedTrack> external_track(const std::string &file, std::string_view ffprobe_json);
// The same, ffprobe run on the file.
Result<media::ListedTrack> probe_external_subtitle(const std::string &file, const std::string &ffprobe,
                                                   const media::ToolLogOptions &log,
                                                   const std::atomic<bool> *cancel = nullptr);
// The file among those to take from (the same file twice is two entries).
void add_external(Setup &setup, media::ListedTrack track);
// The sources an external subtitle can be timed to: what is shown, and the
// source. "Default (Source 1)" first.
std::vector<std::pair<std::string, std::string>> sync_to_choices(const Setup &setup);
// A row's "Sync to Source": for an external subtitle only.
Result<void> set_sync_to(Setup &setup, size_t row, std::string_view source);

// ---- a track made of another's lines ("Create Signs Track...") ----

// A second row for a text subtitle track (SRT, ASS, SSA), marked as made of
// it and as still to be configured: which of its styles it keeps is chosen
// in the style editor. Same numbering as add_track.
Result<void> add_generated_track(Setup &setup, std::string_view source, int64_t id);
// Can a signs track be made of such a track: a text subtitle track (SRT, ASS, SSA).
bool can_make_signs(std::string_view type, std::string_view codec_id);
Result<void> click_default(Setup &setup, size_t row);    // tick: the only Default of its type; untick: none
Result<void> click_forced(Setup &setup, size_t row);     // subtitles; tick: the only Forced
Result<void> click_name(Setup &setup, size_t row);       // keep the track's name
Result<void> move_row(Setup &setup, size_t row, int by); // -1 up, +1 down; at the end it stays
Result<void> remove_row(Setup &setup, size_t row);
// ---- a row's track settings (the Python app's track settings window:
// vsg_qt/track_settings_dialog, and what the row does with its answer) ----

// A language the track settings offer: what is shown, and its code ("":
// the track keeps its own). A thin line stands before some of them.
struct LanguageChoice {
    std::string label, code;
    bool line_before = false;
};
const std::vector<LanguageChoice> &language_choices();

// What the window shows for a kind of track, and which of it can be changed.
struct TrackSettingsOffer {
    bool saved_names = false;      // the saved names, for the custom name: subtitles, and audio (a list of its own)
    bool audio_options = false;    // the audio group is shown
    bool to_flac = false;          // ... and its box can be ticked: a lossless codec that is not FLAC already
    bool subtitle_options = false; // the subtitle group is shown (rescale and the size can be changed)
    bool ocr = false;              // ... OCR can be ticked: an image track (VobSub, PGS)
    bool to_ass = false;           // ... to ASS can be ticked: SRT
    bool sync_exclusions = false;  // ... the frame sync exclusions are offered: ASS, SSA
};
TrackSettingsOffer track_settings_offer(std::string_view type, std::string_view codec_id);

// A row's settings as the window holds them.
struct TrackSettings {
    std::string custom_lang, custom_name;
    bool perform_ocr = false, convert_to_ass = false, convert_to_flac = false, rescale = false;
    double size_multiplier = 1.0;
};
// What the window opens with for a row: the row's own, but a language the
// list does not offer is shown as "keep" and to FLAC is off where the codec
// cannot have it.
TrackSettings track_settings_of(const LayoutItem &row);
// OK: the window's values onto the row. Refused when a value was changed
// that the kind of track cannot have (the window does not let it be
// changed), or the language is not one of the list. The name is kept
// without the space around it.
Result<void> set_track_settings(Setup &setup, size_t row, const TrackSettings &values);

// The sources attachments are taken from: those of the job, in its order.
void set_attachments(Setup &setup, const std::vector<std::string> &sources);
Result<void> set_chapter_source(Setup &setup, std::string_view source);

// ---- a source's settings (the Python app's source settings window:
// vsg_qt/source_settings_dialog, and what the set-up window does with its
// answer): which of the source's audio tracks is correlated, and for
// another source than Source 1 whether both are separated first ----

// An audio track of the source to choose: its place among the source's
// audio tracks (0 for the first; none: by the analysis language, "Auto"),
// and what is shown for it.
struct SourceTrackChoice {
    std::optional<int64_t> index;
    std::string label;
};
struct SourceSettingsOffer {
    std::string source;
    bool is_source1 = false;               // Source 1: the track is the reference for every comparison
    std::vector<SourceTrackChoice> tracks; // "Auto (Language Fallback)" first
    bool separation = false;               // source separation is offered: not for Source 1
};
// Empty when the job has no such source.
std::optional<SourceSettingsOffer> source_settings_offer(const Setup &setup, std::string_view source);
// What the window opens with: the source's settings, a track that is not
// among the source's audio tracks shown as "Auto".
SourceSettings source_settings_of(const Setup &setup, std::string_view source);
// OK: a source's settings; one with nothing set takes the source's entry
// away. Refused for a source the job has not, a track that is not one of
// the source's audio tracks, or what is another kind of source's (source
// separation for Source 1).
Result<void> set_source_settings(Setup &setup, SourceSettings settings);
// "Clear Source Settings"; whether there was anything to clear.
bool clear_source_settings(Setup &setup, std::string_view source);

// The layout of the set-up for the job. A set-up with no row is not one.
Result<LayoutData> finish(const Setup &setup, const Job &job);

// ---- a subtitle row opened in the style editor (the Python window's
// "Style Editor..." button: ui.py, _launch_style_editor) ----

// What the editor needs of the row before it can open.
struct EditRequest {
    std::string file;             // the file the track is in; for a subtitle file that is in no source, the file itself
    std::optional<int64_t> track; // the track's id in that file; nothing for a file that is in no source
    std::string video;      // what the preview plays: the file of the row's source (Source 1's for a file in no source)
    bool ocr_first = false; // an image track with OCR ticked: read by OCR before the editor opens
};
// A subtitle row only. An image track (VobSub, PGS) without OCR ticked is
// refused with what the Python window says (EditTrackRefused); so is a row
// whose source has no file to play.
Result<EditRequest> edit_request(const Setup &setup, size_t row);

// ---- the style editor's result on a row, and its copy to another row
// (the Python window: ui.py, _launch_subtitle_editor_dialog,
// _copy_style_edits, _paste_style_edits) ----

// The records the editor hands back at OK, each as the layout file
// holds it (JSON; empty for none).
struct StyleEdits {
    JsonText style_patch, font_replacements, filter_config;
    // The styles the track's lines use, as the editor had them (empty: not
    // known). A signs track keeps them with its filter: they are what the
    // queue's check compares the source's styles with later (another
    // episode the layout is pasted onto, a file that was changed).
    std::vector<std::string> styles_in_use;
    // What was done to the script itself (a resample, lines without their
    // tags, lines given another style), as the layout file holds it.
    JsonText script_edits;
};
// A row's script edits as a few words each, for its marks: "Resampled
// 1920x1080", "Line edits: 3" (lines stripped and lines given a style).
std::vector<std::string> script_edit_marks(const JsonText &script_edits);
// OK: the style changes, the font replacements and the script edits are the
// row's from now on (none: the row has none); a filter is the row's when there is one
// (none leaves the row's as it is), and a signs track is then no longer
// marked as still to be configured, and carries the styles its source has
// now (the Python app never writes that list, so its check of a signs track
// never runs: the plan, "Fixed here"). A subtitle row only.
Result<void> set_style_edits(Setup &setup, size_t row, const StyleEdits &edits);
// "Copy Style Edits": the row's style changes and font replacements, kept
// in the set-up. The answer is what the window says; a row that has
// neither is refused (StyleEditsRefused) with the window's words.
Result<std::string> copy_style_edits(Setup &setup, size_t row);
// "Paste Style Edits" onto a row whose track has these styles: what is
// copied is put on the row style by style (a style the row has edits for
// already takes the copied ones); a style the track has not is left out
// and named in the answer's warnings, which stay on the row for this
// visit. Nothing copied, or no style that fits: refused with the window's
// words.
struct StyleEditsPasted {
    std::string said;
    std::vector<std::string> warnings;
};
Result<StyleEditsPasted> paste_style_edits(Setup &setup, size_t row, const std::vector<std::string> &track_styles);

// ---- the queue's checks of a configured job (the Python queue:
// job_queue_dialog/logic.py, _validate_generated_tracks,
// _validate_style_edits, and how _update_row joins them) ----

// A track's styles, asked of whoever can take the track out of its file.
struct TrackStyles {
    bool taken_out = true;            // false: the track could not be taken out of the file
    std::string error;                // not empty: its file could not be read (the reason)
    std::vector<std::string> defined; // the styles the file has
    std::vector<std::string> used;    // those a line that is no comment uses
};
using TrackStylesProbe = std::function<TrackStyles(const std::string &file, std::optional<int64_t> track)>;
// What does not fit any more in a layout, for the job's files as they are:
//   * a signs track that carries the styles its source had when it was set
//     up: styles of its filter that the source has not, and a source that
//     has other styles now (only fewer: the list is brought up to date,
//     `changed`, and nothing is said);
//   * a subtitle row with style changes or font replacements for styles its
//     track does not use (an OCR row: for styles other than Default, Top).
// Each issue is worded as the Python queue words it, with "Generated: " or
// "Style Edit: " in front.
struct LayoutCheck {
    std::vector<std::string> issues;
    bool changed = false;
};
LayoutCheck check_layout(LayoutData &layout, const Job &job, const TrackStylesProbe &styles_of);
// The tip of a job's status when there are issues.
std::string issues_tip(const std::vector<std::string> &issues);

// ---- the steps as a file ----
//
// What a user does in the window, written down: a JSON object with "steps",
// a list of objects with one name each:
//   {"add": ["Source 2", 1]}        the source's track with that id, as a new last row
//   {"default": 2}                  a click on Default of row 2 (rows count from 0)
//   {"forced": 3}  {"name": 0}      a click on Forced, on Set Name
//   {"move": [2, -1]}               row 2 one place up (1: down)
//   {"remove": 4}
//   {"options": [1, {"convert_to_flac": true, "size_multiplier": 1.2, ...}]}
//                                   the track settings of row 1 (TrackSettings' names):
//                                   the window opened, these changed, OK
//   {"attachments": ["Source 1"]}   the sources attachments are taken from
//   {"chapters": "Source 2"}        the source of the chapters, or "None"
//   {"source-settings": {"source": "Source 2", "correlation_source_track": 1,
//                        "use_source_separation": true}}
//                                   the source's settings window opened, these
//                                   changed ("reset": true first presses Reset), OK
//   {"clear-source-settings": "Source 2"}
//   {"external": "/subs/extra.srt"}  a subtitle file added to take from
//   {"add": ["External", 0]}         ... and taken: the first file added
//   {"sync-to": [5, "Source 2"]}     row 5, an external subtitle, timed to Source 2
//   {"signs": ["Source 1", 3]}       a signs track made of that text subtitle track
//   {"style-edits": [2, {"style_patch": {...}, "font_replacements": {...},
//                        "filter_config": {...}}]}
//                                   the style editor closed with OK on row 2,
//                                   handing these records back (StyleEdits)
//   {"copy-style-edits": 2}  {"paste-style-edits": 4}
//                                   a row's style edits copied, and pasted onto another
// One step, and all of a file's in order: the first that is refused ends it
// (its number, from 1, is in the error's text).
// probe: a subtitle file looked at (probe_external_subtitle with the tools
// in use), for the step that adds one; without it that step is refused.
using ExternalProbe = std::function<Result<media::ListedTrack>(const std::string &file)>;
// ... and the styles of a row's track (the track taken out of its file),
// for the step that pastes style edits. Without them those steps are refused.
struct StepTools {
    ExternalProbe external;
    TrackStylesProbe styles;
};
Result<void> apply_step(Setup &setup, std::string_view step_json, const StepTools &tools = {});
Result<void> apply_steps(Setup &setup, std::string_view steps_json, const StepTools &tools = {});

} // namespace vsg::jobs

#endif
