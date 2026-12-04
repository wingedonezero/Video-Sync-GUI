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

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "audio/route.h"
#include "base/types.h"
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

// The job as the audit sees it: the fields of the Python app's Context that
// the checks read. Lists that the Python app keeps as dictionaries are in the
// order their entries were added.
struct Job {
    std::vector<mux::PlanItem> items;                         // the plan, in the user's order
    std::vector<std::pair<std::string, std::string>> sources; // "Source 1" -> its file
    // The analysis' delays (the global shift is in them). No delays at all:
    // the Python job's "ctx.delays is None".
    bool has_delays = true;
    std::map<std::string, Ms> source_delays;
    Ms global_shift{0};
    std::map<std::string, double> subtitle_delays_ms; // per source, where a sync mode measured its own
    std::vector<std::string> attachments;             // the files attached to the output
    // ---- the audio step ----
    std::vector<audio::TrackOutcome> audio_results;
    std::vector<std::string> flac_conversion_failures, flac_conversion_skips;
    // ---- the analysis ----
    std::vector<DriftFlag> pal_drift, linear_drift;
    std::vector<SteppingFlag> stepping_flags;
    std::vector<std::string> stepping_corrections; // the sources with a verified edit list
    std::vector<std::string> stepping_detected_separated;
    // ---- the subtitle step ----
    std::vector<subtitles::FrameGridNote> frame_grid_notes;
    std::vector<std::pair<std::string, subtitles::FrameAudit>> frame_audits;
    std::vector<std::pair<std::string, BitmapMove>> bitmap_moves;
    std::vector<std::pair<std::string, subtitles::DurationAudit>> duration_audits;
};

struct Tools {
    // Runs "mkvmerge" or "ffprobe" with these arguments and gives what it
    // printed; nothing when it failed.
    std::function<std::optional<std::string>(const std::string &tool, const std::vector<std::string> &args)> run;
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
};

// The whole audit of `output`, as FinalAuditor.run goes: the opening lines,
// the output read back, the track count, every check, the closing lines.
Outcome final_audit(Job job, const std::string &output, const Tools &tools, const Log &log);

// One check alone (by its heading), on an output whose answers are at hand:
// what mkvmerge -J printed for it, and what ffprobe printed (nothing: ffprobe
// gave none). The job's items are taken in the order given. For tests.
std::vector<Issue> run_check(const std::string &label, const Job &job, const std::string &output,
                             const std::string &output_mkvmerge, const std::optional<std::string> &output_ffprobe,
                             const Tools &tools, const Log &log);

} // namespace vsg::audit

#endif
