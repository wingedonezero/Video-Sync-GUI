// The engine: everything the app can do, as typed calls that report through
// typed events (events.h). The command line and the GUI are both written
// against this file and nothing below it, so what one can do or show, the
// other can too.
//
// A call runs in the thread that makes it and returns when the work is done;
// every event it produces is delivered from that thread before it returns.
// cancel() may be called from any thread.

#ifndef VSG_ENGINE_ENGINE_H
#define VSG_ENGINE_ENGINE_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "base/settings.h"
#include "engine/events.h"
#include "engine/setup.h"
#include "subtitles/picture_map_move.h"

namespace vsg {

namespace net {
struct Fetched; // net/fetch.h: what a fetch brought
}
namespace ocr {
struct TrackOutcome; // ocr/track.h: what a track read by OCR comes to
}

struct EngineOptions {
    std::string config_path;       // empty: .config/vsg.toml next to the programs
    std::vector<std::string> sets; // "group.key=value", for this run only
    bool verbose = false;          // detail lines too, whatever log.level says
    std::string program = "vsg";   // the program's name: its app log is named after it
    std::string command_line;      // what was asked of it, for the app log
    // A program that stays open (the GUI): an app log of its own for every
    // start, and the folders it keeps things in made when it starts. Without
    // it (the command line): one app log, appended to.
    bool session = false;
    std::string log_path; // this run's log lines and results into this file too (not the detail lines)
};

class Engine {
  public:
    // Events go to sink from here on; log lines of the whole program too.
    explicit Engine(EventSink sink);
    ~Engine();
    Engine(const Engine &) = delete;
    Engine &operator=(const Engine &) = delete;

    // Reads the settings file (bringing it up to date), applies sets and
    // opens the app log. Must succeed before any command.
    Status init(const EngineOptions &options);

