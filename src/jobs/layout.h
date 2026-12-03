// A job's layout: which tracks of its sources go into the output, in which
// order, and what is done to each; with it the sources that give
// attachments, the source that gives chapters, and what is set for a source
// (which of its audio tracks is correlated, whether it is separated first).
//
// A port of the Python app's vsg_core/job_layouts (the job's id, the layout
// file, the two prints of a job's tracks, the check that two jobs' tracks
// are the same) and of its queue's paste of a layout onto another job
// (vsg_qt/job_queue_dialog/logic.py: paste_layout, _replace_paths_in_layout).
// The rules of the window a layout is made in are in jobs/setup.h.
//
// The file is the Python app's: the same names and values, written as its
// json.dump(indent=2, ensure_ascii=False) writes them. What a track's style
// patch, font replacements and filter hold belongs to the editors that make
// them; here they are carried as they are.

#ifndef VSG_JOBS_LAYOUT_H
#define VSG_JOBS_LAYOUT_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/error.h"
#include "jobs/discover.h"
#include "media/track_list.h"

namespace vsg::jobs {

// A part of a layout carried as it is: JSON text on one line, empty for none
// (null in the file).
using JsonText = std::string;

// A job's tracks: every source's list, the sources in the job's order.
using TrackInfo = std::vector<std::pair<std::string, std::vector<media::ListedTrack>>>;

// One track of the output.
struct LayoutItem {
    // the track it is
    std::string source; // "Source 1", "Source 2", "External"
    std::string original_path;
    int64_t id = 0;
    std::string type; // "video", "audio", "subtitles"
    std::string codec_id, lang, name;
    std::optional<int64_t> audio_channels;
    std::string description;
    // its flags in the output
    bool is_default = false;
    bool is_forced_display = false; // subtitles
    bool apply_track_name = false;
    // what is done to it
    bool perform_ocr = false;     // subtitles
    bool convert_to_ass = false;  // subtitles
    bool convert_to_flac = false; // audio
    bool rescale = false;         // subtitles
    double size_multiplier = 1.0; // subtitles
    JsonText style_patch, font_replacements;
    // what the style editor does to the script itself: a resample, lines without their tags, lines given another
    // style ({"resample": [w, h], "stripped_lines": [...], "line_styles": {"5": "Signs"}}). Not the Python app's:
    // written into the file only when there is one.
    JsonText script_edits;
    std::optional<std::string> sync_to; // an external subtitle: the source it is timed to
    std::string custom_lang, custom_name;
    // a track made of another's lines (a signs track)
    bool is_generated = false;
    std::optional<int64_t> source_track_id;
    JsonText filter_config;
    std::vector<std::string> original_style_list;
    // the styles left out of (or alone taken into) frame sync
    std::vector<std::string> sync_exclusion_styles;
    std::string sync_exclusion_mode = "exclude";
    std::vector<std::string> sync_exclusion_original_style_list;
    // set as the layout is saved: its place in the output, and among the tracks of its source and type
    int64_t user_order_index = 0;
    int64_t position_in_source_type = 0;
    // whatever else a layout file holds for it, kept as it is (the Python
    // app keeps a row's every field): a JSON object's text, empty for none
    JsonText extra;
    // of this visit to the set-up only (never saved): the styles a paste of style edits could not be put on
    std::vector<std::string> pasted_warnings;
};

// What is set for one source.
struct SourceSettings {
    std::string source;
    std::optional<int64_t> correlation_ref_track;    // Source 1: which audio track is the reference
    std::optional<int64_t> correlation_source_track; // another source: which audio track is measured
    bool use_source_separation = false;              // another source
    // nothing is set: such a source has no entry in a layout
    bool is_default() const { return !correlation_ref_track && !correlation_source_track && !use_source_separation; }
};

// ---- the job's id and the prints of its tracks ----

// From the sources' names and their files' whole paths: 16 hex digits. (The
// Python app takes only the files' names; see "Fixed here" in the plan.)
std::string job_id(const Job &job);

// How many tracks of each source and type a job has.
struct TrackSignature {
    std::vector<std::pair<std::string, int64_t>> counts; // "Source 1_audio" -> 2, in the order first met
    bool strict = false;
    int64_t total_tracks = 0;
};
TrackSignature track_signature(const TrackInfo &tracks);

// Every source's video, audio and subtitle tracks in order, each with its
// id, codec and language; and a hash of that. Two jobs whose hashes are the
// same have the same tracks, track for track.
struct StructureSignature {
    struct Track {
        int64_t id = 0;
        std::string codec_id, lang;
    };
    struct OfSource {
        std::string source;
        std::vector<Track> video, audio, subtitles;
    };
    std::vector<OfSource> structure; // the sources sorted by name
    std::string hash;                // SHA-256 of the structure as Python's json.dumps(sort_keys=True) writes it
};
StructureSignature structure_signature(const TrackInfo &tracks);
bool structures_compatible(const StructureSignature &a, const StructureSignature &b);

// ---- the layout file ----

struct LayoutData {
    std::string job_id;
    std::vector<Source> sources;
    std::vector<LayoutItem> enhanced_layout; // the rows, each with its place
    std::vector<std::string> attachment_sources;
    TrackSignature track_signature;
    StructureSignature structure_signature;
    std::vector<SourceSettings> source_settings;
    std::string chapter_source = "Source 1";
    std::string saved_timestamp;
    JsonText extra; // whatever else the file holds, kept as it is
};

// A layout for a job from the rows the set-up hands on: each row gets its
// place, and the job's tracks give the two prints.
LayoutData make_layout(const Job &job, std::vector<LayoutItem> rows, std::vector<std::string> attachment_sources,
                       const TrackInfo &tracks, std::vector<SourceSettings> source_settings,
                       std::string chapter_source);

// The rows of a saved layout in the order of the output.
std::vector<LayoutItem> rows_in_order(const LayoutData &layout);

// Rows as JSON text (a list, each row as the layout file holds it).
std::string rows_text(const std::vector<LayoutItem> &rows);

// The layout as the file's text, and a file's text as a layout. Reading
// refuses what the Python app refuses (LayoutValidator), with its reason.
std::string layout_text(const LayoutData &layout);
Result<LayoutData> parse_layout(std::string_view text);

// The folder the layouts of the queue are kept in, inside the temp folder.
std::string layouts_folder(const std::string &temp_root);
std::string layout_file(const std::string &folder, const std::string &job_id);
// Written to a file beside it first, which then takes its place; the time
// of saving is put in (now, or the one given).
Result<void> save_layout(const std::string &folder, LayoutData &layout, const std::string &timestamp = {});
// Empty when the job has no layout file. An unreadable or refused one is an error.
Result<std::optional<LayoutData>> load_layout(const std::string &folder, const std::string &job_id);
bool layout_exists(const std::string &folder, const std::string &job_id);
Result<void> delete_layout(const std::string &folder, const std::string &job_id);
// Every layout gone, and the folder with them.
Result<void> cleanup_layouts(const std::string &folder);

// ---- one job's layout onto another job ----

// The rows of a copied layout for another job: each takes that job's file
// of its source, and loses what belongs to the file it was made on (the
// edited copy's path, a generated track's lists of line numbers).
std::vector<LayoutItem> rows_for_target(const std::vector<LayoutItem> &copied, const Job &target);

// The copied layout as the target job's own, when the two jobs' tracks are
// the same track for track; else an error saying they are not.
Result<LayoutData> paste_layout(const LayoutData &copied, const Job &target, const TrackInfo &target_tracks);

} // namespace vsg::jobs

#endif
