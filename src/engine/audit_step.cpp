// The final audit of a merge: once the output is in its place it is read
// back and held against what the job planned (src/audit). It changes
// nothing and never ends a job: what it finds is in the job's log, and in
// the job's result as issues.
//
// Here is only what the audit is handed: the job's record laid out for it,
// the tools run for it, its lines sent to the log. A port of the Python
// app's pipeline_components/result_auditor.py (and of what
// postprocess/final_auditor.py reads of the Context).

#include <array>
#include <format>
#include <fstream>
#include <iterator>

#include "audit/audit.h"
#include "base/log.h"
#include "engine/engine.h"
#include "engine/job_run.h"
#include "media/run_tool.h"
#include "media/stream_tool.h"
#include "media/subtitle_draw.h"

namespace vsg {

audit::Outcome Engine::audit_step(JobRun &run) {
    log_line({LogLevel::Info, Msg::None, {}, "--- Post-Merge: Running Final Audit ---", false});

    audit::Job job;
    job.items = run.items;
    for (const jobs::Source &source : run.job->sources) job.sources.emplace_back(source.name, source.path);
    job.temp = run.temp;
    job.sync_mode = settings_.get_text("analysis.sync_mode");
    job.trim_audio_to_video_duration = settings_.get_bool("mux.trim_audio_to_video_duration");
    job.verify_passthrough_frames = settings_.get_bool("mux.verify_passthrough_frames");
    job.rename_chapters = settings_.get_bool("chapters.rename_chapters");
    job.verify_track_content = settings_.get_bool("mux.verify_track_content");
    job.mkvmerge_removes_dialnorm = settings_.get_bool("mux.apply_dialog_norm_gain");
    job.source_delays = run.analysis.delays;
    job.global_shift = run.analysis.global_shift;
    job.subtitle_delays_ms = run.subtitle_delays_ms;
    job.attachments = run.attachments;
    job.same_fonts = run.same_fonts;
    job.audio_results = run.audio_results;
    job.flac_conversion_failures = run.flac_conversion_failures;
    job.flac_conversion_skips = run.flac_conversion_skips;
    job.passthrough_cut_failures = run.passthrough_cut_failures;
    job.passthrough_warnings = run.passthrough_warnings;
    job.correlation_track_ids = run.analysis.correlation_track_ids;
    job.container_delays = run.container_delays;
    for (const StepOutcome::Drift &drift : run.analysis.drift)
        (drift.kind == "PAL" ? job.pal_drift : job.linear_drift).push_back({drift.source + "_", drift.rate});
    job.stepping_flags = run.analysis.stepping_flags;
    for (const auto &[source, edl] : run.stepping_corrections) job.stepping_corrections.push_back(source);
    job.stepping_source_count = static_cast<int64_t>(run.analysis.stepping_sources.size());
    // the places of every verified correction, as the stepping check reads them (run.py's audit_metadata)
    for (const auto &[key, points] : run.stepping_places) {
        std::vector<audit::SteppingBoundary> places;
        for (const stepping::SplicePoint &point : points) {
            audit::SteppingBoundary b;
            b.target_time_s = point.src2_time_s;
            b.delay_change_ms = point.correction_ms;
            b.no_silence_found = !point.silence_zone;
            if (point.silence_zone) {
                b.zone_start = point.silence_zone->start_s;
                b.zone_end = point.silence_zone->end_s;
                b.avg_db = point.silence_zone->avg_db;
            }
            b.score = point.boundary.score;
            b.overlaps_speech = point.boundary.overlaps_speech;
            b.near_transient = point.boundary.near_transient;
            if (const auto &mt = point.multitrack_residual)
                b.residual = audit::SteppingBoundary::Residual{mt->loudest_track,        mt->loudest_db,
                                                               mt->best_alternative_t_s, mt->best_alternative_worst_db,
                                                               mt->shift_ms_would_be,    mt->improvement_db_would_be};
            // the seam's edges on the output's time line
            b.output_seam_t_before_s = point.src2_time_s + point.delay_before_ms / 1000.0;
            b.output_seam_t_after_s = point.src2_time_s + point.delay_after_ms / 1000.0;
            if (const auto &fr = point.frame_refinement) {
                audit::SteppingBoundary::FrameRefinement r;
                r.mode = fr->mode;
                r.reason = fr->reason;
                r.before_score = fr->before_anchor_score;
                r.after_score = fr->after_anchor_score;
                r.audio_expected_jump_frames = fr->audio_expected_jump_frames;
                r.measured_jump_frames = fr->measured_jump_frames;
                r.first_after_frame = fr->first_after_frame;
                r.audio_src2_time_s = fr->audio_src2_time_s;
                r.video_src2_time_s = fr->video_src2_time_s;
                r.frame_drift_ms = fr->frame_drift_ms;
                r.target_fps = fr->target_fps;
                b.frame_refinement = std::move(r);
            }
            places.push_back(std::move(b));
        }
        job.stepping_audit.emplace_back(key, std::move(places));
    }
    job.stepping_detected_separated = run.analysis.stepping_detected_separated;
    job.frame_grid_notes = run.frame_grid_notes;
    for (const std::string &key : run.frame_audit_order) job.frame_audits.emplace_back(key, run.frame_audits.at(key));
    for (const std::string &key : run.bitmap_audit_order) job.bitmap_moves.emplace_back(key, run.bitmap_audits.at(key));
    for (const std::string &key : run.duration_audit_order)
        job.duration_audits.emplace_back(key, run.duration_audits.at(key));
    // (a source whose pictures the matcher was not run on at all, MPEG-2 or interlaced, is none of these)
    for (const std::string &key : run.video_verified_order)
        if (const JobRun::VideoVerified &found = run.video_verified.at(key); found.match)
            job.video_verified.push_back({key, found.match->match, found.match->cross_check});
    job.chapters_xml = run.chapters_xml;
    // (whose chapters: only said when the set-up asked for other than Source 1's)
    if (const JobRun::ChapterOutcome &asked = run.chapter_outcome; asked.requested != "Source 1")
        job.chapter_source = audit::ChapterSource{asked.requested, asked.actual, asked.reason, asked.pinned_from};

    audit::Tools tools;
    tools.cancel = &cancel_;
    tools.run = [this](const std::string &tool, const std::vector<std::string> &args) -> std::optional<std::string> {
        std::vector<std::string> argv{tool == "mkvmerge"     ? extract_tools().mkvmerge
                                      : tool == "mkvextract" ? extract_tools().mkvextract
                                                             : tool_path(tool, true)};
        argv.insert(argv.end(), args.begin(), args.end());
        auto printed = media::run_tool(argv, tool_log_options(), &cancel_);
        if (!printed) return std::nullopt;
        return std::move(*printed);
    };
    tools.stream = [this](const std::string &tool, const std::vector<std::string> &args, const std::string &folder,
                          const std::function<void(std::span<const uint8_t>)> &on_bytes) -> std::optional<std::string> {
        std::vector<std::string> argv{tool_path(tool, true)};
        argv.insert(argv.end(), args.begin(), args.end());
        const auto done = media::stream_tool(argv, tool, on_bytes, &cancel_, folder);
        if (!done) return done.error().text;
        return std::nullopt;
    };
    tools.drawn_in = [](const std::string &script_path, const std::string &fonts_folder, int64_t width, int64_t height,
                        const std::vector<std::array<int64_t, 4>> &regions, int64_t rate_num, int64_t rate_den,
                        double duration_s) {
        audit::Tools::Drawn out;
        std::ifstream in(script_path, std::ios::binary);
        const std::string script{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        if (!in || script.empty()) return (out.error = "the written subtitle file cannot be read", out);
        auto drawer = media::SubtitleDrawer::make(static_cast<int>(width), static_cast<int>(height), fonts_folder);
        if (!drawer) return (out.error = drawer.error().text, out);
        if (const auto set = drawer->set_script(script); !set) return (out.error = set.error().text, out);
        std::vector<media::SubtitleDrawer::Region> parts;
        for (const auto &[x0, y0, x1, y1] : regions)
            parts.push_back({static_cast<int>(x0), static_cast<int>(y0), static_cast<int>(x1), static_cast<int>(y1)});
        auto frames = drawer->frames_showing_in(parts, rate_num, rate_den, duration_s);
        if (!frames) return (out.error = frames.error().text, out);
        out.frames = std::move(*frames);
        return out;
    };
    const audit::Log log = [](const audit::Line &line) {
        if (line.kind == audit::Line::Kind::Plain) {
            log_line({LogLevel::Info, Msg::None, {}, line.text, false});
            return;
        }
        log_line({line.error ? LogLevel::Error : LogLevel::Warning,
                  line.kind == audit::Line::Kind::Finding ? Msg::AuditFinding : Msg::AuditRemark,
                  {},
                  line.text,
                  false});
    };
    return audit::final_audit(std::move(job), run.output, tools, log);
}

} // namespace vsg