    // Commands. Each ends with an EventResult.
    Status settings(); // every setting in effect
    // Changes settings and writes the settings file: pairs of name ("group.key")
    // and value. One that is refused is an error line and the others are still
    // changed; each one changed is reported as it now stands.
    Status set_settings(const std::vector<std::pair<std::string, std::string>> &changes);
    Status tools(); // the external programs: found, version
    // Where the app keeps things (base/folders.h), and which of the folders
    // are there; with make, the ones a window makes at its start are made.
    Status folders(bool make);
    Status probe(const std::string &path); // a media file's streams
    // Each track's content as one checksum that does not depend on the file
    // it sits in (media/track_content.h): the same track in a source, in a
    // step's file and in a merged output has the same value. The whole file
    // is read once.
    Status checksum(const std::string &path);
    Status gpu_info(); // starts the GPU worker and reports what it finds
    // mkvmerge's arguments for the merge plan in a JSON file (mux/plan_json.h),
    // with the mux settings in effect.
    Status mux_options(const std::string &plan_path);
    // A file's tracks and attachments as mkvmerge reports them, with container delays.
    Status tracks(const std::string &path);
    // A source file's tracks with their descriptions, as the selection dialog lists them.
    Status track_list(const std::string &path, const std::string &role);
    // The jobs the sources give (jobs/discover.h): paths by position, Source 1
    // first; a file is one job, a folder a batch. In the queue's order.
    Status jobs(const std::vector<std::string> &paths);
    // The analysis of every job of a queue, top to bottom: for each, its
    // folder under the output folder and its own log there, the tools
    // checked, then the delay of every other source against Source 1 (by the
    // audio, or by the pictures when the method is VideoDiff), as a job's
    // first step does it. Nothing is extracted or merged. A cancel ends the
    // running job and starts no other. Each job is an EventJobStarted and an
    // EventJobFinished.
    struct QueueEntry {
        bool batch = false; // a folder's jobs, kept together: they write into one folder
        std::vector<jobs::Job> jobs;
    };
    Status analyze(const std::vector<QueueEntry> &queue);
    // The whole job for every job of the queue, each by its saved layout:
    // the analysis, the tracks taken out, the audio made ready, the fonts
    // taken out, mkvmerge run, the output put into the job's folder under
    // Source 1's file name (an older file of that name is replaced; a file
    // that is one of the job's own sources never is). An EventJobPlan
    // after the last step that ran, then the final audit (its findings are
    // in the job's result). Not built yet, and said by the job it touches:
    // stepping correction (a stepped source gets one delay).
    // stop_after: a step's name ("extract", "audio", "subtitles",
    // "chapters", "attachments", "plan")
    // to end every job after, its work folder kept so that what the step
    // left can be looked at; empty: the whole job.
    // skip_unconfigured: a job that was never set up is passed over (the
    // queue window's way); else it fails.
    // ocr_answers: a folder of what the OCR model said of each image track ("<track file name>.answers.json",
    // as `ocr --answers-out` writes it), read instead of asking the model (for the tests).
    Status merge(const std::vector<QueueEntry> &queue, const std::string &stop_after = {},
                 bool skip_unconfigured = false, const std::string &ocr_answers = {});
    Status merge_sources(const std::vector<std::string> &paths, const std::string &stop_after = {},
                         const std::string &ocr_answers = {});
    // The same for the jobs the sources give (jobs/discover.h): one job, or a folder's as a batch.
    Status analyze_sources(const std::vector<std::string> &paths);
    // ---- a job's set-up and its layout (jobs/setup.h, jobs/layout.h) ----
    // What a job's set-up opens with: every source's tracks, which sources
    // can give the chapters, and the job's saved layout put back onto the
    // tracks, when it has one. An EventSetup. A front end changes the set-up
    // it was given with the rules of engine/setup.h and hands it back to
    // setup_save.
    Status setup(const jobs::Job &job);
    // The set-up saved as the job's layout (an EventLayout, "saved"). One
    // with no row is refused.
    Status setup_save(const jobs::Job &job, const jobs::Setup &setup);
    // The job's saved layout (an EventLayout, "shown"); an error when it has none.
    Status layout(const jobs::Job &job);
    // Which of the jobs have a layout (an EventLayoutStates).
    Status layout_states(const std::vector<jobs::Job> &jobs);
    // The jobs' layouts removed (then an EventLayoutStates); and every layout there is.
    Status layout_remove(const std::vector<jobs::Job> &jobs);
    Status layout_clear();
    // A copied layout made the layout of other jobs of the same batch (the
    // jobs added together from folders): each must have the same tracks as
    // the copied one's job, track for track, or it is skipped with a
    // warning. An EventLayout ("pasted") for each one done. Refused when the
    // entry is no batch or the layout was not copied from one of its jobs.
    Status layout_paste(const jobs::LayoutData &copied, const QueueEntry &entry, const std::vector<size_t> &onto);
    // The same by sources, for the command line. job: which of the jobs the
    // sources give, counted from 1 as `jobs` lists them (0: the only one).
    // steps_path: a file of steps (jobs/setup.h) done to the set-up, which
    // is then saved; empty: the set-up is only shown.
    Status setup_sources(const std::vector<std::string> &paths, int64_t job, const std::string &steps_path);
    Status layout_sources(const std::vector<std::string> &paths, int64_t job);
    Status layout_states_sources(const std::vector<std::string> &paths);
    Status layout_remove_sources(const std::vector<std::string> &paths);
    // from, onto: jobs of the batch counted from 1; onto empty: every other job.
    Status layout_paste_sources(const std::vector<std::string> &paths, int64_t from, const std::vector<int64_t> &onto);
    // Subtitle files that are in no source, to be taken into a set-up: each
    // is looked at with ffprobe; one with a subtitle stream is a track
    // ("External", track 0 of its file), one without is a warning. An
    // EventExternalSubtitles.
    Status external_subtitles(const std::vector<std::string> &files);
    // A subtitle track made ready for the style editor (engine/edit.cpp):
    // taken out of its file with mkvextract (a subtitle file that is in no
    // source is read where it is), SubRip made into ASS, the file's fonts
    // taken out for the preview. An EventEditTrack: the track as the editor
    // holds it, what its table and lists show, and where things are.
    struct EditTrack {
        std::string file;             // the file the track is in, or a subtitle file
        std::optional<int64_t> track; // the track's id; nothing for a subtitle file
        std::string video;            // what the preview is to play: handed on in the event
        // Where the track and the fonts are taken out to (each source's in a
        // folder of its own there; a source's fonts once). Empty: a folder
        // of its own under edit_folder(), removed when the call ends.
        std::string folder;
        // The records of an earlier visit, as a layout holds them (JSON;
        // empty for none): the editor opens with them.
        std::string style_patch, font_replacements, filter_config;
        // Steps done in the editor once it is open (subtitles/editor.h:
        // apply_editor_steps; a JSON object with a list "steps"). Empty: none.
        std::string steps;
        // The script edits of an earlier visit (a resample, lines without
        // their tags, lines given another style), as a layout holds them.
        std::string script_edits;
        // An image track (VobSub, PGS): it is read by OCR first, as the job
        // will read it (the ocr settings, the track's language; neither a
        // report nor a debug folder is written), once for a folder: the text
        // is kept beside the track taken out and read from there the next
        // time. ocr_answers: saved answers of the model to read from instead
        // of asking it (ocr's --answers).
        bool ocr = false;
        std::string ocr_language = "eng";
        std::string ocr_answers;
    };
    Status edit_track(const EditTrack &work);
    // The same for a row of a set-up (jobs::edit_request says which file,
    // which track, which video; a row the editor does not open for is an
    // error), and for a row of a job's saved set-up, by its sources (a
    // subtitle file that is in no source is not in a set-up opened again).
    // With a steps file the steps are done in the editor, its result is put
    // on the row as OK does, and the job's layout is saved.
    // An image track with OCR ticked is read by OCR first (EditTrack::ocr),
    // in the track's own language; ocr_answers: saved answers of the model
    // to read from instead of asking it.
    Status edit_row(const jobs::Setup &setup, size_t row, const std::string &folder,
                    const std::string &ocr_answers = {});
    Status edit_row_sources(const std::vector<std::string> &paths, int64_t job, size_t row, const std::string &folder,
                            const std::string &steps_path = {}, const std::string &ocr_answers = {});
    // Where the style editor's files go: "style_editor" under the work folder.
    std::string edit_folder() const;
    // The saved track names (jobs/track_names.h), kept beside the settings file:
    // "list" (all, sorted as they are shown), "find" (those that hold the
    // text first), "add" (first), "rename" (first to second), "remove"
    // (first). An EventTrackNames; a name that is not added, renamed or
    // removed (empty, there already, not there) is a warning and the list
    // stays as it is. audio: the audio tracks' list, kept in a file of its
    // own beside the other.
    Status track_names(const std::string &action, const std::string &first = {}, const std::string &second = {},
                       bool audio = false);
    // The favourite colours (jobs/favorite_colors.h), kept beside the settings
    // file: "list"; "add" (first: the name as it was typed, second: the
    // colour, "#AARRGGBB" or "#RRGGBB"); "update" (first: the id, second: the
    // name as typed, third: the colour, or empty to keep it); "remove"
    // (first: the id). An EventFavoriteColors; a colour that is not added,
    // changed or removed (no name typed, no colour, an id nobody has) is a
    // warning and the list stays as it is.
    Status favorite_colors(const std::string &action, const std::string &first = {}, const std::string &second = {},
                           const std::string &third = {});
    // The OCR dictionary editor (ocr/dict_edit.h) on the OCR folder of the
    // settings in effect. `request`: a steps file's text ({"steps": [...],
    // "show": {...}}), or nothing to only show the folder. The steps are
    // done in turn, to the first that is refused (message 863); then an
    // EventOcrDictionaries says what each done step answered and what the
    // editor's tabs show now. Showing the folder makes what is missing in
    // it (an empty rule file, the two word lists, Subtitle Edit's folder).
    Status ocr_dictionaries(const std::string &request = {});
    // The romaji list of the OCR folder (ocr/romaji.h). "status": what
    // the editor's Romaji tab shows. "build": the list is made from the
    // JMdict file of the folder (JMdict_e.gz), with a line for each thing
    // it does; where that file is missing it is fetched first. "rebuild":
    // the file is fetched anew, then the list made. A fetch that fails,
    // or a file that cannot be read, leaves the folder's list and JMdict
    // file as they were. `addresses`: where to fetch from, in the order
    // tried; none: the JMdict project's own (ocr::jmdict_addresses). An
    // EventRomaji either way.
    Status romaji(const std::string &action = "status", const std::vector<std::string> &addresses = {});
    // A file fetched from an http or https address into `to` (net/fetch.h):
    // progress as it arrives, then an EventFetched with its size and
    // SHA-256. What was at `to` stays when the fetch fails or is stopped.
    Status fetch(const std::string &url, const std::string &to);
    // The models the app uses (net/models.h) and the romaji list. "list":
    // what of each is on the machine (by the files' sizes). "verify": the
    // same with every file hashed. "fetch": what is missing of the models
    // named (none named: of all) is fetched into the app's model folders, a
    // large file going on from where an earlier fetch stopped, and every
    // fetched file is held against the list's size and SHA-256 (a file that
    // is not the one named is not kept: message 874); "romaji" builds the
    // romaji list. `list_file`: a model list of one's own in place of the
    // app's (a mirror; a test's server). An EventModels at the end.
    Status models(const std::string &action = "list", const std::vector<std::string> &ids = {},
                  const std::string &list_file = {});
    // Extracts tracks (all, or the given ids) into out_dir, named for role ("Source 2").
    Status extract(const std::string &path, const std::string &out_dir, const std::string &role,
                   const std::optional<std::vector<int64_t>> &track_ids);
    // Extracts the font attachments into out_dir.
    Status attachments(const std::string &path, const std::string &out_dir, const std::string &role);
    // How a delay (ms, as the analysis reports it) is put into audio of this
    // sample rate: samples of silence or cut, what is left over, the edit
    // plan; capped at the video's end when one is given.
    Status audio_delay(double delay_ms, int64_t rate, std::optional<Ns> video_end);
    // The packets mkvmerge will make of a raw audio file (as mkvextract
    // writes it) of a codec family ("ac3", "truehd", "dts", "aac", "mpa"):
    // how many, their length, and anything that keeps the file from being cut.
    Status audio_frames(const std::string &family, const std::string &path);
    // An Ogg Opus file: its packets, pre-skip, end position and length.
    Status audio_opus(const std::string &path);
    // Cuts an extracted audio track that keeps its codec, for a delay (ms, as
    // the analysis reports it) and, if given, the video's end: whole units of
    // a byte codec, samples of a WAV or Opus file. kind is a kind's name
    // ("ac3", "truehd", "dts", "aac", "mpa", "pcm", "opus") or a Matroska
    // codec id ("A_EAC3"). dst is written only when something is cut.
    Status audio_cut(const std::string &kind, double delay_ms, const std::string &src, const std::string &dst,
                     std::optional<Ns> video_end, bool remove_dialnorm);
    // Makes a FLAC of an extracted audio track with a delay (ms, as the
    // analysis reports it) put into the samples, cut at the video's end when
    // one is given, and checks the result against the source. out is left
    // behind only when the check passes.
    Status audio_finish(const std::string &src, double delay_ms, const std::string &out, std::optional<Ns> video_end);
    // Decodes one audio stream of a file as the correlation gets it: mono,
    // 32-bit floats, 48 kHz. Reports how many samples and their checksum.
    Status decode(const std::string &path, int64_t stream_index);
    // Measures the delay between one audio stream of each of two files, as
    // the analysis does: both decoded and filtered, windows across the file
    // correlated on the GPU, one delay chosen from them (all by the analysis
    // settings). role names the second file in the log ("Source 2"). With
    // separate, and a separation mode set, both tracks are separated first
    // (their voices kept, or everything but them) and the method and delay
    // mode the settings give for separated pairs are used.
    // stepping_data: when the delays come in steps, what the analysis found
    // is kept in this file for `stepping` (the file a job keeps in its work
    // folder; its track is tgt_stream).
    Status correlate(const std::string &ref_path, int64_t ref_stream, const std::string &tgt_path, int64_t tgt_stream,
                     const std::string &role, bool separate = false, const std::string &stepping_data = {});
    // Stepping correction, part by part (stepping/*.h), on a stepped
    // source's kept analysis.
    // The stretches in which the delay changes. valid: the groups to make
    // them of (empty: every group of the file). chapters_of: a media file
    // whose chapter marks let a small group be given back (noise recovery);
    // empty: not tried.
    Status stepping_zones(const std::string &data_file, const std::vector<int64_t> &valid,
                          const std::string &chapters_of);
    // The place to cut in each of those stretches, found in the source's
    // own audio (silence, sudden loud moments, the nearest zero crossing,
    // the other audio tracks at the place). The stretches are made as a job
    // makes them: with the source file's own chapter marks. track: which of
    // the file's audio streams is decoded (none: the one the analysis was
    // kept for). cuts_file: the places written for `stepping edits`.
    // ref_video: Source 1's video, to move a cut to one of its keyframes
    // when that keeps it inside the silence; empty: not done.
    Status stepping_cuts(const std::string &data_file, const std::string &media_file, const std::vector<int64_t> &valid,
                         std::optional<int64_t> track, const std::string &cuts_file, const std::string &ref_video);
    // Frame refinement (stepping/frame_refine.h): the places of a cuts
    // file made exact by the two videos' pictures, where the pictures are
    // sure and the place they give lies in the silence. cuts_out: the
    // places written again, with what the refinement found; empty: not
    // written.
    Status stepping_refine(const std::string &cuts_file, const std::string &src1_video, const std::string &src2_video,
                           const std::string &cuts_out);
    // Where the delay really changes at each of the analysis' steps, found in the audio millisecond by
    // millisecond (stepping/seam.h): both tracks as the analysis decodes them, the stretches made as a job
    // makes them. tgt_stream none: the stream the analysis was kept for.
    Status stepping_seams(const std::string &data_file, const std::string &src1_file, int64_t ref_stream,
                          const std::string &src2_file, std::optional<int64_t> tgt_stream,
                          const std::vector<int64_t> &valid);
    // Where in each seam the correction's edit goes (stepping/place.h): the seams found as stepping_seams
    // finds them (on the track the analysis measured: the same language as Source 1's, as a rule), and for
    // each seam a place that is quiet in every track that gets the edit. only: those tracks, as audio streams
    // of the source file (in a job: its audio tracks that go into the output, which need not hold the measured
    // one); none: every audio track of the file. cuts_out: the places written as a cuts file (for edits, verify and
    // trial); empty: not written. It is not written when a seam could not be placed.
    Status stepping_place(const std::string &data_file, const std::string &src1_file, int64_t ref_stream,
                          const std::string &src2_file, std::optional<int64_t> tgt_stream,
                          const std::vector<int64_t> &valid, const std::string &cuts_out,
                          const std::optional<std::vector<int64_t>> &only = std::nullopt);
    // Every cut of a cuts file checked against Source 1's audio
    // (stepping/verify.h): a second of the source 5, 3 and 1 s before and
    // after each must line up at the delay of its side. ref_stream,
    // tgt_stream: which audio stream of each file (tgt_stream none: the
    // first). Reported; nothing fails for it.
    Status stepping_verify(const std::string &cuts_file, const std::string &src1_file, int64_t ref_stream,
                           const std::string &src2_file, int64_t tgt_stream);
    // The trial track: the source's audio with the edits of a cuts file
    // made, as a mono FLAC, correlated against Source 1 window by window
    // (a window counts from qa_threshold on); the correction passes when
    // qa_min_accepted_pct of the windows count, their median delay is near
    // 0 and they do not scatter. keep: where the trial track is left;
    // empty: it is made in the work folder and removed.
    Status stepping_trial(const std::string &data_file, const std::string &cuts_file, const std::string &src1_file,
                          int64_t ref_stream, const std::string &src2_file, std::optional<int64_t> tgt_stream,
                          double qa_threshold, double qa_min_accepted_pct, const std::string &keep);
    // The edit list for the places to cut that a file names, and the edits
    // it makes of samples at `rate`. start_offset_ms: what is added to the
    // first delay (a job's global shift).
    Status stepping_edits(const std::string &data_file, const std::string &cuts_file, int64_t rate,
                          double start_offset_ms);
    // Measures the delay of the second file's video against the first's from
    // the pictures themselves (VideoDiff): every frame of both reduced to a
    // fingerprint, the frames matched, the delay most matches agree on.
    Status videodiff(const std::string &ref_path, const std::string &tgt_path);
    // The picture map of another release's video onto an interlaced or telecined Source 1 (analysis/picture_map.h):
    // both videos read through as pictures, held against each other by the GPU worker, and the other video's
    // frames crossed off in order against Source 1's halves. out_folder: where the map is written
    // (picture_map.json); empty: nowhere. Experimental: nothing in a job uses it yet.
    Status picture_map(const std::string &source1, const std::string &other, const std::string &out_folder);
    // A subtitle file of the other release put on Source 1 by a picture map that picture_map wrote: only its
    // lines' times change (subtitles/picture_map_move.h). Written as out's ending says, with a report of every
    // line beside it (<out>.report.json). No video is read.
    Status picture_map_apply(const std::string &map_file, const std::string &subtitle, const std::string &out);
    // Reads a subtitle file (.ass, .ssa, .srt, .vtt) and reports what it
    // holds. With out, also writes it again as that name's ending says
    // (.ass, .ssa, .srt), its times rounded as rounding says ("floor",
    // "round", "ceil"; empty: "floor").
    Status subtitles(const std::string &path, const std::string &out, const std::string &rounding);
    // The same with more done on the way. delay_ms: every line is moved by
    // it first (time-based sync with the delay put into the lines).
    // frames_of: a video the lines are shown on; its real frame times (its
    // index kept in index_folder) are used when writing, so that rounding
    // moves no line onto another frame.
    struct SubtitleWork {
        std::string rounding;
        std::optional<double> delay_ms;
        std::string frames_of;
        std::string index_folder;
        // Moves the script onto another video's picture: the target's stored
        // size, the shape of its pixels, and what is known of the video the
        // script was made for (its display aspect, its stored size).
        std::optional<std::pair<int64_t, int64_t>> rescale_to;
        std::pair<int64_t, int64_t> target_sar{1, 1};
        std::optional<std::pair<int64_t, int64_t>> source_dar;
        std::optional<std::pair<int64_t, int64_t>> source_size;
        // Every style's font size times this.
        std::optional<double> size_multiplier;
    };
    Status subtitles(const std::string &path, const std::string &out, const SubtitleWork &work);
    // What a video is (frame rate, interlaced or soft-telecined, a DVD or
    // not), from ffprobe and, when installed, mediainfo. With a second
    // video, that one too and how the two compare.
    Status video_properties(const std::string &path, const std::string &other);
    // The real time of every frame of a video, from its ffms2 index (kept in
    // index_folder under the video's own index name), with what the timeline
    // shows: a first frame not at 0, holes, and whether the constant-rate
    // formula gives the same times.
    Status frame_table(const std::string &path, const std::string &index_folder);
    // One frame of a video with a subtitle file drawn on it (media/
    // subtitle_draw.h), written as a PNG: what the style editor's preview
    // shows. The frame is named by its number, by a time (the frame on
    // screen then) or by a line's start (the first frame from that time
    // on: where the line is first seen); with none of them, the first
    // frame. The video's index is kept in index_folder(). An
    // EventSubtitleFrame.
    struct SubFrame {
        std::string video, subtitles, out;
        std::optional<int64_t> frame, time_ms, start_ms;
        // The frame is played to from this one (every frame from it on is
        // laid out in turn, as a player does it), not gone to directly: a
        // line keeps the place it was given while it stays on screen.
        std::optional<int64_t> play_from;
        std::string fonts_folder;            // fonts beside the machine's own; empty for none
        std::vector<std::string> font_files; // single font files beside those (a style's replacement font)
    };
    Status sub_frame(const SubFrame &work);
    // Where the videos' frame indexes are kept: "vs_indexes" under the work
    // folder, as in the Python app.
    std::string index_folder() const;

