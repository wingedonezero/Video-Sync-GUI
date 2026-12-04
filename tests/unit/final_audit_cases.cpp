// `vsg-unit final-audit <cases.json> <work folder>`: runs the final audit's rules
// (src/audit) on the jobs and tool answers of tests/data/audit.json and
// prints what each gave, one JSON value per line. tests/test_audit.py
// compares that with what the Python app's auditors gave.
//
// A case's attached files are made in the work folder for the time of the
// case (the attachments check looks at their sizes).

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <json.hpp>

#include "audit/audit.h"

namespace {

using nlohmann::json;
using namespace vsg;
namespace fs = std::filesystem;

std::string replaced(std::string text, const std::string &what, const std::string &with) {
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + with.size()))
        text.replace(at, what.size(), with);
    return text;
}

mux::PlanItem item_of(const json &d) {
    mux::PlanItem item;
    item.track.source = d["source"];
    item.track.id = d["id"];
    const std::string type = d["type"];
    item.track.type = type == "video"   ? mux::TrackType::Video
                      : type == "audio" ? mux::TrackType::Audio
                                        : mux::TrackType::Subtitles;
    item.track.codec_id = d["codec_id"];
    item.track.lang = d["lang"];
    item.track.name = d["name"];
    item.is_default = d.value("is_default", false);
    item.is_forced_display = d.value("is_forced_display", false);
    item.apply_track_name = d.value("apply_track_name", false);
    item.convert_to_ass = d.value("convert_to_ass", false);
    if (d.contains("sync_to") && !d["sync_to"].is_null()) item.sync_to = d["sync_to"].get<std::string>();
    item.is_preserved = d.value("is_preserved", false);
    item.flac_converted = d.value("flac_converted", false);
    item.delay_baked = d.value("delay_baked", false);
    if (d.contains("mux_sync_ms") && !d["mux_sync_ms"].is_null()) item.mux_sync = Ms(d["mux_sync_ms"].get<int64_t>());
    item.perform_ocr = d.value("perform_ocr", false);
    item.container_delay_ms = d.value("container_delay_ms", 0.0);
    item.custom_lang = d.value("custom_lang", "");
    item.custom_name = d.value("custom_name", "");
    item.sync_recorded = d.value("sync_recorded", false);
    if (d.contains("clamped_to_zero")) {
        const json &c = d["clamped_to_zero"];
        item.clamped_to_zero =
            mux::PlanItem::ClampedToZero{c["events"], c["delay_ms"], c["min_time_ms"], c["max_time_ms"]};
    }
    return item;
}

