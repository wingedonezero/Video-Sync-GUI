// The final audit: a merged output held against what the job planned.
//
// After mkvmerge has written the output, the file is read back (mkvmerge -J,
// ffprobe's stream list) and a row of checks compares it with the plan and
// with what the steps before recorded: the flags, the order, the names and
// languages of the tracks, the codecs, the video's properties, the audio's
// channels and quality, the attachments, and the records of the audio and
// subtitle steps. Nothing is changed; every finding is a line in the job's
// log and an issue in the job's result.
//
// A port of the Python app's vsg_core/postprocess/final_auditor.py and of the
// auditors under postprocess/auditors/ (base.py, and one file per check). The
// log lines are the Python app's, and so is the order of the checks. A check
// that is not built yet is named by `Outcome::not_built` and logs only its
// heading: the job says so.
//
// The tools come in as a function (the engine runs them and logs the run);
// everything else here is plain data in, lines and issues out.

#ifndef VSG_AUDIT_AUDIT_H
#define VSG_AUDIT_AUDIT_H

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "analysis/frame_match.h"
#include "audio/route.h"
#include "base/types.h"
#include "mux/attachments.h"
#include "mux/plan.h"
#include "subtitles/bitmap_audit.h"
#include "subtitles/duration_audit.h"
#include "subtitles/frame_audit.h"
#include "subtitles/frame_grid.h"