    // The style editor's preview, kept open while its window is: a video's
    // frames with a script drawn on them, one after another, without the
    // video being opened anew for each (engine/preview.cpp). One at a time:
    // opening another closes the one before.
    //   preview_open: the video opened (indexed first when it has no index
    //     yet, which takes a while), an EventPreview.
    //   preview_show: one frame, an EventPreviewFrame. script: the script
    //     drawn from now on (given with the first frame, and whenever it
    //     was changed). played: the frame is played to from the one shown
    //     before (the frames between are laid out in turn, so a line keeps
    //     the place it has); else it is gone to directly, laid out afresh.
    //   preview_close: the video let go of.
    struct PreviewOpen {
        std::string video, fonts_folder;
    };
    struct PreviewShow {
        std::optional<std::string> script;
        // The single font files the script is drawn with from now on (the
        // fonts put in a style's place), given when they changed.
        std::optional<std::vector<std::string>> font_files;
        int64_t frame = 0;
        bool played = false;
    };
    // The fonts of a folder (empty: the user's fonts folder, by the
    // settings), each with its names, and the list the editor's Fonts panel
    // offers of them. An EventFonts.
    Status fonts(const std::string &folder = {});
    // The font size the OCR gives a track read from pictures of this height, at a ratio in percent
    // (ocr.font_size_ratio): for a window that shows what a ratio means. Holds nothing, runs nothing.
    static int64_t ocr_font_size(int64_t picture_height, double ratio_percent);
    // The fonts folder as a library (subtitles/font_library.h): where each
    // font would go and under which name, which files are there twice;
    // with `apply` the fonts are moved there, and with `remove_duplicates`
    // the files that are there twice removed. An EventFontLibrary.
    Status fonts_tidy(const std::string &folder = {}, bool apply = false, bool remove_duplicates = false);
    // Fonts of files and folders put into the library: one it has not is
    // copied to its place, one it has is left out. An EventFontsAdded.
    Status fonts_add(const std::vector<std::string> &from, const std::string &folder = {});
    Status preview_open(const PreviewOpen &work);
    Status preview_show(const PreviewShow &work);
    Status preview_close();
    // The folder a set-up window's style editor takes things out to: one
    // under edit_folder() by that name; and that folder removed, when the
    // window closes.
    std::string edit_session_folder(const std::string &name) const;
    Status edit_close(const std::string &name);
    // Video-verified sync's measurement: how far the source video's pictures
    // are from the target's, in whole frames, as a delay for the source's
    // subtitles. Frames of both are read (their indexes kept in
    // index_folder), described on the GPU by the backend the settings name,
    // and matched (analysis/frame_match.h); a second backend, when the
    // settings name one, is run as a check on the first.
    struct VideoVerify {
        std::string source, target, index_folder;
        double total_delay_ms = 0;  // the audio delay, global shift included
        double global_shift_ms = 0; // the global shift that is in it
        std::string source_key;     // "Source 2": part of a report's file name
        std::string report_folder;  // a report of each pass is written here; empty: none
    };
    Status video_verify(const VideoVerify &work);
    // Turns an image subtitle track (.idx with its .sub, or .sup) into text:
    // every picture read by the OCR model in the GPU worker (started once
    // for the track), the lines fixed up, grouped and made into a track by
    // the ocr settings; the report and the debug folder written when those
    // are on.
    struct Ocr {
        std::string input;    // .idx, .sub (its .idx is beside it) or .sup
        std::string output;   // the subtitle file to write (.ass, .srt); empty: none
        std::string json_out; // the track with everything OCR knows of each line, as JSON; empty: none
        std::string language = "eng";
        std::string logs_folder;              // the report goes here; empty: beside the input
        std::string debug_folder;             // the debug folder is made here; empty: the logs folder
        std::string answers_out;              // what the model said for each subtitle is written here; empty: not kept
        std::string answers_in;               // such a file to read from instead of asking the model
        std::optional<std::string> font_name; // the OCR font a job chose by its Source 1; none: ocr.font_name
    };
    Status ocr(const Ocr &work);
    // Runs any program through the tool runner, with the log settings in effect.
    Status tool_run(const std::vector<std::string> &argv);

