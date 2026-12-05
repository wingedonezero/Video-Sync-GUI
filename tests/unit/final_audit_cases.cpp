// `vsg-unit final-audit <cases.json> <work folder>`: runs the final audit's rules
// (src/audit) on the jobs and tool answers of tests/data/audit.json and
// prints what each gave, one JSON value per line. tests/test_audit.py
// compares that with what the Python app's auditors gave.
//
// A case's files (attached fonts, subtitle files, a chapter file, cut audio)
// are made in the work folder for the time of the case, and a tool that
// writes files or streams bytes is stood in for with what the case holds for
// it. The work folder's name is written "{FILES}" in what is printed.

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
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

mux::PlanItem item_of(const json &d, const std::string &files) {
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
    item.is_corrected = d.value("is_corrected", false);
    if (d.contains("mux_sync_ms") && !d["mux_sync_ms"].is_null()) item.mux_sync = Ms(d["mux_sync_ms"].get<int64_t>());
    item.perform_ocr = d.value("perform_ocr", false);
    item.container_delay_ms = d.value("container_delay_ms", 0.0);
    item.custom_lang = d.value("custom_lang", "");
    item.custom_name = d.value("custom_name", "");
    item.sync_recorded = d.value("sync_recorded", false);
    if (d.contains("extracted_path") && !d["extracted_path"].is_null())
        item.extracted_path = replaced(d["extracted_path"], "{FILES}", files);
    item.rescale = d.value("rescale", false);
    item.size_multiplier = d.value("size_multiplier", 1.0);
    item.is_generated = d.value("is_generated", false);
    if (d.contains("source_track_id") && !d["source_track_id"].is_null())
        item.source_track_id = d["source_track_id"].get<int64_t>();
    if (d.contains("filter_config") && !d["filter_config"].is_null()) item.filter_config = d["filter_config"].dump();
    if (d.contains("rescale_picture"))
        item.rescale_picture = std::array<double, 4>{d["rescale_picture"][0], d["rescale_picture"][1],
                                                     d["rescale_picture"][2], d["rescale_picture"][3]};
    if (d.contains("pixel_verification"))
        for (const auto &[name, count] : d["pixel_verification"].items())
            item.pixel_verification.emplace_back(name, count);
    if (d.contains("clamped_to_zero")) {
        const json &c = d["clamped_to_zero"];
        item.clamped_to_zero =
            mux::PlanItem::ClampedToZero{c["events"], c["delay_ms"], c["min_time_ms"], c["max_time_ms"]};
    }
    return item;
}

// A frame match as the Python app's details hold it.
audit::VideoVerified verified_of(const std::string &source, const json &d) {
    audit::VideoVerified out;
    out.source = source;
    analysis::FrameMatchResult &m = out.match;
    m.reason = d.value("reason", "");
    m.backend = d.value("backend", "");
    m.backend_display_name = d.value("backend_display_name", "");
    m.error = d.value("error", "");
    m.audio_correlation_ms = d.value("audio_correlation_ms", 0.0);
    m.video_offset_ms = d.value("video_offset_ms", 0.0);
    m.frame_offset = d.value("frame_offset", int64_t{0});
    m.confidence = d.value("confidence", "");
    m.consensus_count = d.value("consensus_count", int64_t{0});
    m.num_positions = d.value("num_positions", int64_t{0});
    m.mean_score = d.value("mean_score", 0.0);
    m.pts_correction_applied = d.value("pts_correction_applied", false);
    m.src_start_pts_s = d.value("src_start_pts_s", 0.0);
    m.tgt_start_pts_s = d.value("tgt_start_pts_s", 0.0);
    m.pts_delta_s = d.value("pts_delta_s", 0.0);
    m.pts_delta_frames = d.value("pts_delta_frames", int64_t{0});
    const auto probe = [&d](const char *ok, const char *slots, const char *gap) {
        analysis::TimelineProbe found;
        if (d.contains(ok) && !d[ok].is_null()) found.ok = d[ok].get<bool>();
        found.missing_slots = d.value(slots, int64_t{0});
        if (d.contains(gap) && !d[gap].is_null()) found.first_divergence_time_s = d[gap].get<double>();
        return found;
    };
    m.timeline_src = probe("timeline_src_ok", "timeline_src_missing_slots", "timeline_src_first_gap_s");
    m.timeline_tgt = probe("timeline_tgt_ok", "timeline_tgt_missing_slots", "timeline_tgt_first_gap_s");
    m.timeline_correction_applied = d.value("timeline_correction_applied", false);
    m.timeline_correction_frames = d.value("timeline_correction_frames", int64_t{0});
    m.timeline_divergence_inconsistent = d.value("timeline_divergence_inconsistent", false);
    m.index_consensus_frames = d.value("index_consensus_frames", int64_t{0});
    m.positions_pts_based = d.value("positions_pts_based", int64_t{0});
    if (d.contains("cross_check")) {
        const json &c = d["cross_check"];
        analysis::CrossCheck cross;
        cross.backend = c["backend"];
        cross.offset_ms = c["offset_ms"].is_null() ? std::nan("") : c["offset_ms"].get<double>();
        cross.agreed = c["agreed"];
        cross.failed = c["failed"];
        cross.failed_reason = c["failed_reason"];
        cross.diff_frames = c["diff_frames"].is_null() ? std::nan("") : c["diff_frames"].get<double>();
        cross.tolerance_frames = c["tolerance_frames"];
        out.cross_check = std::move(cross);
    }
    return out;
}

