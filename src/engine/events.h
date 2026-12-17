// The engine's events: what it reports while it works, as data. The GUI and
// the command line are two front ends of the one engine and get the same
// events: the GUI the structs themselves, the command line their rendering
// (text lines, or with --json one JSON record per event). JSON is a rendering
// for tests and scripts, never the way the engine talks to a front end.

#ifndef VSG_ENGINE_EVENTS_H
#define VSG_ENGINE_EVENTS_H

#include <functional>
#include <string>
#include <variant>
#include <vector>

#include "analysis/delay_selection.h"
#include "analysis/dense.h"
#include "analysis/diagnosis.h"
#include "analysis/frame_match.h"
#include "analysis/picture_lay.h"
#include "analysis/picture_map.h"
#include "analysis/sync_stability.h"
#include "analysis/videodiff.h"
#include "audio/finisher.h"
#include "audio/frames.h"
#include "audio/ogg_opus.h"
#include "audio/passthrough.h"
#include "audio/route.h"
#include "audio/samples.h"
#include "audit/audit.h"
#include "base/folders.h"
#include "base/log.h"
#include "jobs/discover.h"
#include "jobs/layout.h"
#include "jobs/setup.h"
#include "media/mkv_info.h"
#include "media/probe.h"
#include "media/tools.h"
#include "media/track_content.h"
#include "media/track_list.h"
#include "media/video_properties.h"
#include "mux/chapters.h"
#include "mux/extract.h"
#include "mux/options.h"
#include "ocr/dict_edit.h"
#include "stepping/boundary.h"
#include "stepping/edits.h"
#include "stepping/edl.h"
#include "stepping/frame_refine.h"
#include "stepping/place.h"
#include "stepping/seam.h"
#include "stepping/sequence.h"
#include "stepping/verify.h"
#include "subtitles/data.h"
#include "subtitles/editor.h"
#include "subtitles/font_library.h"
#include "subtitles/frame_grid.h"
#include "subtitles/surgical_rounding.h"