    // Stops the running command as soon as it can; safe from any thread.
    void cancel();

    // A front end's own kept values (window size).
    const Settings &config() const { return settings_; }
    Status store_setting(const std::string &name, const std::string &value);

  private:
    // The first half of stepping_seams and stepping_place: the analysis' stretches and the seam in each, by the
    // audio. Nothing: it failed, and the error is logged.
    std::optional<EventSteppingSeams> audio_seams(const std::string &data_file, const std::string &src1_file,
                                                  int64_t ref_stream, const std::string &src2_file,
                                                  std::optional<int64_t> tgt_stream, const std::vector<int64_t> &valid);
    EventSink sink_;
    Settings settings_;
    std::atomic<bool> cancel_{false};
    std::atomic<bool> show_detail_{false}; // (read by the log's sink, which other threads write to)
    bool verbose_ = false;                 // --verbose: detail lines whatever log.level says
    std::string program_ = "vsg";
    bool session_ = false;
    bool results_to_file_ = false; // --log: a command's results are written to the file too
    Folders where() const;         // the folders by the settings in effect now
    bool make_folders(const Folders &folders);

    // the set-up and the layouts (engine/setup.cpp)
    std::string layouts_folder() const;
    jobs::TrackInfo job_tracks(const jobs::Job &job);
    std::vector<jobs::ChapterChoice> chapter_choices(const jobs::TrackInfo &tracks);
    Result<QueueEntry> entry_of(const std::vector<std::string> &paths);
    Result<jobs::Job> job_of(const std::vector<std::string> &paths, int64_t number);
    Result<jobs::Setup> open_setup(const jobs::Job &job);
    bool save_setup(const jobs::Job &job, const jobs::Setup &setup);
    void send_states(const std::vector<jobs::Job> &jobs);
    // the style editor (engine/edit.cpp)
    Result<EventEditTrack> ready_track(const EditTrack &work);
    Result<EventEditTrack> edit_made(EditTrack work);
    // An image subtitle track read into text (what `ocr` does before it writes anything). no_files: neither
    // the report nor the debug folder is written (the style editor's run). Stopped: OcrCancelled.
    struct OcrRun {
        std::string input, format; // the file read, "vobsub" or "pgs"
        double load_seconds = 0;
        bool replayed = false;
    };
    Result<ocr::TrackOutcome> ocr_track(const Ocr &work, bool no_files, OcrRun &run);
    // the lines a finished OCR run ends with (how many subtitles, the report's short form)
    void ocr_said(const ocr::TrackOutcome &outcome, double took);
    // a merge's OCR rows are read from answers kept in this folder ("<track file name>.answers.json") instead
    // of by the model: for the tests
    std::string merge_ocr_answers_;
    Status edit_ready(EditTrack work);
    Result<EditTrack> edit_work_of(const jobs::Setup &setup, size_t row, const std::string &folder);
    // a track's styles, the track taken out of its file for it (jobs::TrackStylesProbe)
    jobs::TrackStyles track_styles(const std::string &file, std::optional<int64_t> track);
    // what of a layout does not fit the job's files (jobs::check_layout); a list brought up to date is saved
    std::vector<std::string> layout_issues(jobs::LayoutData &layout, const jobs::Job &job);