namespace vsg::audit {

// One finding of a check (the Python app's AuditIssue).
struct Issue {
    std::string auditor;  // the check's short name: "TrackFlags", "VideoMetadata", ...
    std::string severity; // "warning" or "error"
    std::string message;  // without the "[WARNING] " in front
};

// A line of the audit's log.
struct Line {
    enum class Kind {
        Plain,   // what a check says as it goes
        Finding, // an issue's line ("[WARNING] ..." / "[ERROR] ...")
        Remark,  // a "[WARNING] ..." or "[ERROR] ..." line that is not counted as an issue
    };
    Kind kind = Kind::Plain;
    bool error = false; // of a Finding or Remark: "[ERROR]"
    std::string text;
};

// What moving one image subtitle track in the app did (the Python app's
// BitmapAuditResult): kept by the subtitle step, rendered here.
struct BitmapMove {
    std::string track_label;
    std::string format_tag;        // "PGS" or "VobSub"
    std::string delay_source_kind; // "zero", "correlation", "vv-frame", "vv-correlation-fallback"
    double requested_delay_ms = 0;
    int64_t applied_delay_ms = 0;
    std::optional<double> target_fps;
    subtitles::Tier1Sanity tier1;
    std::optional<subtitles::Tier2FrameAlignment> tier2;
    bool frame_alignment_audit_enabled = false;
};

// A source whose delay drifts (the analysis flagged it; nothing corrects it).
struct DriftFlag {
    std::string key; // "<source>_<track id>": the source is what stands before the first "_"
    double rate = 0; // ms of delay gained per second
};

// A source whose delays come in steps, as the analysis flagged it for
// correction.
struct SteppingFlag {
    std::string key;        // "<source>_<track id>"
    bool subs_only = false; // none of its audio is merged: only its subtitles would be corrected
};

// Whose chapters were asked for when it was not Source 1's, and what came of it.
struct ChapterSource {
    std::string requested, actual; // "None", or a source's name
    std::string reason;            // why the ones asked for were not used
    std::optional<Ns> pinned_from; // another source's first chapter was put back at 0, from this time
};

// A source whose pictures were matched against Source 1's (or were to be):
// the measurement, and the second backend's word on it when one was asked.
struct VideoVerified {
    std::string source;
    analysis::FrameMatchResult match;
    std::optional<analysis::CrossCheck> cross_check;
};

// One place a stepped source was cut at, as the correction recorded it (the
// Python job's audit_metadata entry of a boundary).
struct SteppingBoundary {
    double target_time_s = 0;   // the cut, on the source's own time line
    double delay_change_ms = 0; // above 0: silence put in; below 0: audio taken out
    bool no_silence_found = false;
    double zone_start = 0, zone_end = 0, avg_db = 0; // the silence the cut was put in (0 without one)
    double score = 0;                                // the silence's length in ms
    bool overlaps_speech = false, near_transient = false, video_snap_skipped = false;
    // another audio track of the source had sound at the very sample
    struct Residual {
        std::string loudest_track;
        double loudest_db = 0, best_alternative_t_s = 0, best_alternative_worst_db = 0, shift_ms_would_be = 0,
               improvement_db_would_be = 0;
    };
    std::optional<Residual> residual;
    // the seam's two edges in the output (the cut's time with the delay before it, and with the delay after)
    double output_seam_t_before_s = 0, output_seam_t_after_s = 0;
    // what the two videos' pictures said of the place (none: that pass did not run)
    struct FrameRefinement {
        std::string mode, reason;
        double before_score = 0, after_score = 0;
        std::optional<int64_t> audio_expected_jump_frames, measured_jump_frames, first_after_frame;
        double audio_src2_time_s = 0;
        std::optional<double> video_src2_time_s;
        double frame_drift_ms = 0;
        std::optional<double> target_fps;
    };
    std::optional<FrameRefinement> frame_refinement;
};

// What the stepping check found, for the job's result besides the audit's
// own findings (the Python job's stepping_quality_issues).
struct SteppingNote {
    std::string source, issue_type, severity, message;
};

// The job as the audit sees it: the fields of the Python app's Context that
// the checks read. Lists that the Python app keeps as dictionaries are in the
// order their entries were added.
struct Job {
    std::vector<mux::PlanItem> items;                         // the plan, in the user's order
    std::vector<std::pair<std::string, std::string>> sources; // "Source 1" -> its file
    std::string temp; // the job's work folder (two checks take files out of the output into it)
    // ---- settings the checks read ----
    std::string sync_mode = "positive_only"; // "positive_only" or "allow_negative"
    bool trim_audio_to_video_duration = false;
    bool verify_passthrough_frames = false; // the cut tracks taken out of the output again, frame by frame
    bool rename_chapters = false;
    // every track's content read back and held against what went in (the app's own check)
    bool verify_track_content = false;
    bool mkvmerge_removes_dialnorm = false; // mkvmerge was told to take dialogue normalization out of AC-3
    // The analysis' delays (the global shift is in them). No delays at all:
    // the Python job's "ctx.delays is None".
    bool has_delays = true;
    std::map<std::string, Ms> source_delays;
    Ms global_shift{0};
    std::map<std::string, double> subtitle_delays_ms; // per source, where a sync mode measured its own
    std::vector<std::string> attachments;             // the files attached to the output
    // attached font files that say they are the same font and differ (mux/attachments.h): both were kept
    std::vector<mux::SameFont> same_fonts;
    // ---- the audio step ----
    std::vector<audio::TrackOutcome> audio_results;
    std::vector<std::string> flac_conversion_failures, flac_conversion_skips;
    // "label: why", of a track whose cut was refused; and what is to be known of a track that went through
    std::vector<std::string> passthrough_cut_failures, passthrough_warnings;
    // ---- the analysis ----
    // the track of each other source its delay was measured on, and every source's container delays by track
    std::map<std::string, int64_t> correlation_track_ids;
    std::map<std::string, std::map<int64_t, Ms>> container_delays;
    std::vector<DriftFlag> pal_drift, linear_drift;
    std::vector<SteppingFlag> stepping_flags;
    std::vector<std::string> stepping_corrections; // the sources with a verified edit list
    // the places of every verified correction, by the flag's key; and how many sources the analysis took for
    // stepped with the correction on
    std::vector<std::pair<std::string, std::vector<SteppingBoundary>>> stepping_audit;
    int64_t stepping_source_count = 0;
    std::vector<std::string> stepping_detected_separated;
    // ---- the subtitle step ----
    std::vector<subtitles::FrameGridNote> frame_grid_notes;
    std::vector<std::pair<std::string, subtitles::FrameAudit>> frame_audits;
    std::vector<std::pair<std::string, BitmapMove>> bitmap_moves;
    std::vector<std::pair<std::string, subtitles::DurationAudit>> duration_audits;
    std::vector<VideoVerified> video_verified; // in the order the sources were measured
    // ---- the chapters step ----
    std::optional<std::string> chapters_xml;     // the chapter file made for mkvmerge
    std::optional<ChapterSource> chapter_source; // nothing: Source 1's were asked for (the default)
};

struct Tools {
    // Runs "mkvmerge", "mkvextract" or "ffprobe" with these arguments and
    // gives what it printed; nothing when it failed.
    std::function<std::optional<std::string>(const std::string &tool, const std::vector<std::string> &args)> run;
    // Runs "ffmpeg" for its raw output, handed over in pieces as it comes; in
    // `folder` when one is given (for file names without their folder).
    // Nothing when it ran to its end, else what went wrong.
    std::function<std::optional<std::string>(const std::string &tool, const std::vector<std::string> &args,
                                             const std::string &folder,
                                             const std::function<void(std::span<const uint8_t>)> &on_bytes)>
        stream;
    // The frames at which a subtitle script, drawn at this size, shows something one can see in any of
    // these parts of the picture (left, top, one past the right, one past the bottom): the subtitle
    // renderer asked line by line, no frame drawn (media/subtitle_draw.h: frames_showing_in). Not set:
    // the black-bar check draws every frame with ffmpeg, as the Python app does.
    struct Drawn {
        std::vector<int64_t> frames;
        std::string error; // not empty: it could not be done, and why
    };
    std::function<Drawn(const std::string &script_path, const std::string &fonts_folder, int64_t width, int64_t height,
                        const std::vector<std::array<int64_t, 4>> &regions, int64_t rate_num, int64_t rate_den,
                        double duration_s)>
        drawn_in;
    // The job's Stop: a check that reads whole files ends its reading when it is set. Not set: never stopped.
    const std::atomic<bool> *cancel = nullptr;
};

using Log = std::function<void(const Line &)>;

// The checks in the order they run: the heading each is logged under ("Track
// Flags (Default/Forced)", ...), and whether it is built.
struct CheckInfo {
    std::string label;
    bool built = false;
    bool needs_ffprobe = false; // passed over when ffprobe's answer for the output is not there
};
const std::vector<CheckInfo> &checks();

struct Outcome {
    // The output's track list could be read. When not, nothing was checked.
    bool read = false;
    std::vector<Issue> issues;
    // The checks that would have run and are not built yet, by their heading.
    std::vector<std::string> not_built;
    std::vector<SteppingNote> stepping_notes; // what the stepping check found, for the job's result
    // The output's tracks the content check found DIFFERENT from what went in (not a file it could not read).
    int64_t damaged_tracks = 0;
};

// The whole audit of `output`, as FinalAuditor.run goes: the opening lines,
// the output read back, the track count, every check, the closing lines.
Outcome final_audit(Job job, const std::string &output, const Tools &tools, const Log &log);

// One check alone (by its heading), on an output whose answers are at hand:
// what mkvmerge -J printed for it, and what ffprobe printed (nothing: ffprobe
// gave none). The job's items are taken in the order given. For tests.
std::vector<Issue> run_check(const std::string &label, const Job &job, const std::string &output,
                             const std::string &output_mkvmerge, const std::optional<std::string> &output_ffprobe,
                             const Tools &tools, const Log &log, std::vector<SteppingNote> *stepping_notes = nullptr);

} // namespace vsg::audit

#endif