audit::Job job_of(const json &j, const std::string &files) {
    audit::Job job;
    for (const json &d : j["items"]) job.items.push_back(item_of(d, files));
    job.temp = replaced(j["temp"], "{FILES}", files);
    job.sync_mode = j["sync_mode"];
    job.trim_audio_to_video_duration = j["trim_audio_to_video_duration"];
    job.verify_passthrough_frames = j["verify_passthrough_frames"];
    job.rename_chapters = j["rename_chapters"];
    job.passthrough_cut_failures = j["passthrough_cut_failures"];
    job.passthrough_warnings = j["passthrough_warnings"];
    for (const auto &[source, id] : j["correlation_track_ids"].items()) job.correlation_track_ids[source] = id;
    for (const auto &[source, by_track] : j["container_delays"].items())
        for (const auto &[id, delay] : by_track.items())
            job.container_delays[source][std::stoll(id)] = Ms(delay.get<int64_t>());
    if (!j["chapters_xml"].is_null()) job.chapters_xml = replaced(j["chapters_xml"], "{FILES}", files);
    if (!j["chapter_source"].is_null()) {
        const json &asked = j["chapter_source"];
        audit::ChapterSource source{asked["requested"], asked["actual"], asked["reason"], std::nullopt};
        if (!asked["pinned_from_ns"].is_null()) source.pinned_from = Ns(asked["pinned_from_ns"].get<int64_t>());
        job.chapter_source = std::move(source);
    }
    for (const json &entry : j["video_verified"]) job.video_verified.push_back(verified_of(entry[0], entry[1]));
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
        result.samples_trimmed_end = r.value("samples_trimmed_end", int64_t{0});
        if (r.contains("cut") && !r["cut"].is_null()) {
            const json &c = r["cut"];
            audio::PassthroughCut cut;
            cut.kind = *audio::kind_from_name(c["kind"].get<std::string>());
            cut.sync = Ms(c["sync_ms"].get<int64_t>());
            if (!c["output"].is_null()) cut.output = replaced(c["output"], "{FILES}", files);
            if (!c["end_overrun_ns"].is_null()) cut.end_overrun = Ns(c["end_overrun_ns"].get<int64_t>());
            result.cut = std::move(cut);
        }
        job.audio_results.push_back(std::move(result));
    }
    job.flac_conversion_failures = j["flac_conversion_failures"];
    job.flac_conversion_skips = j["flac_conversion_skips"];
    for (const json &flag : j["pal_drift"]) job.pal_drift.push_back({flag[0], flag[1]});
    for (const json &flag : j["linear_drift"]) job.linear_drift.push_back({flag[0], flag[1]});
    for (const json &flag : j["stepping_flags"]) job.stepping_flags.push_back({flag[0], flag[1]});
    job.stepping_detected_separated = j["stepping_detected_separated"];
    job.stepping_corrections = j["stepping_corrections"];
    job.stepping_source_count = j["stepping_source_count"];
    for (const json &entry : j["stepping_audit"]) {
        std::vector<audit::SteppingBoundary> places;
        for (const json &d : entry[1]) {
            audit::SteppingBoundary b;
            b.target_time_s = d["target_time_s"];
            b.delay_change_ms = d["delay_change_ms"];
            b.no_silence_found = d["no_silence_found"];
            b.zone_start = d["zone_start"];
            b.zone_end = d["zone_end"];
            b.avg_db = d["avg_db"];
            b.score = d["score"];
            b.overlaps_speech = d["overlaps_speech"];
            b.near_transient = d["near_transient"];
            b.video_snap_skipped = d["video_snap_skipped"];
            b.output_seam_t_before_s = d["output_seam_t_before_s"];
            b.output_seam_t_after_s = d["output_seam_t_after_s"];
            if (const json &mt = d["multitrack_residual"]; !mt.is_null())
                b.residual =
                    audit::SteppingBoundary::Residual{mt["loudest_track"],        mt["loudest_db"],
                                                      mt["best_alternative_t_s"], mt["best_alternative_worst_db"],
                                                      mt["shift_ms_would_be"],    mt["improvement_db_would_be"]};
            if (const json &fr = d["frame_refinement"]; !fr.is_null()) {
                audit::SteppingBoundary::FrameRefinement r;
                const auto whole = [&fr](const char *key) -> std::optional<int64_t> {
                    return fr[key].is_null() ? std::nullopt : std::optional(fr[key].get<int64_t>());
                };
                const auto number = [&fr](const char *key) -> std::optional<double> {
                    return fr[key].is_null() ? std::nullopt : std::optional(fr[key].get<double>());
                };
                r.mode = fr["mode"];
                r.reason = fr["reason"];
                r.before_score = fr["before_score"];
                r.after_score = fr["after_score"];
                r.audio_expected_jump_frames = whole("audio_expected_jump_frames");
                r.measured_jump_frames = whole("measured_jump_frames");
                r.first_after_frame = whole("first_after_frame");
                r.audio_src2_time_s = fr["audio_src2_time_s"];
                r.video_src2_time_s = number("video_src2_time_s");
                r.frame_drift_ms = fr["frame_drift_ms"];
                r.target_fps = number("target_fps");
                b.frame_refinement = std::move(r);
            }
            places.push_back(std::move(b));
        }
        job.stepping_audit.emplace_back(entry[0].get<std::string>(), std::move(places));
    }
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