    void begin();
    // A fetch with its progress sent as it goes (`task`: what the progress is of) and its start and end logged.
    // resume: a large file goes on from what an earlier fetch left, and keeps what arrived when it stops
    Result<net::Fetched> fetch_to(const std::string &url, const std::string &to, const std::string &task,
                                  bool resume = false);
    // a file's SHA-256 as hex digits; empty when it cannot be read
    static std::string sha256_of(const std::string &path);
    // the romaji list built ("build") or built anew ("rebuild"), its dictionary fetched when needed (romaji())
    Status romaji_build(const std::string &action, const std::vector<std::string> &addresses, EventRomaji &out);
    media::ToolLogOptions tool_log_options() const;
    // Where a tool is: the setting, else ours next to the app (bundled), else its name for PATH.
    std::string tool_path(const std::string &name, bool bundled) const;
    // mediainfo, which need not be installed: its path, or empty.
    std::string mediainfo_path() const;
    mux::ExtractTools extract_tools() const;
    void send(const Event &event) const;
    Status finish(const std::string &command, Status status);
    // The same without the app log's line when all went well: for a command that is one of many alike (a preview's
    // frame).
    Status finish_quiet(const std::string &command, Status status);
    struct Preview;
    std::shared_ptr<Preview> preview_;
    // Source separation of the two tracks of a pair, in place: both, or
    // (when either fails, which is logged) neither. Returns whether it was done.
    // kept: Source 1's separated audio from an earlier pair of the same job (used when it is there, filled when it is
    // not)
    bool separate_pair(std::vector<float> &ref, std::vector<float> &tgt, int64_t rate, const std::string &target,
                       const std::string &model_name, const std::string &role, std::vector<float> *kept = nullptr);
    Result<std::vector<float>> separate_track(std::span<const float> pcm, int64_t rate, const std::string &target,
                                              const std::string &folder, const std::string &weights);

