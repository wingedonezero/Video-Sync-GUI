// What a job's steps hand to each other: the engine's own, seen by the files
// of its steps (analyze.cpp: the queue, a job's shell, the analysis;
// merge.cpp: the steps of a merge after it). A port of the Python app's
// Context (vsg_core/orchestrator/steps/context.py), holding what the steps
// built so far write and read.

#ifndef VSG_ENGINE_JOB_RUN_H
#define VSG_ENGINE_JOB_RUN_H

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "analysis/sync_stability.h"
#include "audio/route.h"
#include "audit/audit.h"
#include "audit/debug_output.h"
#include "base/msg.h"
#include "base/types.h"
#include "engine/engine.h"
#include "jobs/layout.h"
#include "media/video_properties.h"
#include "mux/attachments.h"
#include "mux/plan.h"
#include "stepping/types.h"
#include "subtitles/bitmap_audit.h"
#include "subtitles/duration_audit.h"
#include "subtitles/frame_audit.h"
#include "subtitles/frame_grid.h"
#include "subtitles/picture_map_move.h"

namespace vsg {

// What the analysis step leaves: every source's delay, or why there is none.
struct Engine::StepOutcome {
    Status status = Status::Ok;
    std::string error; // the reason, as the Python app's exception words it
    Msg code = Msg::JobFailed;
    std::map<std::string, Ms> delays;
    std::map<std::string, double> raw_delays;
    // Source 1's measured audio track against its pictures, as its container says (a stepped source's edit
    // list is on that audio's time line)
    Ms source1_audio_delay{0};
    Ms global_shift{0};
    double raw_global_shift_ms = 0;
    std::vector<std::string> stepping_sources, stepping_detected_disabled, stepping_detected_separated;
    std::vector<analysis::SyncStability> stability; // of every source measured by its audio whose check ran
    // a source whose delay drifts and whose audio is merged (not corrected: the audio step says so)
    struct Drift {
        std::string kind; // "PAL" or "Linear"
        std::string source;
        double rate = 0; // ms of delay gained per second
    };
    std::vector<Drift> drift;
    // a source whose delays come in steps and that the job marks for correction ("<source>_<track id>";
    // subs_only: none of its audio is merged), for the final audit
    std::vector<audit::SteppingFlag> stepping_flags;
    // The same sources with what the correction needs of each (the Python job's segment_flags): the track
    // the delays were measured on, the groups that passed the checks, and the file the analysis was kept in.
    struct SteppingPlan {
        std::string source;
        int64_t track_id = 0;
        bool subs_only = false;
        std::vector<int64_t> valid_clusters;
        std::string data_path; // empty: it could not be written
    };
    std::vector<SteppingPlan> stepping_plans;
    // the track of each other source its delay was measured on (mkvmerge's track id)
    std::map<std::string, int64_t> correlation_track_ids;
    // Source 1's audio track the delays were measured against (counted among its audio tracks): the one picked in
    // its set-up, else the first of the analysis language. Stepping correction finds and checks against it too.
    std::optional<int64_t> source1_ref_index;
};

// How a step of a merge ended. A failure is either the step's own (a tool
// that failed, a file that could not be copied) or the check after it
// (what the step left is not what the next one needs).
struct Engine::StepEnd {
    Status status = Status::Ok;
    bool check = false; // the failure is the check's, not the step's
    Msg code = Msg::JobFailed;
    std::string error;
};

// A merge job as it goes from step to step.
struct Engine::JobRun {
    const jobs::Job *job = nullptr;
    // the layout: the rows in the user's order (the extraction leaves out a row it does not take), and what
    // else the set-up said
    std::vector<jobs::LayoutItem> layout;
    std::vector<std::string> attachment_sources;
    std::string chapter_source = "Source 1";
    std::string temp; // the job's work folder
    // where the job's debug outputs go (<its folder>/debug/...); each empty unless its setting is on
    audit::DebugFolders debug;
    StepOutcome analysis; // the delays
    // every source's container delays by track id, as the extraction reads them (Source 1's audio relative
    // to its pictures)
    std::map<std::string, std::map<int64_t, Ms>> container_delays;
    std::vector<mux::PlanItem> items; // the tracks of the output, in order
    // a video's real frame times, read once in a job; empty: they could not be read
    std::map<std::string, std::optional<subtitles::FrameTable>> frame_tables;
    // ---- what the audio step leaves ----
    std::vector<audio::TrackOutcome> audio_results; // one for every audio track
    std::vector<std::string> flac_conversions;      // the tracks made FLAC, by their label
    // "label: why", of a track that was to be FLAC and cannot be, of one whose encode failed, of one whose cut
    // was refused; and what is to be known of a track that went through
    std::vector<std::string> flac_conversion_skips, flac_conversion_failures, passthrough_cut_failures,
        passthrough_warnings;
    // ---- what the subtitle step leaves ----
    // the image tracks whose OCR failed (the image track is kept), by their label
    std::vector<std::string> ocr_failures;
    // ---- what stepping correction leaves (correction_step.cpp) ----
    // A stepped source's edit list (the first part's delay, then every place with the delay after it): for its
    // subtitles, and, once a trial track made with it matched Source 1, for its audio.
    std::map<std::string, std::vector<stepping::Segment>> stepping_edls, stepping_corrections;
    // the places a verified correction is made at, by "<source>_<track id>" (for the final audit)
    std::map<std::string, std::vector<stepping::SplicePoint>> stepping_places;
    // what about a correction wants a look (the Python job's stepping_quality_issues)
    std::vector<SteppingIssue> stepping_issues;
    // ---- what the subtitle step leaves ----
    // Source 1's video as it was looked at (its length, its frame rate), once in a job
    std::optional<media::VideoProperties> source1_properties;
    // Source 1's timeline was looked at, and what it showed (for the final audit)
    bool frame_grid_checked = false;
    std::vector<subtitles::FrameGridNote> frame_grid_notes;
    // every processed track's lines held against the video's end, by "<source>_t<id>" (for the final audit)
    std::map<std::string, subtitles::DurationAudit> duration_audits;
    // The order the entries of the three records for the final audit were first made in (the audit lists
    // them in that order): the duration audits, the frame audits, the moves of image tracks.
    std::vector<std::string> duration_audit_order, frame_audit_order, bitmap_audit_order;
    static void first_seen(std::vector<std::string> &order, const std::string &key) {
        if (std::find(order.begin(), order.end(), key) == order.end()) order.push_back(key);
    }
    // ---- video-verified sync ----
    // Source 1's constant-rate formula, when it has one (kept here: a grid handed on must outlive the step)
    std::optional<subtitles::FrameClock> source1_clock;
    // a source's delay for its subtitles, measured on the pictures (or the audio's again, where the pictures
    // could not be matched): what its subtitle rows are moved by, and what mkvmerge is told for them
    struct VideoVerified {
        double original_delay_ms = 0;  // the audio's
        double corrected_delay_ms = 0; // the pictures'
        subtitles::MatchDetails details;
        bool fallback = false;                   // not matched: the audio's delay stands
        std::optional<Engine::VideoMatch> match; // the whole measurement, where one was made (for the final audit)
    };
    std::map<std::string, VideoVerified> video_verified;
    std::vector<std::string> video_verified_order; // the sources in the order they were first measured in
    // what a measurement on the pictures says of a source: its delay for the subtitles, the match's details
    // (original_ms: the audio's delay the measurement started from)
    static VideoVerified verified_of(Engine::VideoMatch match, double original_ms);
    std::map<std::string, double> subtitle_delays_ms;
    // a source whose pictures were mapped onto an interlaced or telecined Source 1 (video_verified.picture_map):
    // its text tracks' times are looked up in the map, one by one
    std::map<std::string, subtitles::PictureTimes> picture_maps;
    // what each such map found, a line each, for the report of a track moved by it
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> picture_map_found;
    // every other source's video as it was looked at
    std::map<std::string, media::VideoProperties> video_properties;
    // every moved track's frame audit, by "<Source 1's name>_<source>_t<id>" (for the final audit)
    std::map<std::string, subtitles::FrameAudit> frame_audits;
    // ---- image tracks moved in the app ----
    // what the move of one image track did (the Python app's BitmapAuditResult), by "<source>_t<id>" (for the
    // final audit)
    using BitmapAudit = audit::BitmapMove;
    std::map<std::string, BitmapAudit> bitmap_audits;
    // an OCR'd track's debug folder, by track id (empty: none was written)
    std::map<int64_t, std::string> ocr_debug_dirs;
    // ---- what the chapters step leaves ----
    std::optional<std::string> chapters_xml; // the chapter file for mkvmerge; nothing: the output has no chapters
    // whose chapters were asked for and whose were used (for the job's result and the final audit)
    struct ChapterOutcome {
        std::string requested = "Source 1", actual = "Source 1";
        std::string reason;            // why the ones asked for were not used
        std::optional<Ns> pinned_from; // another source's first chapter was put back at 0, from this time
        bool fallback() const { return requested != actual; }
    };
    ChapterOutcome chapter_outcome;
    // ---- what the steps of the merge itself leave ----
    std::vector<std::string> attachments;  // the files attached to the output (fonts), in order
    std::vector<mux::SameFont> same_fonts; // attached files that say they are the same font and differ
    std::vector<std::string> tokens;       // mkvmerge's options, "--output <file>" first once the merge is run
    std::string output;                    // the output file in its place
};

} // namespace vsg

#endif