// What a tool run is looked up by among a case's answers.
std::string tool_key(const std::string &tool, const std::vector<std::string> &args) {
    const auto after = [&args](std::string_view option) -> std::string {
        for (size_t i = 0; i + 1 < args.size(); ++i)
            if (args[i] == option) return args[i + 1];
        return {};
    };
    if (tool == "mkvextract") return "mkvextract|" + args[0] + "|" + args[1];
    // (a seam of the output read back: asked once for every seam and track)
    if (tool == "ffmpeg" && after("-f") == "f32le") return "ffmpeg|seam|" + after("-ss") + "|" + after("-map");
    if (tool == "ffmpeg") {
        const std::string input = after("-i");
        return "ffmpeg|" + input.substr(0, input.find(':'));
    }
    if (tool == "ffprobe" && !after("-select_streams").empty())
        return "ffprobe|" + after("-select_streams") + "|" + after("-show_entries") + "|" + args.back();
    return tool + "|" + args.back();
}

// A base64 text as bytes.
std::string from_base64(const std::string &text) {
    std::string out;
    uint32_t held = 0;
    int bits = 0;
    for (const char ch : text) {
        int value = ch >= 'A' && ch <= 'Z'   ? ch - 'A'
                    : ch >= 'a' && ch <= 'z' ? ch - 'a' + 26
                    : ch >= '0' && ch <= '9' ? ch - '0' + 52
                    : ch == '+'              ? 62
                    : ch == '/'              ? 63
                                             : -1;
        if (value < 0) continue;
        held = (held << 6) | static_cast<uint32_t>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((held >> bits) & 0xFF));
        }
    }
    return out;
}