    // One audio track measured against another: what `correlate` reports. A
    // failure comes back as its error, not logged, for the caller to word.
    struct PairWork {
        std::string ref_path;
        int64_t ref_stream = 0;
        std::string tgt_path;
        int64_t tgt_stream = 0;
        std::string role;
        bool separate = false;
        // a job's analysis: Source 1's separated audio, kept for the job's next source (it is the same for each)
        std::vector<float> *separated_ref = nullptr;
        // a job's analysis: the lines the Python app's step writes around the decode and the run
        bool step_lines = false;
        // Called once the results' diagnosis is logged, before a delay is chosen from them. When it gives a
        // delay (a stepped source's first part: rounded, and with its fraction), that one stands and none is
        // chosen.
        std::function<std::optional<std::pair<Ms, double>>(const analysis::Diagnosis &,
                                                           std::span<const analysis::WindowResult>)>
            after_diagnosis;
        // The check of a stepping correction's trial track (qa_check.py): one method, the whole file from 5 % to
        // 95 % whatever the analysis' own range, a window accepted at this match; and only the windows come
        // back (no diagnosis, no delay chosen).
        std::optional<double> qa_min_match;
        // A merge: the several-methods comparison (analysis.multi_correlation_enabled) is for an analysis alone,
        // a merge measures with the one method that is set (analysis_step.py: `and (not ctx.and_merge)`).
        bool merging = false;
    };
    Status correlate_pair(const PairWork &work, std::optional<EventCorrelation> &out, Error &error);
    // times: the map as the subtitle code takes it, when wanted. other_name: what its row is called ("Source 2")
    Status picture_map_pair(const std::string &source1, const std::string &other, const std::string &other_name,
                            const std::string &out_folder, EventPictureMap &out, Error &error,
                            subtitles::PictureTimes *times = nullptr);
    // the picture map's section of a log (as the correlation summary's): a ruled title, rows of a name and a
    // value written as the map goes, a closing rule (picture_map.cpp)
    static void picture_map_open(const std::string &title);
    static void picture_map_row(std::string_view name, const std::string &value);
    static void picture_map_close();
    Status videodiff_pair(const std::string &ref_path, const std::string &tgt_path, std::optional<EventVideoDiff> &out,
                          Error &error);