audit::Job job_of(const json &j, const std::string &files) {
    audit::Job job;
    for (const json &d : j["items"]) job.items.push_back(item_of(d));
    for (const auto &[name, file] : j["sources"].items()) job.sources.emplace_back(name, file.get<std::string>());
    job.has_delays = !j["delays"].is_null();
    if (job.has_delays) {
        for (const auto &[source, delay] : j["delays"]["source_delays_ms"].items())
            job.source_delays[source] = Ms(delay.get<int64_t>());
        job.global_shift = Ms(j["delays"]["global_shift_ms"].get<int64_t>());
    }
    for (const auto &[source, delay] : j["subtitle_delays_ms"].items()) job.subtitle_delays_ms[source] = delay;
    for (const json &path : j["attachments"]) job.attachments.push_back(replaced(path, "{FILES}", files));
    for (const json &r : j["audio_results"]) {
        audio::TrackOutcome result;
        result.label = r["label"];
        result.route = r["route"];
        result.ok = r["ok"];
        result.channels = r["channels"];
        result.channel_layout = r["channel_layout"];
        result.native_layout = r["native_layout"];
        job.audio_results.push_back(std::move(result));
    }
    job.flac_conversion_failures = j["flac_conversion_failures"];
    job.flac_conversion_skips = j["flac_conversion_skips"];
    for (const json &flag : j["pal_drift"]) job.pal_drift.push_back({flag[0], flag[1]});
    for (const json &flag : j["linear_drift"]) job.linear_drift.push_back({flag[0], flag[1]});
    for (const json &flag : j["stepping_flags"]) job.stepping_flags.push_back({flag[0], flag[1]});
    job.stepping_detected_separated = j["stepping_detected_separated"];
    for (const json &n : j["frame_grid_notes"])
        job.frame_grid_notes.push_back({n["warning"], n["message"], n["label"]});
    for (const json &entry : j["frame_audits"]) {
        const json &r = entry[1];
        subtitles::FrameAudit audit;
        audit.start_early = r["start_early"], audit.start_late = r["start_late"];
        audit.end_early = r["end_early"], audit.end_late = r["end_late"];
        audit.span_changed = r["span_changed"];
        audit.duration_delta_10ms = r["duration_delta_10ms"];
        audit.duration_delta_frame_time = r["duration_delta_frame_time"];
        audit.duration_delta_20ms = r["duration_delta_20ms"];
        audit.duration_delta_large = r["duration_delta_large"];
        audit.ocr_origin = r["ocr_origin"];
        audit.correction_applied = r["correction_applied"];
        audit.corrected_timing_points = r["corrected_timing_points"];
        job.frame_audits.emplace_back(entry[0].get<std::string>(), std::move(audit));
    }
    for (const json &entry : j["bitmap_moves"]) {
        const json &r = entry[1];
        audit::BitmapMove move;
        move.track_label = r["track_label"];
        move.format_tag = r["format_tag"];
        move.delay_source_kind = r["delay_source_kind"];
        move.requested_delay_ms = r["requested_delay_ms"];
        move.applied_delay_ms = r["applied_delay_ms"];
        move.frame_alignment_audit_enabled = r["frame_alignment_audit_enabled"];
        const json &t1 = r["tier1"];
        move.tier1.events_total = t1["events_total"];
        move.tier1.events_dropped_pre_shift = t1["events_dropped_pre_shift"];
        move.tier1.events_clamped_start = t1["events_clamped_start"];
        move.tier1.events_overflow_video = t1["events_overflow_video"];
        move.tier1.events_zero_duration = t1["events_zero_duration"];
        move.tier1.events_negative_duration = t1["events_negative_duration"];
        move.tier1.events_excessive_duration = t1["events_excessive_duration"];
        move.tier1.events_below_min_duration = t1["events_below_min_duration"];
        move.tier1.monotonicity_violations = t1["monotonicity_violations"];
        if (!r["tier2"].is_null()) {
            const json &t2 = r["tier2"];
            subtitles::Tier2FrameAlignment tier2;
            tier2.target_fps = t2["target_fps"];
            tier2.frame_period_ms = t2["frame_period_ms"];
            tier2.frame_shift = t2["frame_shift"];
            tier2.starts_total = t2["starts_total"], tier2.starts_on_target = t2["starts_on_target"];
            tier2.ends_total = t2["ends_total"], tier2.ends_on_target = t2["ends_on_target"];
            tier2.starts_drifted = t2["starts_drifted"], tier2.ends_drifted = t2["ends_drifted"];
            tier2.max_start_drift_ms = t2["max_start_drift_ms"], tier2.max_end_drift_ms = t2["max_end_drift_ms"];
            tier2.grid_label = t2["grid_label"];
            move.tier2 = std::move(tier2);
        }
        job.bitmap_moves.emplace_back(entry[0].get<std::string>(), std::move(move));
    }
    for (const json &entry : j["duration_audits"]) {
        const json &r = entry[1];
        subtitles::DurationAudit audit;
        audit.track_label = r["track_label"];
        if (!r["video_duration_ms"].is_null()) audit.video_duration_ms = r["video_duration_ms"].get<double>();
        audit.events_total = r["events_total"];
        audit.events_overflow = r["events_overflow"];
        audit.events_start_past_video = r["events_start_past_video"];
        audit.max_end_ms = r["max_end_ms"];
        audit.overflow_ms = r["overflow_ms"];
        audit.clamp_applied = r["clamp_applied"];
        audit.events_clamped = r["events_clamped"];
        audit.events_dropped = r["events_dropped"];
        job.duration_audits.emplace_back(entry[0].get<std::string>(), std::move(audit));
    }
    return job;
}

} // namespace

int run_final_audit_cases(const char *path, const char *work) {
    std::ifstream file(path);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 1;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), {}));
    const std::string files = (fs::path(work) / "files").string();
    fs::create_directories(files);
    for (const json &c : data["cases"]) {
        for (const json &made : c["files"])
            std::ofstream(fs::path(files) / made["name"].get<std::string>(), std::ios::binary)
                << std::string(made["size"].get<size_t>(), '\0');
        std::vector<std::string> lines;
        audit::Tools tools;
        tools.run = [&](const std::string &tool, const std::vector<std::string> &args) -> std::optional<std::string> {
            std::string line = "$ " + tool;
            for (const std::string &arg : args) line += " " + arg;
            lines.push_back(std::move(line));
            const auto answer = c["tools"].find(tool + "|" + args.back());
            if (answer == c["tools"].end() || answer->is_null()) return std::nullopt;
            return answer->get<std::string>();
        };
        const audit::Log log = [&lines](const audit::Line &line) { lines.push_back(line.text); };
        const audit::Job job = job_of(c["job"], files);
        const std::string output = c["output"];
        std::vector<audit::Issue> issues;
        json not_built = json::array();
        if (c["check"] == "all") {
            audit::Outcome outcome = audit::final_audit(job, output, tools, log);
            issues = std::move(outcome.issues);
            not_built = outcome.not_built;
        } else {
            const std::optional<std::string> probed =
                c["output_ffprobe"].is_null() ? std::nullopt : std::optional(c["output_ffprobe"].get<std::string>());
            issues =
                audit::run_check(c["check"], job, output, c["output_mkvmerge"].get<std::string>(), probed, tools, log);
        }
        json found = json::array();
        for (const audit::Issue &issue : issues) found.push_back({issue.auditor, issue.severity, issue.message});
        std::puts(json{{"log", lines}, {"issues", found}, {"not_built", not_built}}.dump().c_str());
        for (const json &made : c["files"]) fs::remove(fs::path(files) / made["name"].get<std::string>());
    }
    return 0;
}