int run_final_audit_cases(const char *path, const char *work) {
    std::ifstream file(path);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 1;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), {}));
    const std::string files = (fs::path(work) / "files").string();
    std::map<std::string, std::string> blobs;
    for (const auto &[name, text] : data["blobs"].items()) blobs[name] = from_base64(text.get<std::string>());
    const auto data_of = [&blobs](const json &what) -> std::string {
        if (what.contains("blob")) return blobs.at(what["blob"].get<std::string>());
        if (what.contains("text")) return what["text"].get<std::string>();
        return std::string(what["size"].get<size_t>(), '\0');
    };
    const auto shown = [&files](const std::string &text) { return replaced(text, files, "{FILES}"); };
    for (const json &c : data["cases"]) {
        fs::remove_all(files);
        fs::create_directories(fs::path(files) / "tmp");
        for (const json &made : c["files"])
            std::ofstream(fs::path(files) / made["name"].get<std::string>(), std::ios::binary) << data_of(made);
        json answers = json::object();
        for (const auto &[key, answer] : c["tools"].items()) answers[replaced(key, "{FILES}", files)] = answer;
        std::vector<std::string> lines;
        const auto said = [&lines](const std::string &tool, const std::vector<std::string> &args) {
            std::string line = "$ " + tool;
            for (const std::string &arg : args) line += " " + arg;
            lines.push_back(std::move(line));
        };
        audit::Tools tools;
        tools.run = [&](const std::string &tool, const std::vector<std::string> &args) -> std::optional<std::string> {
            said(tool, args);
            const auto answer = answers.find(tool_key(tool, args));
            if (answer == answers.end() || answer->is_null()) return std::nullopt;
            if (answer->is_string()) return answer->get<std::string>();
            // a tool that writes files: every "<id>:<path>" of the command whose file name the answer holds
            for (const std::string &arg : args) {
                const size_t colon = arg.find(':');
                if (colon == std::string::npos || colon == 0 || arg.find_first_not_of("0123456789") != colon) continue;
                const fs::path target = arg.substr(colon + 1);
                if (const auto held = (*answer)["files"].find(target.filename().string());
                    held != (*answer)["files"].end())
                    std::ofstream(target, std::ios::binary) << data_of(*held);
            }
            return std::string();
        };
        tools.stream =
            [&](const std::string &tool, const std::vector<std::string> &args, const std::string &,
                const std::function<void(std::span<const uint8_t>)> &on_bytes) -> std::optional<std::string> {
            said(tool, args);
            const auto answer = answers.find(tool_key(tool, args));
            if (answer == answers.end() || answer->is_null())
                return "ffmpeg failed with exit code 1: no answer written for this run";
            if (!answer->contains("error") || answer->contains("blob")) {
                const std::string bytes = data_of(*answer);
                for (size_t at = 0; at < bytes.size(); at += 777)
                    on_bytes({reinterpret_cast<const uint8_t *>(bytes.data()) + at,
                              std::min<size_t>(777, bytes.size() - at)});
            }
            if (answer->contains("error")) return (*answer)["error"].get<std::string>();
            return std::nullopt;
        };
        const audit::Log log = [&lines](const audit::Line &line) { lines.push_back(line.text); };
        const audit::Job job = job_of(c["job"], files);
        const std::string output = c["output"];
        std::vector<audit::Issue> issues;
        json not_built = json::array();
        std::vector<audit::SteppingNote> notes;
        if (c["check"] == "all") {
            audit::Outcome outcome = audit::final_audit(job, output, tools, log);
            issues = std::move(outcome.issues);
            not_built = outcome.not_built;
            notes = std::move(outcome.stepping_notes);
        } else {
            const std::optional<std::string> probed =
                c["output_ffprobe"].is_null() ? std::nullopt : std::optional(c["output_ffprobe"].get<std::string>());
            issues = audit::run_check(c["check"], job, output, c["output_mkvmerge"].get<std::string>(), probed, tools,
                                      log, &notes);
        }
        json found = json::array(), told = json::array();
        for (const audit::Issue &issue : issues) found.push_back({issue.auditor, issue.severity, shown(issue.message)});
        for (const std::string &line : lines) told.push_back(shown(line));
        json noted = json::array();
        for (const audit::SteppingNote &note : notes)
            noted.push_back({note.source, note.issue_type, note.severity, shown(note.message)});
        std::puts(json{{"log", told}, {"issues", found}, {"not_built", not_built}, {"notes", noted}}.dump().c_str());
    }
    fs::remove_all(files);
    return 0;
}
