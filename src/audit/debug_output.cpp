#include "audit/debug_output.h"

#include <format>

#include "base/pytext.h"

namespace vsg::audit {

std::string debug_job_name(std::string_view source1_path) {
    std::u32string safe;
    for (const char32_t c : py::code_points(py::path_stem(source1_path)))
        safe += py::is_alnum(c) || c == U'.' || c == U'_' || c == U'-' || c == U' ' ? c : U'_';
    size_t first = 0, last = safe.size();
    while (first < last && safe[first] == U'_') ++first;
    while (last > first && safe[last - 1] == U'_') --last;
    return py::utf8(std::u32string_view(safe).substr(first, last - first));
}

DebugFolders debug_folders(const std::string &job_folder, std::string_view source1_path, bool is_batch,
                           const DebugWanted &wanted) {
    DebugFolders folders;
    folders.root = py::path_join(job_folder, "debug");
    // (a batch's jobs share the folder: each job's OCR debug folders get a folder of their own; the reports of
    // the other three carry the job's name in their own names)
    if (wanted.ocr) {
        folders.ocr = py::path_join(folders.root, "ocr_debug");
        if (is_batch) folders.ocr = py::path_join(folders.ocr, debug_job_name(source1_path));
    }
    if (wanted.frame_audit) folders.frame_audit = py::path_join(folders.root, "frame_audit");
    if (wanted.sliding_verify) folders.sliding_verify = py::path_join(folders.root, "sliding_verify");
    if (wanted.bitmap_timing) folders.bitmap_timing = py::path_join(folders.root, "bitmap_timing");
    return folders;
}

std::string bitmap_move_report_name(std::string_view job, std::string_view key) {
    std::string safe = std::string(job) + "_";
    for (const char c : key)
        if (c != ' ') safe += c;
    for (char &c : safe)
        if (c == ' ' || c == '/') c = '_';
    return safe + "_bitmap_timing.txt";
}

std::string bitmap_move_report(const BitmapMove &move) {
    const subtitles::Tier1Sanity &t1 = move.tier1;
    std::string out;
    const auto line = [&out](const std::string &text) { out += text + "\n"; };
    line("# Bitmap timing detail — " + move.track_label);
    line("# format        : " + move.format_tag);
    line("# delay source  : " + move.delay_source_kind);
    line(
        std::format("# requested     : {:+.3f} ms (applied {:+d} ms)", move.requested_delay_ms, move.applied_delay_ms));
    // (a rate of 0 counts as none, as the Python line has it)
    line(move.target_fps && *move.target_fps != 0.0 ? std::format("# target fps    : {:.6f}", *move.target_fps)
                                                    : std::string("# target fps    : (unknown)"));
    line(std::format("# frame_audit   : {}", move.frame_alignment_audit_enabled ? "True" : "False"));
    line("#");
    line("# Tier 1 sanity:");
    line(std::format("#   events_total        : {}", t1.events_total));
    line(std::format("#   dropped_pre_shift   : {}", t1.events_dropped_pre_shift));
    line(std::format("#   clamped_start       : {}", t1.events_clamped_start));
    line(std::format("#   overflow_video      : {}", t1.events_overflow_video));
    line(std::format("#   zero_duration       : {}", t1.events_zero_duration));
    line(std::format("#   negative_duration   : {}", t1.events_negative_duration));
    line(std::format("#   excessive_duration  : {}", t1.events_excessive_duration));
    line(std::format("#   below_min_duration  : {}", t1.events_below_min_duration));
    line(std::format("#   monotonicity_viol.  : {}", t1.monotonicity_violations));
    line("#");
    if (!move.tier2) {
        line("# Tier 2 skipped (no target fps available)");
        return out;
    }
    const subtitles::Tier2FrameAlignment &t2 = *move.tier2;
    line("# Tier 2 frame audit (read-only):");
    line(std::format("#   target_fps          : {:.6f}", t2.target_fps));
    line(std::format("#   frame_period_ms     : {:.6f}", t2.frame_period_ms));
    line(std::format("#   frame_shift (frames): {:+d}", t2.frame_shift));
    line(std::format("#   starts_on_target    : {}/{}", t2.starts_on_target, t2.starts_total));
    line(std::format("#   ends_on_target      : {}/{}", t2.ends_on_target, t2.ends_total));
    line(std::format("#   starts_drifted      : {} (max would-be nudge ±{} ms)", t2.starts_drifted,
                     t2.max_start_drift_ms));
    line(std::format("#   ends_drifted        : {} (max would-be nudge ±{} ms)", t2.ends_drifted, t2.max_end_drift_ms));
    line("#");
    line("# ev   role   source_ms      shifted_ms     F_src  F_tgt  F_act   would_nudge_ms  on_target");
    for (const subtitles::EndpointAudit &at : t2.endpoints)
        line(std::format("{:>5} {:>5}  {:>12.3f}   {:>12.3f}   {:>5}  {:>5}  {:>5}   {:>+13d}        {}",
                         at.event_index, at.role, at.source_ms, at.shifted_ms, at.source_frame, at.target_frame,
                         at.actual_frame, at.would_be_correction_ms, at.on_target ? "yes" : "no"));
    return out;
}

} // namespace vsg::audit