    // analyze.cpp: the queue, a job's shell, the analysis step. merge: null for a queue that is only analysed,
    // else the step every job ends after (empty: none)
    struct StepOutcome;
    struct StepEnd;
    struct JobRun;
    Status run_queue(const std::vector<QueueEntry> &queue, const std::string *merge = nullptr,
                     bool skip_unconfigured = false);
    EventJobFinished run_job(const QueueEntry &entry, int64_t entry_at, int64_t job_at, int64_t number, int64_t total,
                             const std::string *merge);
    // temp: the job's work folder (a stepped source's analysis is kept there for its correction)
    StepOutcome analysis_step(const jobs::Job &job, const std::vector<jobs::LayoutItem> &rows, const std::string &temp,
                              bool merging);
    // merge.cpp: the steps of a merge after the analysis
    StepEnd extraction_step(JobRun &run);
    // audio_step.cpp: every audio track sent its way (into FLAC, cut in its codec, left as it is, or a stepped
    // source's put right)
    StepEnd audio_step(JobRun &run);
    // correction_step.cpp: every stepped source's edit list found and checked, at the audio step's start
    StepEnd correction_step(JobRun &run);
    // the measurement of video_verify: the first backend's pass, and a second backend's as a check on it when
    // the settings name one (a stopped run is told by cancel_)
    struct VideoMatch {
        analysis::FrameMatchResult match;
        std::optional<analysis::FrameMatchResult> cross_match;
        std::optional<analysis::CrossCheck> cross_check;
    };
    VideoMatch match_videos(const VideoVerify &work);
    // subtitle_step.cpp: every subtitle row's way (passed on as it is, or a text track read, changed and written);
    // one text track's whole way; whether a row asks for nothing; Source 1's frame grid for a job
    StepEnd subtitle_step(JobRun &run);
    // video-verified sync: every other source with subtitle rows matched against Source 1's pictures, once
    void video_verified_pass(JobRun &run);
    // the frame audit of a track whose lines were moved onto Source 1's frames
    void frame_audit(JobRun &run, const subtitles::Data &data, const subtitles::FrameGrid *grid, double offset_ms,
                     const std::string &job_name);
    Result<void> subtitle_track(JobRun &run, mux::PlanItem &item, std::optional<double> video_duration_ms,
                                std::optional<subtitles::Data> read_by_ocr = std::nullopt);
    bool subtitle_row_passed_on(const JobRun &run, const mux::PlanItem &item) const;
    const subtitles::FrameGrid *source1_grid(JobRun &run, const subtitles::FrameClock *clock);
    // an image track read by OCR (the original kept beside the text, the default OCR font put in); nothing when
    // the reading failed (the image track then stays as it is)
    std::optional<subtitles::Data> ocr_row(JobRun &run, mux::PlanItem &item, std::vector<mux::PlanItem> &kept);
    // an image track (PGS, VobSub) moved by its delay in the app, and its audit
    // The picture map for one source of a job (video_verified.picture_map): made, checked, and kept in the job's
    // record. Gives the one move in ms for the source's image tracks; nothing: not made or not trusted, and the
    // source is synced as if the setting were off.
    std::optional<double> picture_map_source(JobRun &run, const std::string &key, const std::string &path,
                                             double audio_delay_ms);
    void image_track(JobRun &run, mux::PlanItem &item, bool pgs);
    // chapters_step.cpp: a source's chapters made ready for the output (never the end of a job); one source's
    // chapter file worked on and written into the work folder, or nothing when it has none
    void chapters_step(JobRun &run);
    std::optional<std::string> chapter_file(JobRun &run, const std::string &from, const mux::ChapterWork &how);
    // a batch's job logs put into one zip file in its folder, the single files removed
    void archive_logs(int64_t entry, const std::string &folder);
    // A merged batch's debug folders (<folder>/debug/<kind>), each zipped into <kind>.zip beside it and removed.
    void archive_debug(const std::string &folder);
    // audit_step.cpp: the output read back and held against the plan (never the end of a job)
    audit::Outcome audit_step(JobRun &run);
    // merge.cpp: the fonts of the sources chosen for it taken out; the plan made mkvmerge's options, with the
    // check that every file they name is there; mkvmerge run and the output put in its place
    StepEnd attachments_step(JobRun &run);
    // font_library.cpp: the fonts a job took out of its sources put into the fonts folder (fonts.add_from_jobs).
    // Never fails a job and warns of nothing: it only keeps fonts for later.
    void keep_job_fonts(const std::vector<std::string> &files);
    StepEnd plan_step(JobRun &run);
    StepEnd merge_output(JobRun &run, const std::string &folder);
    // a video's real frame times, read once in a job (its index kept in the job's work folder); null when they
    // cannot be read, which is said
    const subtitles::FrameTable *job_frame_table(JobRun &run, const std::string &video);
    EventJobPlan plan_event(const JobRun &run, const std::string &step) const;
};

} // namespace vsg

#endif
