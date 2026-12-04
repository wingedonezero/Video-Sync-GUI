// The final audit of a merge: once the output is in its place it is read
// back and held against what the job planned (src/audit). It changes
// nothing and never ends a job: what it finds is in the job's log, and in
// the job's result as issues.
//
// Here is only what the audit is handed: the job's record laid out for it,
// the tools run for it, its lines sent to the log. A port of the Python
// app's pipeline_components/result_auditor.py (and of what
// postprocess/final_auditor.py reads of the Context).

#include <format>

#include "audit/audit.h"
#include "base/log.h"
#include "engine/engine.h"
#include "engine/job_run.h"
#include "media/run_tool.h"

namespace vsg {

audit::Outcome Engine::audit_step(JobRun &run) {
    log_line({LogLevel::Info, Msg::None, {}, "--- Post-Merge: Running Final Audit ---", false});

    audit::Job job;
    job.items = run.items;
    for (const jobs::Source &source : run.job->sources) job.sources.emplace_back(source.name, source.path);
    job.source_delays = run.analysis.delays;
    job.global_shift = run.analysis.global_shift;
    job.subtitle_delays_ms = run.subtitle_delays_ms;
    job.attachments = run.attachments;
    job.audio_results = run.audio_results;
    job.flac_conversion_failures = run.flac_conversion_failures;
    job.flac_conversion_skips = run.flac_conversion_skips;
    for (const StepOutcome::Drift &drift : run.analysis.drift)
        (drift.kind == "PAL" ? job.pal_drift : job.linear_drift).push_back({drift.source + "_", drift.rate});
    job.stepping_flags = run.analysis.stepping_flags;
    job.stepping_detected_separated = run.analysis.stepping_detected_separated;
    job.frame_grid_notes = run.frame_grid_notes;
    for (const std::string &key : run.frame_audit_order) job.frame_audits.emplace_back(key, run.frame_audits.at(key));
    for (const std::string &key : run.bitmap_audit_order) job.bitmap_moves.emplace_back(key, run.bitmap_audits.at(key));
    for (const std::string &key : run.duration_audit_order)
        job.duration_audits.emplace_back(key, run.duration_audits.at(key));

    audit::Tools tools;
    tools.run = [this](const std::string &tool, const std::vector<std::string> &args) -> std::optional<std::string> {
        std::vector<std::string> argv{tool == "mkvmerge" ? extract_tools().mkvmerge : tool_path(tool, true)};
        argv.insert(argv.end(), args.begin(), args.end());
        auto printed = media::run_tool(argv, tool_log_options(), &cancel_);
        if (!printed) return std::nullopt;
        return std::move(*printed);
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