namespace vsg {

enum class Status { Ok, Failed, Cancelled };

// One log line.                                              (JSON "log")
struct EventLog {
    LogLine line;
};

// How far the running task is, 0 to 1.                       (JSON "progress")
struct EventProgress {
    std::string task;
    double done = 0;
};

// One setting and its value in effect.                       (JSON "setting")
struct EventSetting {
    std::string name; // group.key
    std::string kind; // bool, int, choice, text, number
    std::string value;
    std::string default_value;
    std::vector<std::string> choices;
    // the least and the most a whole number or a number may be, as text; both empty when it has no range
    std::string least, most;
    std::string help;
    bool changed = false; // differs from its default
};

// One external program.                                      (JSON "tool")
struct EventTool {
    media::ToolInfo tool;
};

// A media file's container and streams.                      (JSON "file")
struct EventFile {
    media::FileInfo file;
};

// Each track's content as one checksum (media/track_content.h). (JSON "track_content")
struct EventTrackContent {
    std::string path;
    std::vector<media::TrackContent> tracks;
};

// What the GPU worker found.                                 (JSON "gpu")
struct EventGpu {
    std::string torch_version;
    bool available = false;
    int device_count = 0;
    std::string visible_devices; // HIP_VISIBLE_DEVICES as the worker saw it
    double self_check_error = 0; // largest error of a transform there and back on the GPU
};

// mkvmerge's arguments for a merge plan, and why each track   (JSON "mux_options")
// got its delay.
struct EventMuxOptions {
    mux::MkvmergeOptions options;
    std::string options_file; // the tokens as mkvmerge's @options file
};

// What mkvmerge says is in a file.                           (JSON "tracks")
struct EventTracks {
    std::string path;
    media::MkvInfo info;
};

// A source's tracks as the selection dialog lists them.      (JSON "track_list")
struct EventTrackList {
    std::vector<media::ListedTrack> tracks;
};

// Where the app keeps things.                                (JSON "folders")
struct EventFolders {
    struct Row {
        Folder folder;
        bool exists = false;
    };
    std::string settings_file;
    std::vector<Row> folders;
};

// The jobs found for the sources named, in the queue's order.  (JSON "jobs")
struct EventJobs {
    bool batch = false; // Source 1 is a folder: its jobs belong together
    std::string folder; // that folder
    std::vector<jobs::Job> jobs;
};

// A job's set-up: its sources' tracks, the rows of the output, where
// attachments and chapters come from; as it opens, or after steps.  (JSON "setup")
struct EventSetup {
    jobs::Job job;
    std::string job_id;
    jobs::Setup setup;
};

// A job's layout: shown, saved or pasted.                     (JSON "layout")
struct EventLayout {
    std::string what; // "shown", "saved", "pasted"
    jobs::Job job;
    std::string file; // the layout's file
    jobs::LayoutData layout;
    // saved, pasted: what of it does not fit the job's files (jobs::check_layout); none: the job is "Configured"
    std::vector<std::string> issues;
};

// Which jobs have a layout.                                   (JSON "layout_states")
struct EventLayoutStates {
    struct One {
        std::string job_id;
        std::string name; // Source 1's file name
        bool configured = false;
        // of a configured job: what of its layout does not fit its files any more ("Configured ⚠️")
        std::vector<std::string> issues;
    };
    std::vector<One> jobs;
};

// Subtitle files that are in no source, looked at to be taken into a
// set-up: those that have a subtitle stream.               (JSON "external_subtitles")
struct EventExternalSubtitles {
    std::vector<media::ListedTrack> tracks;
};

// A subtitle track made ready for the style editor: where it was read from,
// the source's fonts, and what the editor opens with.          (JSON "edit_track")
struct EventEditTrack {
    std::string file;               // the file the track is in; a subtitle file that is in no source: the file itself
    std::optional<int64_t> track;   // its id in that file; nothing for a subtitle file
    std::string video;              // what the preview plays (asked for a set-up's row; else empty)
    std::string folder;             // where the track and the fonts were taken out to
    bool kept = false;              // the folder was named by the caller and is still there
    std::string edit_file;          // the file the track was read from: taken out of `file`, or `file`
    bool converted = false;         // SubRip made into ASS (in memory: no file is written)
    bool ocr = false;               // an image track read by OCR: edit_file is the text it gave
    std::string fonts_folder;       // the source's fonts, for the preview (an empty folder: none)
    std::vector<std::string> fonts; // their file names, sorted
    subtitles::EditorDoc doc;       // the track, as the editor holds it: with the row's records, and the steps done
    subtitles::EditorView view;     // what its table and its lists show
    std::string script;             // the track as an ASS file's text: what the preview draws
    // what the editor hands back at OK, as a layout holds it (JSON; empty for none), and the lines the filter keeps
    std::string style_patch, font_replacements, filter_config;
    // what was done to the script itself: a resample, lines without their tags, lines given another style (JSON; empty
    // for none)
    std::string script_edits;
    // the font files the replacements name: the preview draws the script with them, beside the track's own fonts
    std::vector<std::string> preview_fonts;
    std::vector<int64_t> kept_lines;
    // the lines the filter drops that hold an effect tag, and the filter's count line
    std::vector<int64_t> flagged_lines;
    std::string filter_said;
    bool saved = false; // put on the row, and the job's layout saved (a row's steps from a file)
};

// The saved track names, sorted as they are shown; as they stand, or after
// one was added, renamed or removed.                          (JSON "track_names")
struct EventTrackNames {
    std::string file; // where they are kept
    std::vector<std::string> names;
    bool changed = false;
    bool audio = false; // the audio tracks' list, not the subtitle tracks'
};

// The favourite colours, in the order they were added; as they stand, or
// after one was added, changed or removed.                (JSON "favorite_colors")
struct EventFavoriteColors {
    struct One {
        std::string id, name;
        std::string hex;  // as it is kept: "#AARRGGBB"
        std::string menu; // as the style editor's menu shows it: "name (#RRGGBB)"
        std::string row;  // as the manage window lists it: "name  (#RRGGBB)"
    };
    std::string file; // where they are kept
    std::vector<One> colors;
    bool changed = false;
    std::string touched; // the id of the one added or changed; empty for none
};

// The OCR dictionary editor: the message boxes each step asked of it
// answers with, and what its tabs show of the OCR folder after them.
//                                                   (JSON "ocr_dictionaries")
struct EventOcrDictionaries {
    std::string folder;                                 // the OCR folder
    std::vector<std::vector<ocr::DictMessage>> answers; // one list a step that was done
    ocr::DictShow show;                                 // what was asked to be shown
    ocr::DictView view;
};

// A file fetched from a web address.                       (JSON "fetched")
struct EventFetched {
    std::string url;
    std::string final_url; // where it came from in the end, when the server sent the request on
    std::string file;
    int64_t bytes = 0;
    std::string sha256;
};

// The models the app uses and does not carry (net/models.h), and the romaji
// list with them: what of each is on the machine.              (JSON "models")
struct EventModels {
    struct File {
        std::string name, state; // net::file_state_name: "missing", "partial", "present", "verified", ...
        std::string path, url;
        int64_t bytes = 0, have = 0;
    };
    struct Row {
        std::string id, title, use, source;
        std::string folder;      // where it is kept
        std::string state, said; // "installed" / "Installed", "missing" / "Not downloaded", "incomplete", "damaged"
        std::string size;        // "1.80 GB"
        int64_t bytes = 0;       // all its files together (0 for the romaji list: it is made, not fetched whole)
        int64_t to_fetch = 0;    // what a fetch would still bring
        std::vector<File> files;
    };
    std::string action; // "list", "verify", "fetch"
    std::vector<Row> rows;
};

// The romaji list of the OCR folder: what the dictionary editor's Romaji
// tab shows of it and, when a build was asked for, how that ended.
//                                                             (JSON "romaji")
struct EventRomaji {
    std::string folder;  // the OCR folder
    bool built = false;  // a build was asked for
    bool ok = false;     // ... and made the list
    std::string message; // ... its last word: "Built romaji dictionary with 203828 words", or why not
    ocr::RomajiStatus status;
};

// What about a stepped source's correction wants a look: a place that does
// not line up with Source 1, a correction longer than its silence, a
// correction that was not made.
struct SteppingIssue {
    std::string source;
    std::string issue_type; // "boundary_mismatch", "silence_overflow", "correction_not_applied"
    std::string severity;   // "high", "medium"
    std::string message;
};

// A merge job's plan as a step leaves it: the tracks of the output with
// their files and what is to be done with each, the delays. Sent after the
// last step that ran.                                        (JSON "job_plan")
struct EventJobPlan {
    int64_t entry = 0, job = 0;
    std::string name;
    std::string step;        // the step that left it: "extract", ...
    std::string work_folder; // where the files are (kept only for a run with --stop-after)
    Ms global_shift{0};
    std::vector<std::pair<std::string, Ms>> delays;
    // every source's container delays by track id
    std::vector<std::pair<std::string, std::vector<std::pair<int64_t, Ms>>>> container_delays;
    std::vector<mux::PlanItem> items;
    // what the audio step left (empty before it): every audio track's outcome, and its lists
    std::vector<audio::TrackOutcome> audio_results;
    std::vector<std::string> flac_conversions, flac_conversion_skips, flac_conversion_failures,
        passthrough_cut_failures, passthrough_warnings;
    // what the steps of the merge itself left (empty before them): the files attached, mkvmerge's options
    std::vector<std::string> attachments, tokens;
    // what the chapters step left: the chapter file for mkvmerge (nothing: no chapters), whose chapters were
    // asked for and whose are used, and why when they are not the same
    std::optional<std::string> chapters_xml;
    std::string chapter_source_requested, chapter_source_used, chapter_source_reason;
    // What stepping correction left (empty before the audio step): every stepped source's edit list (the first
    // part's delay, then each place with the delay after it), whether the source's audio is corrected by it
    // (its trial track matched Source 1) or only its subtitles are moved by it, and what wants a look.
    struct SteppingEdl {
        std::string source;
        std::vector<stepping::Segment> segments;
        bool audio = false;
    };
    std::vector<SteppingEdl> stepping_edls;
    std::vector<SteppingIssue> stepping_issues;
};

// A job of the queue begins.                                (JSON "job_started")
struct EventJobStarted {
    int64_t entry = 0, job = 0;    // its place in the queue: which row, and which job of that row
    int64_t number = 0, total = 0; // the how-manieth job of how many
    std::string name;              // Source 1's file name
    std::string folder;            // where the job writes
    std::string log_file;          // its own log
};

// A batch's logs were put into one zip file (and the single files removed).
//                                                            (JSON "logs_archived")
struct EventLogsArchived {
    int64_t entry = 0;              // the batch's row of the queue
    std::string folder;             // the batch's folder
    std::string zip;                // the zip file
    std::vector<std::string> files; // the log files that are in it now, by name
};

// A job of the queue ended.                                 (JSON "job_finished")
struct EventJobFinished {
    int64_t entry = 0, job = 0;
    std::string name;
    // "Analyzed", "Merged", "Failed", "Stopped"; "Partial": a merge that was asked to end after the step
    // `reached`; "Skipped": a job of a merge that has no layout, where such jobs are passed over
    std::string status;
    std::string reached;
    std::string output; // a merged job's output file
    // a merged job's audio: the tracks made FLAC, those that were to be and are not (with the reason), those
    // whose encode failed (the original is kept)
    std::vector<std::string> flac_conversions, flac_conversion_skips, flac_conversion_failures;
    std::string error; // why it failed
    struct SourceDelay {
        std::string source;
        Ms delay{0};       // for mkvmerge
        double raw_ms = 0; // unrounded
    };
    std::vector<SourceDelay> delays; // every source with a delay, Source 1 among them, by name
    Ms global_shift{0};
    double raw_global_shift_ms = 0;
    // the sources whose delays come in steps: where correction would run, where it is switched
    // off, and where it cannot run because the pair was separated
    std::vector<std::string> stepping_sources, stepping_detected_disabled, stepping_detected_separated;
    // what the analysis noted of a stepped source for its correction: the track its delays were measured on, the
    // groups of delays that passed the checks, the file the analysis was kept in (in the job's work folder)
    struct SteppingNoted {
        std::string source;
        int64_t track_id = 0;
        bool subs_only = false; // none of its audio is in the output: its subtitles alone are to be moved
        std::vector<int64_t> valid_clusters;
        std::string data_file; // its name; empty: it could not be written
    };
    std::vector<SteppingNoted> stepping_noted;
    // how steady each measured source's delays were (the sources the check ran for)
    std::vector<analysis::SyncStability> sync_stability;
    // What about the job wants a look, a line each: a source whose delays come
    // in steps, a source whose delay varies. Empty: nothing does. (What the
    // Python app's batch report is read for.)
    std::vector<std::string> notes;
    // A merged job's final audit: whether the output could be read back and was checked, what the checks
    // found (each is one of the notes too), and the checks that are not built yet (by their heading).
    bool audited = false;
    std::vector<audit::Issue> audit_issues;
    std::vector<std::string> audit_not_built;
    // the output's tracks the content check found DIFFERENT from what went in (the audit's errors: that check is
    // the only one that has any). The file is kept, but such a job is not a clean merge.
    int64_t damaged_tracks = 0;
    std::string folder, log_file;
    std::string debug_folder; // <folder>/debug, when a debug setting had the job write there
};

// The tracks taken out of a file.                            (JSON "extracted")
struct EventExtracted {
    std::vector<mux::ExtractedTrack> tracks;
};

// The font attachments taken out of a file.                  (JSON "attachments")
struct EventAttachments {
    std::vector<std::string> files;
};

// How a delay is put into an audio track, to the sample.      (JSON "audio_delay")
struct EventAudioDelay {
    double delay_ms = 0;
    audio::DelayBake bake;
    std::optional<Ns> video_end;               // given: the output is capped there
    std::optional<Samples> max_output_samples; // the cap in samples
    std::string plan;                          // the edit plan in its short form
};

// A stepped source's kept analysis and the stretches in which its delay
// changes.                                                 (JSON "stepping_zones")
struct EventSteppingZones {
    std::string data_file, source_key;
    int64_t track_id = 0;
    int64_t windows = 0, clusters = 0, noise_points = 0;
    std::vector<int64_t> valid_clusters;              // the groups the zones were made of
    std::optional<std::vector<double>> chapter_times; // given: a file's chapter marks were asked for (seconds)
    std::vector<stepping::TransitionZone> zones;
};

// The place to cut found in each stretch, in the source's own audio.
//                                                           (JSON "stepping_cuts")
struct EventSteppingCuts {
    std::string data_file, media_file;
    int64_t track = 0; // the audio stream that was decoded, among the file's audio streams
    int64_t sample_rate = 0;
    Samples samples{0};
    std::vector<std::string> tracks; // the file's audio tracks as they are named in the log
    std::vector<stepping::TransitionZone> zones;
    std::vector<stepping::SplicePoint> points; // one for every zone
    std::string cuts_file;                     // written when not empty
};

// The places to cut after frame refinement: each with how the refinement
// ended for it.                                           (JSON "stepping_refine")
struct EventSteppingRefine {
    std::string cuts_file, src1_video, src2_video;
    std::vector<stepping::SplicePoint> points;
    std::string written; // the cuts file written, when one was asked for
};

// Where the delay changes at each step, by the audio.       (JSON "stepping_seams")
struct EventSteppingSeams {
    std::string data_file, src1_file, src2_file;
    int64_t track = 0; // the source's audio stream that was gone through
    std::vector<stepping::TransitionZone> zones;
    std::vector<stepping::Seam> seams;
    // What the two videos' pictures say at each seam (one for each seam, in order).
    struct Pictures {
        bool done = false;
        std::string reason;   // when not done: why
        int64_t expected = 0; // the frames the audio's step makes: over 0, the source lacks them
        int64_t ref_first = 0, ref_frames = 0, src_first = 0, src_frames = 0; // the blocks that were compared
        stepping::SequenceComparison found;
        bool agrees = false; // the pictures count the frames the audio's step makes
    };
    std::vector<Pictures> pictures;
};

// Where in each seam the edit goes.                         (JSON "stepping_place")
struct EventSteppingPlace {
    std::string data_file, src1_file, src2_file;
    std::vector<std::string> tracks; // the source's audio tracks that were held to be quiet there
    std::vector<stepping::Seam> seams;
    std::vector<stepping::Placement> placements;
    std::string written; // the cuts file written, when one was asked for and every seam was placed
};

// Every cut checked against Source 1's audio.              (JSON "stepping_verify")
struct EventSteppingVerify {
    std::string cuts_file, src1_file, src2_file;
    int64_t sample_rate = 0; // the source's; the check needs it to be Source 1's (48 kHz)
    bool checked = false;    // false: the rates differ, nothing was checked
    int64_t cuts = 0;
    std::vector<stepping::SpliceIssue> issues;
    std::vector<stepping::QualityNote> notes;
};

// The trial track of a correction and the verdict on it.    (JSON "stepping_trial")
struct EventSteppingTrial {
    std::string data_file, cuts_file, src1_file, src2_file;
    std::vector<stepping::Segment> segments;
    int64_t sample_rate = 0;
    Samples samples{0}; // of the trial track
    std::string track;  // where it was kept; empty: made in the work folder and removed
    double qa_threshold = 0, qa_min_accepted_pct = 0;
    stepping::QaOutcome outcome;
};

// An edit list and the edits it makes of a source's samples.  (JSON "stepping_edits")
struct EventSteppingEdits {
    std::vector<stepping::Segment> segments;
    int64_t rate = 0;
    double start_offset_ms = 0;
    stepping::SteppingEdits edits;
    std::string plan; // the edits in the edit plan's short form
};

// The packets mkvmerge will make of a raw audio file.         (JSON "audio_frames")
struct EventAudioFrames {
    std::string path;
    std::string family;
    int64_t rate = 0;
    int64_t units = 0;
    int64_t entry_units = 0; // units a decoder can start on
    Samples samples{0};      // all units together
    int64_t end = 0;         // the byte one past the last unit
    int64_t file_size = 0;
    std::vector<std::string> problems; // any: the file is not cut
};

// An Ogg Opus file's one stream.                              (JSON "audio_opus")
struct EventAudioOpus {
    std::string path;
    uint32_t serial = 0;
    int64_t packets = 0;
    std::optional<Samples> pre_skip; // empty: the head packet is too short to say
    Samples final_granule{0};        // where playback stops, counted from the first decoded sample
    std::optional<Samples> samples;  // what the packets decode to; empty when a packet is too short to say
};

// What cutting a track that keeps its codec did.              (JSON "audio_cut")
struct EventAudioCut {
    std::string source;
    Ns delay{0};
    std::optional<Ns> video_end;
    audio::PassthroughCut cut;
};

// A track made into FLAC with its delay in the samples.         (JSON "audio_finish")
struct EventAudioFinish {
    std::string source;
    Ns delay{0};
    std::optional<Ns> video_end;
    audio::DelayBake bake;
    std::string plan; // the edit plan in its short form
    audio::FinishResult result;
};

// An audio stream decoded for correlation.                     (JSON "decoded")
struct EventDecoded {
    std::string path;
    int64_t stream = 0; // among the file's audio streams
    int64_t rate = 0;
    Samples samples{0};
    std::string sha256; // of the samples as 32-bit floats
};

// A correlation run over two audio streams.                    (JSON "correlation")
struct EventCorrelation {
    std::string ref_path, tgt_path;
    int64_t ref_stream = 0, tgt_stream = 0; // among each file's audio streams
    Samples ref_samples{0}, tgt_samples{0};
    analysis::WindowPlan windows;
    int64_t silent_windows = 0;
    std::string device; // what the worker ran on ("cuda", "cpu"); empty when no window needed it
    struct MethodRun {
        std::string name;
        std::vector<analysis::WindowResult> results; // one per window that was not silent
    };
    std::vector<MethodRun> methods; // the delay is chosen from the first
    std::string delay_mode;
    std::optional<analysis::DelayCalculation> delay; // empty: too few windows matched
    // Source separation before the correlation; empty when the pair did not
    // ask for it or no separation mode is set.
    struct Separation {
        std::string mode, model;
        bool applied = false; // false: it failed, and both tracks were correlated as they are
    };
    std::optional<Separation> separation;
    // What the first method's results show: one delay, a drift, or steps
    // (its log lines are not kept here: they were logged).
    analysis::Diagnosis diagnosis;
    double ref_framerate = 0;                         // the first file's video, frames per second; 0: none known
    std::string tgt_codec_id;                         // the second file's audio track ("A_AC3"; "unknown")
    std::optional<analysis::SyncStability> stability; // empty: the check is off, or too few windows
};

// The delay between two videos from their pictures.            (JSON "videodiff")
struct EventVideoDiff {
    std::string ref_path, tgt_path;
    double ref_fps = 0, tgt_fps = 0; // the rate each video's frames were read at
    analysis::VideoDiffResult result;
};

// How far one video's pictures are from another's (video-verified sync).  (JSON "frame_match")
struct EventFrameMatch {
    std::string source, target;
    double total_delay_ms = 0, global_shift_ms = 0; // what was given: the audio delay, and the global shift in it
    analysis::FrameMatchResult match;               // the first backend's answer: the one that stands
    // The second backend's, when one ran: its answer and how the two compare.
    std::optional<analysis::FrameMatchResult> cross_match;
    std::optional<analysis::CrossCheck> cross_check;
};

// On which half of which stored frame of an interlaced or telecined Source 1 every frame of another release's
// video begins (the picture map).                             (JSON "picture_map")
struct EventPictureMap {
    std::string source1, other;
    int64_t stored_frames = 0, halves = 0, other_frames = 0;
    analysis::PictureLay lay; // how the other picture lies on Source 1's
    struct Part {
        double from_s = 0;    // of Source 1
        double distance_s = 0; // the other video's time less Source 1's there, by the clear changes
    };
    std::vector<Part> parts;   // one when no release has frames the other has not
    double distance_ms = 0;    // the one distance for the whole file
    int64_t distances_alike = 1; // how many distances next to each other fit exactly alike (same-tape discs: many)
    double distance_next_best_more = 0;
    bool held_to_distance = false;
    double strays_halves = 0;
    int64_t clear_changes = 0;
    int64_t frames_with_two_halves = 0;
    std::string map_file; // where the map was written; empty: nowhere
};

// A subtitle file's times moved onto Source 1 by a picture map.   (JSON "picture_map_apply")
struct EventPictureMapApply {
    std::string map_file, subtitle, out, report_file;
    int64_t lines = 0;           // lines that were moved (comments are not)
    int64_t not_placed = 0;      // times the map does not cover: moved by the one distance
    int64_t read_back_wrong = 0; // times that do not come out on the half given
    int64_t other_changes = 0;   // anything but a time that changed
    int64_t on_second_half = 0;  // starts whose picture begins on a frame's second half
    struct Flagged {
        int64_t line = 0;
        double start_ms = 0; // in its own file
        std::string text, flags;
    };
    std::vector<Flagged> flagged;
};

// An image subtitle track turned into text.                   (JSON "ocr")
struct EventOcr {
    std::string input;                                                   // the track's file (.idx or .sup)
    std::string format;                                                  // "vobsub" or "pgs"
    std::string output, json_out;                                        // the files written; empty when not asked for
    std::string report_path, debug_dir;                                  // empty when not written
    int64_t subtitles = 0;                                               // pictures in the track
    int64_t results = 0;                                                 // events read from them
    int64_t events = 0;                                                  // events in the track, repeats merged
    int64_t sized_lines = 0;                                             // positioned lines sized to their disc boxes
    std::vector<std::pair<std::string, int64_t>> verification, grouping; // the pixel check's and the grouping's counts
    double average_confidence = 0;
    int64_t total_fixes = 0, unknown_words = 0;
    double seconds = 0, model_load_seconds = 0;
    bool replayed = false; // read from saved answers, not by the model
};

// A subtitle file as read, and the file written from it if one was.  (JSON "subtitles")
struct EventSubtitles {
    std::string path;
    std::string format;         // "ass", "ssa", "srt", "vtt"
    std::string encoding;       // what the file is in, by the Encoding Standard's name ("UTF-8", "Shift_JIS")
    std::string encoding_found; // how that was found: "mark", "pattern", "utf-8", "detector", "fallback"
    std::string detector;       // the detector's own answer, when it was asked
    bool has_mark = false;      // the file begins with a byte order mark
    int64_t replaced = 0;       // bytes that were no text in that encoding
    int64_t dialogue_lines = 0, comment_lines = 0;
    std::vector<std::string> sections;                         // an ASS file's sections, in its order
    std::vector<std::string> styles;                           // the styles it defines
    std::vector<std::pair<std::string, int64_t>> style_counts; // dialogue lines per style, in order of first use
    double first_ms = 0, last_ms = 0;                          // the earliest start and the latest end
    std::vector<std::string> warnings;                         // what looks wrong with the lines
    std::string written;                                       // the file written; empty when none was asked for
    std::string rounding;                                      // how its times were rounded
    int64_t written_bytes = 0;
    std::optional<double> delay_ms; // the delay its lines were moved by, when one was asked for
    int64_t lines_moved = 0;
    // what was done to the track on the way (a rescale, a size change), in order
    struct Operation {
        std::string operation, summary;
        int64_t events_affected = 0, styles_affected = 0;
    };
    std::vector<Operation> operations;
    std::string frame_grid;            // the frame grid the file was written with (its label); empty: none
    subtitles::SurgicalStats surgical; // what writing with that grid did
};

// What a video is.                                            (JSON "video_properties")
struct EventVideoProperties {
    std::string path;
    media::VideoProperties props;
    std::optional<std::pair<int64_t, int64_t>> clock; // the rate of the exact constant-rate grid it may be given
};

// How two videos compare.                                     (JSON "video_comparison")
struct EventVideoComparison {
    std::string source_path, target_path;
    media::VideoComparison result;
};

// One frame of a video with a subtitle file drawn on it, written as a
// picture.                                                    (JSON "subtitle_frame")
struct EventSubtitleFrame {
    std::string video, subtitles, out;
    std::string index_file; // the video's frame index
    int64_t frame = 0;      // which frame, counted from 0
    int64_t frames = 0;     // how many the video has
    int64_t time_ms = 0;    // the frame's time, in whole milliseconds: the time the subtitles are drawn for
    int width = 0, height = 0;
    int pieces = 0; // how many pieces of subtitle were drawn (0: none is shown then)
};

// The fonts of a folder (the user's fonts folder), and how the style
// editor's Fonts panel lists them.                             (JSON "fonts")
struct EventFonts {
    std::string folder;
    bool there = false; // the folder is there
    std::vector<subtitles::FontFile> fonts;
    std::vector<subtitles::FontChoice> choices; // "(none)" first
};

// The fonts folder as a library: every font's place, the files there twice,
// and what a tidy did.                                  (JSON "font_library")
struct EventFontLibrary {
    std::string folder;
    bool there = false;
    subtitles::LibraryPlan plan;
    std::string ocr_font; // ocr.font_name: the font the OCR's tracks name
    bool applied = false; // the fonts were moved to their places
    int moved = 0, removed = 0;
};

// Fonts added to the library.                            (JSON "fonts_added")
struct EventFontsAdded {
    std::string folder;
    subtitles::LibraryAddition addition;
    bool applied = false;
};

// The style editor's preview, opened on a video: its frames. (JSON "preview")
struct EventPreview {
    std::string video, index_file;
    bool built = false; // the video's frames were indexed now (no index was there)
    int64_t frames = 0;
    int width = 0, height = 0;
    std::vector<int64_t> times_ms; // every frame's time, in whole milliseconds
};

// One picture of the preview: a frame with the script drawn on it.
//                                                             (JSON "preview_frame")
struct EventPreviewFrame {
    int64_t frame = 0, time_ms = 0;
    int width = 0, height = 0;
    int pieces = 0;           // how many pieces of subtitle were drawn
    std::vector<uint8_t> rgb; // red, green, blue of every pixel, row after row from the top
};

// The real time of every frame of a video.                    (JSON "frame_table")
struct EventFrameTable {
    std::string path;
    std::string index_file;
    bool built = false, rebuilt = false; // the index was made now; one was there and was no good
    int64_t frames = 0;
    std::string label;
    double nominal_frame_ms = 0; // the average frame length, holes left out
    double first_ms = 0, last_ms = 0;
    double regular_max_ms = 0; // the longest frame length that is part of the cadence
    std::vector<subtitles::TimelineGap> gaps;
    std::optional<std::pair<int64_t, int64_t>> clock; // the constant-rate formula the times were compared with
    std::vector<subtitles::FrameGridNote> notes;
};

// Everything a tool printed (tool-run).                      (JSON "tool_output")
struct EventToolOutput {
    std::string output;
};

// A command ended.                                           (JSON "result")
struct EventResult {
    std::string command;
    Status status = Status::Ok;
};

using Event = std::variant<
    EventLog, EventProgress, EventSetting, EventTool, EventFile, EventTrackContent, EventGpu, EventMuxOptions,
    EventTracks, EventTrackList, EventFolders, EventJobs, EventSetup, EventLayout, EventLayoutStates, EventTrackNames,
    EventJobPlan, EventFavoriteColors, EventOcrDictionaries, EventRomaji, EventFetched, EventModels,
    EventExternalSubtitles, EventEditTrack, EventJobStarted, EventLogsArchived, EventJobFinished, EventExtracted,
    EventAttachments, EventAudioDelay, EventSteppingZones, EventSteppingCuts, EventSteppingRefine, EventSteppingSeams,
    EventSteppingPlace, EventSteppingVerify, EventSteppingTrial, EventSteppingEdits, EventAudioFrames, EventAudioOpus,
    EventAudioCut, EventAudioFinish, EventDecoded, EventCorrelation, EventVideoDiff, EventFrameMatch, EventPictureMap, EventPictureMapApply, EventOcr,
    EventSubtitles, EventVideoProperties, EventVideoComparison, EventFrameTable, EventSubtitleFrame, EventFonts,
    EventFontLibrary, EventFontsAdded, EventPreview, EventPreviewFrame, EventToolOutput, EventResult>;

// Called from the thread that runs the command.
using EventSink = std::function<void(const Event &)>;

} // namespace vsg

#endif
