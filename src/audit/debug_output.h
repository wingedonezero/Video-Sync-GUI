// Where a job's debug outputs go, and the per-event report of an image
// subtitle track that was moved in the app.
//
// A job that has a debug setting on writes under <its folder>/debug:
//
//   debug/ocr_debug/            the OCR debug folders (a batch: one folder per job under it)
//   debug/frame_audit/          the frame audit's report of every moved text track
//   debug/sliding_verify/       the frame matcher's report of every source it matched
//   debug/bitmap_timing/        the per-event report of every moved image track
//
// Port of the Python app's reporting/debug_paths.py (DebugPathResolver) and
// of _write_bitmap_timing_detail in orchestrator/steps/subtitles_step.py.
// Plain names in, names and text out: making the folders and writing the
// files is the job's.

#ifndef VSG_AUDIT_DEBUG_OUTPUT_H
#define VSG_AUDIT_DEBUG_OUTPUT_H

#include <string>
#include <string_view>

#include "audit/audit.h"

namespace vsg::audit {

// A file's name without its ending, made fit for a folder's name: every
// character that is no letter, number, '.', '_', '-' or space becomes '_',
// and '_' at either end is taken off.
std::string debug_job_name(std::string_view source1_path);

// Which debug outputs a job writes (the settings that ask for them).
struct DebugWanted {
    bool ocr = false;            // ocr.debug_output
    bool frame_audit = false;    // video_verified.frame_audit
    bool sliding_verify = false; // video_verified.debug_report
    bool bitmap_timing = false;  // subtitle.bitmap_timing_debug_report
};

// The folder of each debug output; empty for one that is not wanted.
struct DebugFolders {
    std::string root; // <the job's folder>/debug
    std::string ocr, frame_audit, sliding_verify, bitmap_timing;
};
DebugFolders debug_folders(const std::string &job_folder, std::string_view source1_path, bool is_batch,
                           const DebugWanted &wanted);

// The per-event report of a moved image track: what it was moved by, the
// counts, and for every start and end the frame it was meant for and the
// frame it is on. `key` is the name the move goes by ("Source 2_t5").
std::string bitmap_move_report(const BitmapMove &move);
// The report's file name: "<job>_<key without its spaces, slashes made '_'>_bitmap_timing.txt"
// ("10_Source2_t5_bitmap_timing.txt"), `job` being Source 1's file name without its ending, as the frame
// audit's and the frame matcher's reports are named. The Python app leaves the job out
// ("Source_2_t5_bitmap_timing.txt"), so in a batch every job writes over the one before and only the last
// job's reports are left (fixed here, 2026-12-05).
std::string bitmap_move_report_name(std::string_view job, std::string_view key);

} // namespace vsg::audit

#endif
