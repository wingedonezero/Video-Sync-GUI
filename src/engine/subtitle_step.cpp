// The subtitle step of a merge, for text tracks: one track's whole way from
// the file that was taken out to the file that is merged.
//
//   * a row that asks for nothing is passed on as it is, and mkvmerge moves
//     it by its source's delay;
//   * every other text row is read, has the style editor's script edits made
//     on it (not the Python job's: the plan, "Fixed here"), is filtered when
//     it is a signs track, synced (time-based: left to mkvmerge, or with
//     "apply delay directly" moved here), cut at the video's end when that
//     is set, given its font names, its style changes, the Rescale tick and
//     the size multiplier, and written once, with the rounding that is set.
//
// A stepped source's text tracks are moved part by part by the correction
// step's edit list, and then not synced.
//
// A port of the Python app's vsg_core/orchestrator/steps/subtitles_step.py
// (SubtitlesStep), subtitles/track_processor.py (process_subtitle_track),
// subtitles/sync_dispatcher.py (apply_sync_mode, as far as time-based sync
// goes), subtitles/frame_grids.py (resolve_target_grid, source1_frame_table)
// and of the step's check (StepValidator.validate_subtitles). The log lines
// are the Python app's. What is done to a track is in src/subtitles; here
// is the order.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <numeric>

#include "base/log.h"
#include "base/pytext.h"
#include "engine/engine.h"
#include "engine/job_run.h"
#include "media/run_tool.h"
#include "media/track_list.h"
#include "media/video_properties.h"
#include "ocr/track.h"
#include "stepping/types.h"
#include "subtitles/diagnostics.h"
#include "subtitles/duration_audit.h"
#include "subtitles/editor.h"
#include "subtitles/files.h"
#include "subtitles/font_file.h"
#include "subtitles/json_form.h"
#include "subtitles/pgs_timing.h"
#include "subtitles/stepping.h"
#include "subtitles/style_ops.h"
#include "subtitles/sync.h"
#include "subtitles/vobsub_timing.h"

namespace vsg {

namespace fs = std::filesystem;

namespace {

void say(std::string text) {
    log_line({LogLevel::Info, Msg::None, {}, std::move(text), false});
}

void say_all(const std::vector<std::string> &lines) {
    for (const std::string &line : lines) say(line);
}

// A record of the style editor as a row holds it: is there anything in it?
bool set(const std::string &record) {
    return !record.empty() && record != "{}" && record != "null";
}

// A float as Python's str() writes it.
std::string num(double x) {
    return py::repr_float(x);
}

// The file name's ending with its dot, in small letters (Path.suffix.lower()).
std::string ending(const std::string &path) {
    return py::lower_ascii(fs::path(path).extension().string());
}

// A video's stored size and the shape of its pixels (track_processor._Picture).
struct Picture {
    int64_t width = 0, height = 0;
    subtitles::Ratio sar{1, 1};
    subtitles::Ratio dar() const {
        const int64_t n = width * sar.num, d = height * sar.den;
        const int64_t g = std::gcd(n, d);
        return {g ? n / g : n, g ? d / g : d};
    }
};

} // namespace

bool Engine::subtitle_row_passed_on(const JobRun &run, const mux::PlanItem &item) const {
    // (SubtitlesStep._should_bypass_processing, with the sync mode there is: time-based)
    const bool asks =
        item.perform_ocr || set(item.style_patch) || set(item.font_replacements) || item.rescale ||
        std::abs((item.size_multiplier == 0.0 ? 1.0 : item.size_multiplier) - 1.0) > 1e-6 || item.convert_to_ass ||
        item.is_generated || set(item.script_edits) || settings_.get_text("subtitle.sync_mode") != "time-based" ||
        settings_.get_bool("subtitle.time_based_use_raw_values") ||
        // a stepped source's lines are moved part by part
        (run.stepping_edls.contains(item.track.source) && settings_.get_bool("analysis.stepping_adjust_subtitles"));
    return !asks;
}

const subtitles::FrameGrid *Engine::source1_grid(JobRun &run, const subtitles::FrameClock *clock) {
    // (frame_grids.resolve_target_grid: Source 1's real frame times wherever it has a constant-rate formula, and
    // without one (MPEG-2, interlaced, a variable rate) only in a job of one source)
    if (!clock && run.job->sources.size() != 1) return nullptr;
    const std::string &video = run.job->sources.front().path;
    const subtitles::FrameTable *table = job_frame_table(run, video);
    if (run.frame_grid_checked) return table ? static_cast<const subtitles::FrameGrid *>(table) : clock;
    run.frame_grid_checked = true;
    const auto note = [&run](bool warning, const std::string &message) {
        log_line({warning ? LogLevel::Warning : LogLevel::Info,
                  warning ? Msg::FrameIndexFailed : Msg::None,
                  {},
                  std::format("[FrameGrid] {}{}", warning ? "⚠ " : "", message),
                  false});
        run.frame_grid_notes.push_back({warning, message, "Source 1 frame grid"});
    };
    if (!table) {
        note(true, std::format("Could not read Source 1's real frame times - rounding fell back to {}",
                               clock ? clock->label() : std::string("plain rounding")));
        return clock;
    }
    // the first read of Source 1's timeline says what it shows: a first frame not at 0, holes, the formula's fit
    for (const subtitles::FrameGridNote &found : subtitles::timeline_notes(*table, clock))
        note(found.warning, found.message);
    return table;
}

Result<void> Engine::subtitle_track(JobRun &run, mux::PlanItem &item, std::optional<double> video_duration_ms,
                                    std::optional<subtitles::Data> read_by_ocr) {
    const auto failed = [](std::string why) { return fail(Msg::JobStepFailed, std::move(why)); };
    const int64_t id = item.track.id;
    const std::string path = *item.extracted_path;
    const std::string kind = ending(path);
    const bool ass = kind == ".ass" || kind == ".ssa";
    const std::string &source1 = run.job->sources.front().path;

    // ---- 1: the track read, or handed over by OCR ----
    subtitles::Data data;
    if (read_by_ocr) {
        data = std::move(*read_by_ocr);
        say(std::format("[SubtitleData] Using OCR SubtitleData for track {}", id));
        say(std::format("[SubtitleData] {} events, OCR metadata preserved", data.events.size()));
    } else {
        say(std::format("[SubtitleData] Loading track {}: {}", id, py::path_name(path)));
        std::vector<subtitles::RawTimes> written;
        if (ass) {
            // the first lines' times as they stand in the file, to see that reading and writing lose nothing
            written = subtitles::read_raw_ass_timestamps(path, 3);
            if (!written.empty()) say("[DIAG] Original file first 3 event timestamps:");
            for (size_t i = 0; i < written.size(); ++i) {
                say(std::format("[DIAG]   Event {}: start='{}'({}ms) end='{}'({}ms) style='{}'", i, written[i].start,
                                num(subtitles::parse_ass_time_text(written[i].start)), written[i].end,
                                num(subtitles::parse_ass_time_text(written[i].end)), written[i].style));
                if (const int64_t digits = subtitles::timestamp_precision(written[i].start); digits != 2) {
                    say(std::format("[DIAG] WARNING: Non-standard timestamp precision detected! Found {} fractional "
                                    "digits (expected 2 for centiseconds)",
                                    digits));
                    say("[DIAG] This could cause timing loss during load/save cycle!");
                }
            }
        }
        auto read = subtitles::read_file(path);
        if (!read) {
            say("[SubtitleData] ERROR: Failed to load: " + read.error().text);
            return failed(read.error().text);
        }
        data = std::move(*read);
        say(std::format("[SubtitleData] Loaded {} events, {} styles", data.events.size(), data.styles.size()));
        if (!written.empty() && !data.events.empty()) {
            say("[DIAG] Parsed SubtitleData first 3 event timestamps:");
            for (size_t i = 0; i < std::min<size_t>(3, data.events.size()); ++i)
                say(std::format("[DIAG]   Event {}: start={}ms end={}ms style='{}'", i, num(data.events[i].start_ms),
                                num(data.events[i].end_ms), data.events[i].style));
            for (size_t i = 0; i < std::min(written.size(), std::min<size_t>(3, data.events.size())); ++i) {
                const double raw_start = subtitles::parse_ass_time_text(written[i].start);
                const double raw_end = subtitles::parse_ass_time_text(written[i].end);
                if (std::abs(raw_start - data.events[i].start_ms) <= 0.001 &&
                    std::abs(raw_end - data.events[i].end_ms) <= 0.001)
                    continue;
                say(std::format("[DIAG] WARNING: Timestamp mismatch at event {}!", i));
                say(std::format("[DIAG]   Raw: start={}ms, end={}ms", num(raw_start), num(raw_end)));
                say(std::format("[DIAG]   Parsed: start={}ms, end={}ms", num(data.events[i].start_ms),
                                num(data.events[i].end_ms)));
            }
        }
    }

    // ---- 1a: the style editor's script edits (a line's other style, a line's tags taken out, the resample),
    // made as the editor makes them, before the filter that reads the lines' styles. Not the Python job's. ----
    if (set(item.script_edits)) {
        const auto edits = subtitles::script_edits_of(item.script_edits);
        if (!edits) return failed(edits.error().text);
        say(std::format("[SubtitleData] Applying script edits ({} line style(s), {} line(s) without their tags{})...",
                        edits->styles.size(), edits->stripped.size(),
                        edits->resample
                            ? std::format(", resample to {}x{}", edits->resample->first, edits->resample->second)
                            : std::string()));
        auto edited = subtitles::apply_script_edits(data, *edits);
        if (!edited) return failed(edited.error().text);
        data = std::move(*edited);
    }

    // ---- 1b: a signs track keeps its lines ----
    if (item.is_generated && set(item.filter_config)) {
        const auto parsed = subtitles::filter_config_of(item.filter_config);
        if (!parsed) return failed(parsed.error().text);
        const subtitles::FilterConfig filter = parsed->value_or(subtitles::FilterConfig{});
        if (!filter.styles.empty() || !filter.forced_include.empty() || !filter.forced_exclude.empty()) {
            say(std::format("[SubtitleData] Applying style filter for generated track (forced keep: {}, forced "
                            "remove: {})...",
                            filter.forced_include.size(), filter.forced_exclude.size()));
            std::vector<std::string> lines;
            const subtitles::OperationResult done = subtitles::apply_style_filter(
                data, filter.styles, filter.mode, filter.forced_include, filter.forced_exclude, lines);
            say_all(lines);
            if (done.success) {
                say("[SubtitleData] Style filter: " + done.summary);
                for (const auto &[name, value] : done.details) {
                    const auto *missing =
                        name == "styles_missing" ? std::get_if<subtitles::ValueList>(&value) : nullptr;
                    if (!missing || missing->empty()) continue;
                    std::string all;
                    for (const subtitles::Value &one : *missing)
                        if (const auto *text = std::get_if<std::string>(&one)) all += (all.empty() ? "" : ", ") + *text;
                    say("[SubtitleData] WARNING: Filter styles not found: " + all);
                }
            } else {
                say("[SubtitleData] Style filter failed: " + done.error.value_or(""));
            }
        }
    }

    // ---- 2: a stepped source's lines moved part by part, as its audio was put right (the edit list is the
    // correction step's; with none of the source's audio in the output it was made for the subtitles alone) ----
    if (settings_.get_bool("analysis.stepping_adjust_subtitles")) {
        if (const auto edl = run.stepping_edls.find(item.track.source); edl != run.stepping_edls.end()) {
            say("[SubtitleData] Applying stepping correction...");
            std::vector<subtitles::StepSegment> segments;
            for (const stepping::Segment &part : edl->second)
                segments.push_back({part.start_s, part.end_s, part.delay.value, part.delay_raw});
            std::vector<std::string> lines;
            const subtitles::OperationResult stepped = subtitles::apply_stepping(
                data, std::move(segments), settings_.get_text("analysis.stepping_boundary_mode"), lines);
            say_all(lines);
            if (stepped.success) {
                say("[SubtitleData] Stepping: " + stepped.summary);
                // (a track none of whose lines was moved goes on to the sync, and mkvmerge keeps its delay)
                if (stepped.events_affected > 0) item.stepping_adjusted = true;
            } else {
                say("[SubtitleData] Stepping failed: " + stepped.error.value_or(""));
            }
        }
    }

    // ---- 3: the sync (sync_dispatcher.apply_sync_mode); not for a track the stepping correction has moved ----
    const std::string mode = settings_.get_text("subtitle.sync_mode");
    // the lines moved here (events) take the delay away from mkvmerge; the grid a moved track is written with
    int64_t moved = 0;
    const subtitles::FrameGrid *save_grid = nullptr;
    // "<Source 1's name>_<source>_t<id>": the name a track's frame audit goes by
    std::string source_word = item.track.source; // "Source2"
    std::erase(source_word, ' ');
    const std::string audit_name =
        std::format("{}_{}_t{}{}", py::path_stem(source1), source_word, id, item.is_generated ? "_gen" : "");
    if (item.stepping_adjusted) {
        say(std::format("[SubtitleData] Skipping {} - stepping already applied", mode));
    } else {
        const std::optional<std::string> source_key =
            item.track.source == "External" ? item.sync_to : std::optional(item.track.source);
        // the delay: the one measured on the pictures for this source's subtitles, where there is one; else the audio's
        double total_delay_ms = 0.0;
        if (source_key) {
            if (const auto own = run.subtitle_delays_ms.find(*source_key); own != run.subtitle_delays_ms.end())
                total_delay_ms = own->second;
            else if (const auto raw = run.analysis.raw_delays.find(*source_key); raw != run.analysis.raw_delays.end())
                total_delay_ms = raw->second;
        }
        const double global_shift_ms = run.analysis.raw_global_shift_ms;
        // Source 1's constant-rate formula (none for MPEG-2, interlaced, a variable rate) and its frame grid: its
        // real frame times, or the formula where they cannot be read
        run.source1_clock.reset();
        if (run.source1_properties)
            if (const auto rate = media::frame_clock_rate(*run.source1_properties))
                run.source1_clock.emplace(rate->first, rate->second);
        const subtitles::FrameClock *clock = run.source1_clock ? &*run.source1_clock : nullptr;
        const subtitles::FrameGrid *grid = source1_grid(run, clock);
        if (cancel_.load()) return fail(Msg::JobStopped, {});
        say("[Sync] Mode: " + mode);
        say(std::format("[Sync] Delay: {:+.3f}ms (global: {:+.3f}ms)", total_delay_ms, global_shift_ms));

        const auto known =
            mode == "video-verified" && source_key ? run.video_verified.find(*source_key) : run.video_verified.end();
        const auto mapped =
            mode == "video-verified" && source_key ? run.picture_maps.find(*source_key) : run.picture_maps.end();
        if (known != run.video_verified.end() && mapped != run.picture_maps.end()) {
            // ---- the picture map (experimental): every start and end looked up by itself; only times change, and
            // they are final (no frame grid is handed to the writer, so nothing is rounded after) ----
            const int64_t unit_ms = kind == ".srt" && !item.convert_to_ass ? 1 : 10;
            subtitles::Data trial = data;
            const subtitles::PictureMapMove by_map = subtitles::move_by_picture_map(
                trial, mapped->second, unit_ms, settings_.get_bool("video_verified.picture_map_shift_first"));
            if (by_map.other_changes == 0 && by_map.read_back_wrong == 0) {
                data = std::move(trial);
                moved = by_map.moved;
                int64_t flagged = 0;
                for (const subtitles::MovedLine &line : by_map.lines) flagged += !line.flags.empty();
                say(std::format(
                    "[PictureMap] {} lines moved by {}'s picture map (times only); {} time(s) not covered by "
                    "the map; {} line(s) to look at",
                    moved, *source_key, by_map.not_placed, flagged));
                if (!run.debug.sliding_verify.empty()) {
                    std::error_code made;
                    fs::create_directories(run.debug.sliding_verify, made);
                    const std::string report =
                        py::path_join(run.debug.sliding_verify, audit_name + "_picture_map_report.json");
                    std::ofstream(report, std::ios::binary | std::ios::trunc) << subtitles::picture_map_report(
                        by_map, data, mapped->second, unit_ms, {{"source", *source_key}, {"track", audit_name}});
                    // and the same for a person to read
                    const std::string readable =
                        py::path_join(run.debug.sliding_verify, audit_name + "_picture_map.txt");
                    const auto facts = run.picture_map_found.find(*source_key);
                    std::ofstream(readable, std::ios::binary | std::ios::trunc) << subtitles::picture_map_report_text(
                        by_map, data, mapped->second, unit_ms,
                        std::format("{} / track {} / {}", *source_key, id,
                                    item.track.lang.empty() ? "und" : item.track.lang),
                        facts != run.picture_map_found.end() ? facts->second
                                                             : std::vector<std::pair<std::string, std::string>>{});
                    say("[PictureMap]   report: " + readable);
                }
            } else {
                log_line(
                    {LogLevel::Warning,
                     Msg::PictureMapFailed,
                     {},
                     std::format("[PictureMap] the move by the map is not clean ({} times not on their half, {} other "
                                 "changes): the one delay is used for this track",
                                 by_map.read_back_wrong, by_map.other_changes),
                     false});
                moved = subtitles::apply_delay_to_events(data, known->second.corrected_delay_ms);
            }
            item.sync_recorded = true;
        } else if (known != run.video_verified.end()) {
            // ---- video-verified: the source's delay was measured on its pictures once, for all its tracks ----
            const JobRun::VideoVerified &found = known->second;
            say(found.fallback
                    ? std::format("[Sync] Using audio correlation fallback for {} (frame matching failed)", *source_key)
                    : std::format("[Sync] Using pre-computed video-verified delay for {}", *source_key));
            say(std::format("[Sync]   Delay: {:+.1f}ms", found.corrected_delay_ms));
            // a move by whole frames, exact on both videos' real frame times, where the match bears it out; else
            // every time takes the one delay
            std::vector<std::string> lines, warnings;
            std::string source_video;
            for (const jobs::Source &source : run.job->sources)
                if (source.name == *source_key) source_video = source.path;
            const std::optional<subtitles::FrameShift> shift = subtitles::build_frame_shift(
                [&]() -> const subtitles::FrameTable * {
                    return source_video.empty() ? nullptr : job_frame_table(run, source_video);
                },
                grid, clock, found.details, global_shift_ms, found.fallback, lines, warnings);
            if (cancel_.load()) return fail(Msg::JobStopped, {});
            say_all(lines);
            for (const std::string &warning : warnings) {
                // (said once in a job, and kept for the final audit)
                const std::string message = *source_key + ": " + warning;
                if (std::any_of(run.frame_grid_notes.begin(), run.frame_grid_notes.end(),
                                [&](const subtitles::FrameGridNote &note) { return note.message == message; }))
                    continue;
                log_line({LogLevel::Warning, Msg::FrameIndexFailed, {}, "[FrameGrid] ⚠ " + message, false});
                run.frame_grid_notes.push_back({true, message, "Frame grid"});
            }
            if (shift)
                say(std::format("[Sync]   Exact frame snap: {} frame k -> Source 1 frame k{:+d} (real timestamps, {})",
                                *source_key, shift->frames, shift->coverage()));
            moved = subtitles::apply_delay_to_events(data, found.corrected_delay_ms, false, shift ? &*shift : nullptr);
            say(std::format("[Sync] Applied {:+.1f}ms to {} events", found.corrected_delay_ms, moved));
            frame_audit(run, data, grid, found.corrected_delay_ms, audit_name);
            save_grid = grid;
            item.sync_recorded = true;
        } else if (mode == "video-verified" && source_key == "Source 1") {
            // ---- video-verified, Source 1's own tracks: nothing to match, the delay is the global shift ----
            say("[Sync] Source 1 is reference - applying delay directly without frame matching");
            moved = subtitles::apply_delay_to_events(data, total_delay_ms);
            say(std::format("[Sync] Applied {:+.1f}ms to {} events (reference)", total_delay_ms, moved));
            frame_audit(run, data, grid, total_delay_ms, audit_name);
            save_grid = grid;
            item.sync_recorded = true;
        } else if (mode == "video-verified") {
            // (a track of no source that was matched: a file from outside that is synced to none. The Python plugin
            // then asks for two videos and has one.)
            say("[Sync] Using plugin: video-verified");
            say("[VideoVerified] === Video-Verified Sync Mode ===");
            say(std::format("[VideoVerified] Events: {}", data.events.size()));
            say("[Sync] WARNING: Both source and target videos required for video-verified mode");
        } else {
            say("[Sync] Using plugin: time-based");
            std::vector<std::string> lines;
            const subtitles::OperationResult synced = subtitles::time_based_sync(
                data, total_delay_ms, settings_.get_bool("subtitle.time_based_use_raw_values"), lines);
            say_all(lines);
            say(synced.success ? "[Sync] " + synced.summary
                               : "[Sync] WARNING: " + synced.error.value_or("Sync failed"));
            if (synced.success) moved = synced.events_affected;
            item.sync_recorded = synced.success;
        }
        // (only a sync that moved lines takes the delay away from mkvmerge)
        if (moved > 0) {
            item.frame_adjusted = true;
            // a time before 0 cannot be written: such a line is put at 0
            int64_t negative = 0;
            double least = 0, most = 0;
            for (const subtitles::Event &event : data.events) {
                if (event.start_ms >= 0 || event.is_comment) continue;
                least = negative ? std::min(least, event.start_ms) : event.start_ms;
                most = negative ? std::max(most, event.start_ms) : event.start_ms;
                ++negative;
            }
            if (negative) {
                say(std::format("[Sync] Warning: {} event(s) have negative timestamps ({:.0f}ms to {:.0f}ms), will be "
                                "clamped to 0ms",
                                negative, least, most));
                item.clamped_to_zero =
                    mux::PlanItem::ClampedToZero{negative, 0.0, least, most}; // (for the final audit)
            }
        }
    }

    // ---- 3b: lines that outlast the video cut (when that is set), and the lines' ends held against the
    // video's for the final audit ----
    std::optional<subtitles::ClampResult> clamp;
    if (settings_.get_bool("subtitle.clamp_to_video_end") && video_duration_ms && *video_duration_ms != 0.0) {
        clamp = subtitles::clamp_events_to_video_end(data.events, *video_duration_ms);
        for (const subtitles::ClampAction &act : clamp->actions) {
            if (act.action == "clamped")
                say(std::format("[SubtitleClamp] Line {} \"{}\": end {:.0f}ms -> {:.0f}ms (video ends at {:.0f}ms)",
                                act.event_index, act.text_preview, act.end_ms, act.new_end_ms.value_or(0.0),
                                *video_duration_ms));
            else
                say(std::format("[SubtitleClamp] Line {} \"{}\": starts at {:.0f}ms, past video end ({:.0f}ms) — "
                                "dropped",
                                act.event_index, act.text_preview, act.start_ms, *video_duration_ms));
        }
        if (clamp->touched())
            say(std::format("[SubtitleClamp] {} end(s) clamped, {} line(s) dropped (video end, cs-aligned: {}ms)",
                            clamp->events_clamped, clamp->events_dropped, clamp->clamp_target_ms));
    }
    const std::string track_name = item.track.name.empty() ? std::format("Track {}", id) : item.track.name;
    // (a track made from another, a signs track, is a row of its own: its result does not take the other's place)
    const std::string duration_key = std::format("{}_t{}{}", item.track.source, id, item.is_generated ? "_gen" : "");
    JobRun::first_seen(run.duration_audit_order, duration_key);
    run.duration_audits[duration_key] = subtitles::audit_subtitle_duration(
        data.events, video_duration_ms, std::format("{} ({})", track_name, item.track.source),
        clamp ? &*clamp : nullptr);

    // ---- 4: SubRip written as ASS, when that is ticked ----
    std::string output_format = kind;
    if (item.convert_to_ass && kind == ".srt") {
        say("[SubtitleData] Will convert SRT to ASS at save");
        output_format = ".ass";
    }

    // ---- 5: the style operations ----
    if (set(item.font_replacements)) {
        // The row's record names, for each style, the font it is to have. (The Python job hands the record to an
        // operation that looks a style's font name up in it and so changes nothing; the names reached the output
        // only through the style changes below. Fixed here: each named style is given its font.)
        const auto fonts = subtitles::font_replacements_of(item.font_replacements);
        if (!fonts) return failed(fonts.error().text);
        say("[SubtitleData] Applying font replacements...");
        std::vector<std::pair<std::string, std::string>> by_style;
        for (const subtitles::FontReplacement &one : *fonts) by_style.emplace_back(one.style, one.new_font_name);
        std::vector<std::string> lines;
        const subtitles::OperationResult done = subtitles::apply_font_replacement_by_style(data, by_style, lines);
        say_all(lines);
        if (done.success) say("[SubtitleData] Font replacement: " + done.summary);
    }
    if (set(item.style_patch)) {
        const auto patch = subtitles::style_patch_of(item.style_patch);
        if (!patch) return failed(patch.error().text);
        say("[SubtitleData] Applying style patch...");
        std::vector<std::string> lines;
        const subtitles::OperationResult done = subtitles::apply_style_patch(data, *patch, lines);
        say_all(lines);
        if (done.success) say("[SubtitleData] Style patch: " + done.summary);
    }
    if (item.rescale) {
        say("[SubtitleData] Applying rescale...");
        // the stored size and pixel shape of a video's first picture stream; a missing or 0:1 shape is square
        const auto picture_of = [this](const std::string &video, bool warn) -> std::optional<Picture> {
            const auto printed =
                media::run_tool({tool_path("ffprobe", true), "-v", "error", "-select_streams", "v:0", "-show_entries",
                                 "stream=width,height,sample_aspect_ratio", "-of", "json", video},
                                tool_log_options(), &cancel_);
            const auto streams = printed
                                     ? media::parse_ffprobe_streams(*printed)
                                     : Result<std::vector<media::FfprobeStream>>(std::vector<media::FfprobeStream>());
            if (!streams || streams->empty() || !streams->front().width || !streams->front().height) {
                if (warn) say(std::format("[Rescale] WARNING: Could not probe video {}", video));
                return std::nullopt;
            }
            Picture picture{*streams->front().width, *streams->front().height, {1, 1}};
            if (const auto &sar = streams->front().sample_aspect_ratio) {
                const size_t colon = sar->find(':');
                const auto n = colon == std::string::npos ? std::nullopt : py::to_int(sar->substr(0, colon));
                const auto d = colon == std::string::npos ? std::nullopt : py::to_int(sar->substr(colon + 1));
                const auto digits = [](std::string_view text) {
                    return !text.empty() &&
                           std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
                };
                if (colon != std::string::npos && digits(std::string_view(*sar).substr(0, colon)) &&
                    digits(std::string_view(*sar).substr(colon + 1)) && n && d && *n > 0 && *d > 0)
                    picture.sar = {*n, *d};
            }
            return picture;
        };
        const auto target = picture_of(source1, true);
        if (cancel_.load()) return fail(Msg::JobStopped, {});
        if (target) {
            // the picture the script was made for: its own source's video (none for a file from outside)
            std::optional<Picture> made_for;
            for (const jobs::Source &source : run.job->sources)
                if (source.name == item.track.source) made_for = picture_of(source.path, false);
            if (cancel_.load()) return fail(Msg::JobStopped, {});
            std::vector<std::string> lines;
            const auto done = subtitles::apply_rescale(
                data, {target->width, target->height}, lines, made_for ? std::optional(made_for->dar()) : std::nullopt,
                target->sar,
                made_for ? std::optional(subtitles::Size{made_for->width, made_for->height}) : std::nullopt);
            say_all(lines);
            if (!done) return failed(done.error().text);
            if (done->success) {
                say("[SubtitleData] Rescale: " + done->summary);
                // Where the subtitle source's picture sits on Source 1's, when the rescale put black bars of a
                // pixel or more beside it (for the final audit's black-bar check).
                double bar_x = 0, bar_y = 0;
                for (const auto &[key, value] : done->details)
                    if (const double *number = std::get_if<double>(&value)) {
                        if (key == "offset_x") bar_x = *number;
                        if (key == "offset_y") bar_y = *number;
                    }
                if (bar_x >= 1.0 || bar_y >= 1.0)
                    item.rescale_picture =
                        std::array<double, 4>{bar_x, bar_y, static_cast<double>(target->width) - bar_x,
                                              static_cast<double>(target->height) - bar_y};
            }
        }
    }
    if (const double times = item.size_multiplier == 0.0 ? 1.0 : item.size_multiplier; std::abs(times - 1.0) > 1e-6) {
        if (times >= 0.5 && times <= 3.0) {
            say(std::format("[SubtitleData] Applying size multiplier: {}x", num(times)));
            std::vector<std::string> lines;
            const subtitles::OperationResult done = subtitles::apply_size_multiplier(data, times, lines);
            say_all(lines);
            if (done.success) say("[SubtitleData] Size multiplier: " + done.summary);
        } else {
            say(std::format("[SubtitleData] WARNING: Ignoring unreasonable size multiplier {:.2f}x", times));
        }
    }

    // ---- 6: everything the track holds, as JSON in the work folder (what an ASS or SRT file cannot keep) ----
    const std::string json_name = std::format("subtitle_data_track_{}.json", id);
    if (const auto saved = subtitles::save_json(data, py::path_join(run.temp, json_name)); saved)
        say("[SubtitleData] JSON saved: " + json_name);
    else
        say("[SubtitleData] WARNING: Could not save JSON: " + saved.error().text);

    // (The Python job means to put a copy of this file into the track's OCR debug folder, and looks for that
    // folder in the logs folder alone; a job's OCR debug folder lies in the job's debug folder, so the copy is
    // never made. Kept so: the plan, "Python behaviour kept as it is".)

    // ---- 7: the file written, the one place where times are rounded ----
    const std::string output = py::path_with_suffix(path, output_format);
    const std::string rounding = settings_.get_text("subtitle.rounding");
    say(std::format("[SubtitleData] Saving to {}...", py::path_name(output)));
    if (!data.events.empty()) {
        say(std::format("[DIAG] Pre-save SubtitleData first 3 events (rounding_mode={}):", rounding));
        for (size_t i = 0; i < std::min<size_t>(3, data.events.size()); ++i)
            say(std::format("[DIAG]   Event {}: start={}ms end={}ms", i, num(data.events[i].start_ms),
                            num(data.events[i].end_ms)));
    }
    // (a track moved onto Source 1's frames is written with their grid: a time is rounded so that it stays on its
    // frame)
    subtitles::SurgicalStats rounded;
    if (const auto wrote = subtitles::write_file(data, output, rounding, save_grid, &rounded); !wrote) {
        say("[SubtitleData] ERROR: Failed to save: " + wrote.error().text);
        return failed(wrote.error().text);
    }
    item.extracted_path = output;
    say(std::format("[SubtitleData] Saved successfully ({} events)", data.events.size()));
    if (rounded.events_with_adjustments > 0) {
        say(std::format("[FrameAudit] Corrected: {} timing points ({} events) via frame-aware rounding",
                        rounded.points_different_from_floor, rounded.events_with_adjustments));
        if (rounded.ends_coordinated > 0)
            say(std::format("[FrameAudit] Coordinated: {} end times to preserve duration", rounded.ends_coordinated));
        if (const auto audit = run.frame_audits.find(audit_name); audit != run.frame_audits.end())
            audit->second.apply_correction_stats(rounded);
    }
    if (const std::string wrote_as = ending(output); wrote_as == ".ass" || wrote_as == ".ssa") {
        // the file read back: are its first times what the rounding should have made of them?
        const std::vector<subtitles::RawTimes> saved = subtitles::read_raw_ass_timestamps(output, 3);
        if (!saved.empty()) say("[DIAG] Post-save file first 3 event timestamps:");
        for (size_t i = 0; i < saved.size(); ++i)
            say(std::format("[DIAG]   Event {}: start='{}'({}ms) end='{}'({}ms)", i, saved[i].start,
                            num(subtitles::parse_ass_time_text(saved[i].start)), saved[i].end,
                            num(subtitles::parse_ass_time_text(saved[i].end))));
        const auto expected = [&rounding](double ms) {
            const double cs = ms / 10;
            const int64_t whole = rounding == "ceil"    ? static_cast<int64_t>(std::ceil(cs))
                                  : rounding == "round" ? py::round_half_even(cs)
                                                        : static_cast<int64_t>(std::floor(cs));
            return whole * 10;
        };
        for (size_t i = 0; i < std::min(saved.size(), std::min<size_t>(3, data.events.size())); ++i) {
            const double saved_start = subtitles::parse_ass_time_text(saved[i].start);
            const double saved_end = subtitles::parse_ass_time_text(saved[i].end);
            const int64_t want_start = expected(data.events[i].start_ms), want_end = expected(data.events[i].end_ms);
            if (std::abs(saved_start - static_cast<double>(want_start)) <= 0.001 &&
                std::abs(saved_end - static_cast<double>(want_end)) <= 0.001)
                continue;
            say(std::format("[DIAG] WARNING: Save rounding mismatch at event {}!", i));
            say(std::format("[DIAG]   Pre-save: start={}ms, end={}ms", num(data.events[i].start_ms),
                            num(data.events[i].end_ms)));
            say(std::format("[DIAG]   Expected: start={}ms, end={}ms", want_start, want_end));
            say(std::format("[DIAG]   Actual saved: start={}ms, end={}ms", num(saved_start), num(saved_end)));
        }
    }
    if (ending(output) == ".ass") item.track.codec_id = "S_TEXT/ASS";
    say(std::format("[SubtitleData] Track {} complete: {} operations applied", id, data.operations.size()));
    return {};
}

void Engine::frame_audit(JobRun &run, const subtitles::Data &data, const subtitles::FrameGrid *grid, double offset_ms,
                         const std::string &job_name) {
    // (sync_dispatcher._run_frame_audit_if_enabled: would writing the moved lines' times in centiseconds put a
    // line on another frame? Counted and said; the frame-keeping rounding corrects it when the file is written.
    // With the debug setting on, every line's audit is written as a report into the job's debug folder.)
    if (!grid) {
        say("[FrameAudit] Skipped: no frame grid for target (multi-source job onto VFR/MPEG-2/interlaced Source 1)");
        return;
    }
    say("[FrameAudit] Running frame alignment audit...");
    std::vector<std::string> lines;
    subtitles::FrameAudit audit =
        subtitles::run_frame_audit(data, *grid, settings_.get_text("subtitle.rounding"), offset_ms, job_name, &lines);
    say_all(lines);
    if (!run.debug.frame_audit.empty()) {
        std::vector<std::string> written;
        if (const auto report = subtitles::write_frame_audit_report(audit, run.debug.frame_audit, &written)) {
            say_all(written);
            say("[FrameAudit] Report saved: " + *report);
        } else {
            log_line(
                {LogLevel::Warning, report.error().code, {}, "[FrameAudit] WARNING: " + report.error().text, false});
        }
    }
    say_all(subtitles::frame_audit_summary(audit));
    JobRun::first_seen(run.frame_audit_order, job_name);
    run.frame_audits[job_name] = std::move(audit);
}

Engine::JobRun::VideoVerified Engine::JobRun::verified_of(Engine::VideoMatch match, double original_ms) {
    VideoVerified found;
    found.original_delay_ms = original_ms;
    // (a pass that could not match gives the audio's delay back, and its reason says so)
    found.corrected_delay_ms = match.match.final_offset_ms;
    found.details.reason = match.match.reason;
    found.details.pts_delta_frames = match.match.pts_delta_frames;
    found.details.source_fps = match.match.source_fps;
    found.details.target_fps = match.match.target_fps;
    if (match.match.matched()) {
        found.details.index_consensus_frames = match.match.index_consensus_frames;
        found.details.video_offset_ms = match.match.video_offset_ms;
        found.details.frame_offset = match.match.frame_offset;
        for (const analysis::MatchPosition &place : match.match.positions)
            found.details.compared_source_end =
                std::max(found.details.compared_source_end.value_or(0), place.src_start + place.total);
    }
    found.match = std::move(match);
    return found;
}

void Engine::video_verified_pass(JobRun &run) {
    // (video_verified/preprocessing.run_per_source_preprocessing)
    const std::string &source1 = run.job->sources.front().path;
    const std::string rule = "[VideoVerified] ═══════════════════════════════════════════════════════";
    say(rule);
    say("[VideoVerified] Video-to-Video Frame Alignment");
    say(rule);
    say(std::format("[VideoVerified] Reference: Source 1 ({})", py::path_name(source1)));

    // the other sources that give subtitle rows (a file from outside counts for the source it is synced to)
    std::vector<std::string> sources;
    for (const mux::PlanItem &item : run.items) {
        if (item.track.type != mux::TrackType::Subtitles) continue;
        const std::optional<std::string> key =
            item.track.source == "External" ? item.sync_to : std::optional(item.track.source);
        if (!key || *key == "Source 1" || std::find(sources.begin(), sources.end(), *key) != sources.end()) continue;
        sources.push_back(*key);
    }
    if (sources.empty()) {
        say("[VideoVerified] No subtitle tracks from other sources, skipping");
        return;
    }
    std::sort(sources.begin(), sources.end());
    std::string all;
    for (const std::string &key : sources) all += (all.empty() ? "" : ", ") + key;
    say(std::format("[VideoVerified] Aligning: {} → Source 1", all));
    run.source1_properties = media::detect_video_properties(source1, tool_path("ffprobe", true), mediainfo_path(),
                                                            tool_log_options(), &cancel_);
    if (cancel_.load()) return;

    for (const std::string &key : sources) {
        const auto source = std::find_if(run.job->sources.begin(), run.job->sources.end(),
                                         [&](const jobs::Source &one) { return one.name == key; });
        if (source == run.job->sources.end()) {
            say(std::format("[VideoVerified] WARNING: No video file for {}, skipping", key));
            continue;
        }
        say(std::format("\n[VideoVerified] ─── {} vs Source 1 ───", key));
        double total_delay_ms = 0.0;
        if (const auto raw = run.analysis.raw_delays.find(key); raw != run.analysis.raw_delays.end())
            total_delay_ms = raw->second;
        const double global_shift_ms = run.analysis.raw_global_shift_ms;
        const media::VideoProperties props = media::detect_video_properties(
            source->path, tool_path("ffprobe", true), mediainfo_path(), tool_log_options(), &cancel_);
        if (cancel_.load()) return;
        run.video_properties[key] = props;

        JobRun::VideoVerified found;
        found.original_delay_ms = found.corrected_delay_ms = total_delay_ms;
        const std::string codec = props.codec_name.value_or("");
        const bool mpeg2 = codec == "mpeg2video" || codec == "mpeg1video";
        // (video_verified.picture_map, experimental, off by default) An interlaced or telecined Source 1: the
        // other source's frames are mapped onto its halves, and its text tracks are moved by that map. Anything
        // that keeps the map from being trusted leaves this source to what follows, as if the setting were off.
        if (settings_.get_bool("video_verified.picture_map")) {
            if (const auto by_map = picture_map_source(run, key, source->path, total_delay_ms)) {
                found.corrected_delay_ms = *by_map;
                found.details.reason = "picture-map";
                run.video_verified[key] = std::move(found);
                continue;
            }
        }
        if (cancel_.load()) return;
        // the gate: MPEG-2 (a DVD: what it says of itself does not tell soft telecine, hard telecine and real
        // interlacing apart) and interlaced video are not matched; the audio's delay stands
        if (mpeg2 || props.content_type == "interlaced") {
            const std::string why = mpeg2 ? "MPEG-2" : "interlaced";
            say(std::format("[VideoVerified] {}: {} content detected (type={}, codec={})", key, why, props.content_type,
                            codec));
            say(std::format("[VideoVerified] {}: skipping frame matching, using audio correlation ({:+.1f}ms)", key,
                            total_delay_ms));
            found.details.reason = std::format("skipped-{}-content", why);
            found.fallback = true;
            run.video_verified[key] = std::move(found);
            run.subtitle_delays_ms[key] = total_delay_ms;
            continue;
        }

        VideoVerify work;
        work.report_folder = run.debug.sliding_verify; // (the matcher's report, with the debug setting on)
        work.source = source->path;
        work.target = source1;
        work.index_folder = py::path_join(run.temp, "ffindex");
        work.total_delay_ms = total_delay_ms;
        work.global_shift_ms = global_shift_ms;
        work.source_key = key;
        std::error_code ignored;
        fs::create_directories(work.index_folder, ignored);
        VideoMatch match = match_videos(work);
        if (cancel_.load()) return;
        found = JobRun::verified_of(std::move(match), total_delay_ms);
        say(std::format("[VideoVerified] ✓ {} → Source 1: {:+.3f}ms (audio: {:+.3f}ms, delta: {:+.3f}ms)", key,
                        found.corrected_delay_ms, total_delay_ms, found.corrected_delay_ms - total_delay_ms));
        run.subtitle_delays_ms[key] = found.corrected_delay_ms;
        JobRun::first_seen(run.video_verified_order, key);
        run.video_verified[key] = std::move(found);
    }
    say("\n" + rule);
    say("[VideoVerified] Frame alignment complete");
    say(rule + "\n");
}

std::optional<double> Engine::picture_map_source(JobRun &run, const std::string &key, const std::string &path,
                                                 double audio_delay_ms) {
    const auto say = [](std::string text) { log_line({LogLevel::Info, Msg::None, {}, std::move(text), false}); };
    // only for a Source 1 stored as fields: a DVD (MPEG-2), an interlaced or a soft-telecined video
    const std::string &source1 = run.job->sources.front().path;
    const media::VideoProperties *one = run.source1_properties ? &*run.source1_properties : nullptr;
    const std::string codec = one ? one->codec_name.value_or("") : "";
    const bool fields = one && (codec == "mpeg2video" || codec == "mpeg1video" || one->content_type == "interlaced" ||
                                one->content_type == "soft_telecine");
    if (!fields) return std::nullopt;
    if (run.analysis.raw_global_shift_ms != 0.0) {
        say(std::format("[PictureMap] {}: a global shift is in use ({:+.1f}ms): the picture map is not made", key,
                        run.analysis.raw_global_shift_ms));
        return std::nullopt;
    }
    picture_map_open(std::format("{} onto Source 1 (experimental: Source 1 is stored as fields)", key));
    std::string folder;
    if (!run.debug.sliding_verify.empty()) {
        std::string name = key;
        std::erase(name, ' ');
        // (a batch's jobs share the debug folder: Source 1's name keeps each job's map apart)
        folder =
            py::path_join(run.debug.sliding_verify, std::format("{}_{}_picture_map", py::path_stem(source1), name));
    }
    EventPictureMap map;
    Error error;
    subtitles::PictureTimes times;
    const Status status = picture_map_pair(source1, path, key, folder, map, error, &times);
    if (status != Status::Ok) {
        if (status == Status::Failed)
            log_line({LogLevel::Warning,
                      error.code,
                      {},
                      std::format("[PictureMap] {}: no map ({}): the audio's delay is used", key, error.text),
                      false});
        picture_map_close();
        return std::nullopt;
    }
    // its own check (a first, loose one): most of the other video's frames must be there, and enough clear
    // changes to have steadied the crossing off
    const bool enough = map.other_frames > 0 && map.frames_with_two_halves * 10 >= map.other_frames * 8;
    if (!enough || map.clear_changes < 20 || std::isnan(map.strays_halves) || map.parts.empty()) {
        log_line({LogLevel::Warning,
                  Msg::PictureMapFailed,
                  {},
                  std::format("[PictureMap] {}: the map is not trusted ({}): the audio's delay is used", key,
                              !enough ? "too few of the other video's frames were found" : "too few clear changes"),
                  false});
        picture_map_close();
        return std::nullopt;
    }
    // what image tracks are moved by (and what mkvmerge is told): the one move, where the file has one part
    double delay_ms = audio_delay_ms;
    const bool one_move = map.parts.size() == 1 && !std::isnan(map.parts[0].distance_s);
    if (one_move) delay_ms = -map.parts[0].distance_s * 1000.0;
    picture_map_row("Result", one_move ? std::format("\u2713 text tracks follow the map; image tracks move {:+.3f} ms "
                                                     "(audio: {:+.3f} ms)",
                                                     delay_ms, audio_delay_ms)
                                       : std::format("\u2713 text tracks follow the map; the file has parts: image "
                                                     "tracks keep the audio's delay ({:+.3f} ms)",
                                                     audio_delay_ms));
    picture_map_close();
    {
        std::vector<std::pair<std::string, std::string>> facts;
        facts.emplace_back("Source 1", py::path_name(source1));
        facts.emplace_back("the other video", py::path_name(path));
        facts.emplace_back("frames", std::format("Source 1 {} stored frames ({} halves as they play), the other {}",
                                                 map.stored_frames, map.halves, map.other_frames));
        facts.emplace_back("found", std::format("{} of {} frames with two halves or more", map.frames_with_two_halves,
                                                map.other_frames));
        facts.emplace_back("clear changes", std::format("{}, straying {:.2f} halves from their neighbours",
                                                        map.clear_changes, map.strays_halves));
        facts.emplace_back("their picture on ours",
                           std::format("size {:.4f} x {:.4f}, moved {:+.2f} {:+.2f}, brightness x{:.3f} {:+.1f}, by {}",
                                       map.lay.scale_x, map.lay.scale_y, map.lay.shift_x, map.lay.shift_y, map.lay.gain,
                                       map.lay.offset, map.lay.whole ? "whole points" : "parts of a point"));
        for (size_t i = 0; i < map.parts.size(); i++)
            facts.emplace_back(std::format("part {} of {}", i + 1, map.parts.size()),
                               std::format("from {:.1f} s of Source 1: move by {:+.0f} ms", map.parts[i].from_s,
                                           -map.parts[i].distance_s * 1000.0));
        facts.emplace_back("image tracks",
                           std::format("moved by {:+.3f} ms{}", delay_ms,
                                       map.parts.size() == 1 ? "" : " (the audio's delay: the file has parts)"));
        run.picture_map_found[key] = std::move(facts);
    }
    run.subtitle_delays_ms[key] = delay_ms;
    run.picture_maps[key] = std::move(times);
    return delay_ms;
}

std::optional<subtitles::Data> Engine::ocr_row(JobRun &run, mux::PlanItem &item, std::vector<mux::PlanItem> &kept) {
    // (subtitles/ocr/wrapper.process_ocr_with_preservation)
    const std::string path = *item.extracted_path;
    const std::string input = ending(path) == ".sup" ? path : py::path_with_suffix(path, ".idx");
    Ocr work;
    work.input = input;
    work.language = item.track.lang;
    // (the report goes to the app's logs; the debug folder, when that is set, into the job's debug folder)
    work.logs_folder = where().logs;
    work.debug_folder = run.debug.ocr;
    if (!merge_ocr_answers_.empty())
        work.answers_in = py::path_join(merge_ocr_answers_, py::path_name(input) + ".answers.json");
    // The font, by Source 1's picture (looked at once at the start of the step): one choice for the run, which
    // names and measures it, and for the attaching below.
    const std::string hd_font = settings_.get_text("ocr.font_name"), sd_font = settings_.get_text("ocr.font_name_sd");
    if (!py::strip(sd_font).empty() && run.source1_properties) {
        const int64_t width = run.source1_properties->width, height = run.source1_properties->height;
        const std::string &chosen = ocr::font_for_source1(width, height, hd_font, sd_font);
        work.font_name = chosen;
        say(std::format("[OCR] Source 1 is {}x{}: {} font '{}'", width, height, &chosen == &sd_font ? "SD" : "HD",
                        py::strip(chosen).empty() ? "(none)" : py::strip(chosen)));
    }
    const auto began = std::chrono::steady_clock::now();
    OcrRun how;
    Result<ocr::TrackOutcome> outcome = ocr_track(work, false, how);
    if (cancel_.load()) return std::nullopt;
    if (!outcome) {
        log_line({LogLevel::Error, outcome.error().code, {}, outcome.error().text, false});
        log_msg(Msg::OcrTrackFailed, LogLevel::Error, "[OCR] ERROR: OCR failed for track {}", item.track.id);
        say("[OCR] Keeping original image-based subtitle");
        run.ocr_failures.push_back(std::format("{}, track {} ({})", item.track.source, item.track.id,
                                               item.track.lang.empty() ? "und" : item.track.lang));
        item.perform_ocr = false;
        return std::nullopt;
    }
    ocr_said(*outcome, std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
    run.ocr_debug_dirs[item.track.id] = outcome->debug_dir;

    // the image track itself is kept beside the text, as "Original"
    mux::PlanItem original = item;
    original.is_preserved = true;
    original.track.name = item.track.name.empty() ? "Original" : item.track.name + " (Original)";
    kept.push_back(std::move(original));
    // (what the pixel check counted, for the final audit)
    if (outcome->track.ocr_metadata) item.pixel_verification = outcome->track.ocr_metadata->pixel_verification;

    item.extracted_path = py::path_with_suffix(path, ".ass");
    item.track.codec_id = "S_TEXT/ASS";

    // The user's default OCR font: the styles are named with it already; here its file is put among the row's
    // font replacements, the one way a font of the fonts folder gets attached. A replacement the style editor
    // made for a style stands.
    const std::string font = py::strip(work.font_name ? *work.font_name : settings_.get_text("ocr.font_name"));
    if (font.empty()) return std::move(outcome->track);
    const std::optional<std::string> file = subtitles::find_font_file(font, where().fonts);
    if (!file) {
        log_msg(Msg::JobRowLeftOut, LogLevel::Warning,
                "[OCR] WARNING: Default OCR font '{}' not found in the fonts folder; output names it but cannot "
                "attach it.",
                font);
        return std::move(outcome->track);
    }
    std::vector<subtitles::FontReplacement> existing;
    if (set(item.font_replacements))
        if (auto parsed = subtitles::font_replacements_of(item.font_replacements)) existing = std::move(*parsed);
    std::vector<subtitles::FontReplacement> merged;
    std::string applied;
    for (const char *style : {"Default", "Top"}) {
        const auto own = std::find_if(existing.begin(), existing.end(),
                                      [&](const subtitles::FontReplacement &one) { return one.style == style; });
        if (own != existing.end()) {
            merged.push_back(*own);
            continue;
        }
        merged.push_back({style, font, font, *file});
        applied += (applied.empty() ? "" : ", ") + std::string(style);
    }
    for (const subtitles::FontReplacement &one : existing)
        if (one.style != "Default" && one.style != "Top") merged.push_back(one);
    item.font_replacements = subtitles::font_replacements_json(merged);
    if (!applied.empty())
        say(std::format("[OCR] Default font '{}' -> {} (attaching {})", font, applied, py::path_name(*file)));
    else
        say(std::format("[OCR] Default font '{}' overridden in Style Editor for all styles; not applied.", font));
    return std::move(outcome->track);
}

void Engine::image_track(JobRun &run, mux::PlanItem &item, bool pgs) {
    // (subtitles_step._shift_pgs_track, _shift_vobsub_track, _resolve_bitmap_delay, _lookup_frame_mapping)
    const std::string &source1 = run.job->sources.front().path;
    const std::string label = std::format("{} / track {} / {} / {}", item.track.source, item.track.id,
                                          pgs ? "PGS" : "VobSub", item.track.lang.empty() ? "und" : item.track.lang);
    const std::string path = *item.extracted_path;
    const std::string idx_path = py::path_with_suffix(path, ".idx");
    std::error_code ec;
    if (!pgs && !fs::exists(idx_path, ec)) {
        say(std::format("[BitmapShifter] {}: companion .idx not found at {} — falling back to mkvmerge --sync", label,
                        idx_path));
        return;
    }

    // ---- the delay, and where it comes from ----
    const std::optional<std::string> source_key =
        item.track.source == "External" ? item.sync_to : std::optional(item.track.source);
    double delay_ms = 0.0;
    std::string kind = "zero";
    const JobRun::VideoVerified *verified = nullptr;
    if (source_key && *source_key != "Source 1") {
        if (const auto found = run.video_verified.find(*source_key); found != run.video_verified.end()) {
            verified = &found->second;
            delay_ms = verified->corrected_delay_ms;
            kind = verified->fallback ? "vv-correlation-fallback" : "vv-frame";
        } else if (const auto raw = run.analysis.raw_delays.find(*source_key); raw != run.analysis.raw_delays.end()) {
            delay_ms = raw->second;
            kind = "correlation";
        } else if (const auto whole = run.analysis.delays.find(*source_key); whole != run.analysis.delays.end()) {
            delay_ms = static_cast<double>(whole->second.value);
            kind = "correlation";
        }
    }

    // ---- Source 1's video (looked at once in a job), and where the track's times belong on its frames ----
    if (!run.source1_properties) {
        run.source1_properties = media::detect_video_properties(source1, tool_path("ffprobe", true), mediainfo_path(),
                                                                tool_log_options(), &cancel_);
        if (cancel_.load()) return;
    }
    const std::optional<double> video_duration_ms =
        run.source1_properties->duration_ms > 0 ? std::optional(run.source1_properties->duration_ms) : std::nullopt;
    run.source1_clock.reset();
    if (const auto rate = media::frame_clock_rate(*run.source1_properties))
        run.source1_clock.emplace(rate->first, rate->second);
    const subtitles::FrameClock *clock = run.source1_clock ? &*run.source1_clock : nullptr;
    const subtitles::FrameGrid *grid = source1_grid(run, clock);
    if (cancel_.load()) return;
    std::optional<subtitles::FrameMapping> mapping;
    if (grid) {
        subtitles::FrameMapping found;
        found.source = found.target = grid;
        if (clock) found.fps = Rational(clock->num(), clock->den());
        found.whole_frame_delay = kind == "vv-frame";
        // a frame match that both videos' real frame times bear out gives the exact offset in frames
        const auto *target = dynamic_cast<const subtitles::FrameTable *>(grid);
        if (target && verified && !verified->fallback && run.analysis.raw_global_shift_ms == 0.0 &&
            verified->details.reason == "sliding-matched") {
            std::string source_video;
            for (const jobs::Source &source : run.job->sources)
                if (source.name == *source_key) source_video = source.path;
            const subtitles::FrameTable *source = source_video.empty() ? nullptr : job_frame_table(run, source_video);
            if (cancel_.load()) return;
            if (source) {
                std::vector<std::string> lines;
                const auto matched =
                    subtitles::matched_frame_range(*source, *target, verified->details, false, false, lines);
                say_all(lines);
                if (matched) {
                    found.source = source;
                    found.frame_offset = matched->frames;
                    found.whole_frame_delay = false;
                }
            }
        }
        mapping = found;
    }
    const bool audit = mapping && settings_.get_bool("subtitle.bitmap_frame_alignment_audit");
    say(std::format("[BitmapShifter] {}: delay = {:+.3f} ms ({}), frame_audit = {} {}", label, delay_ms, kind,
                    audit ? "True" : "False",
                    mapping ? std::format("(Source 1 grid: {})", mapping->target->label())
                            : std::string("(no Source 1 frame grid - plain rounding)")));

    JobRun::BitmapAudit result;
    result.track_label = label;
    result.format_tag = pgs ? "PGS" : "VobSub";
    result.delay_source_kind = kind;
    result.requested_delay_ms = delay_ms;
    if (mapping) result.target_fps = 1000.0 / mapping->target->frame_duration_ms();
    result.frame_alignment_audit_enabled = audit;
    const auto bytes_of = [](const std::string &file) -> std::optional<std::vector<uint8_t>> {
        std::ifstream in(file, std::ios::binary);
        if (!in) return std::nullopt;
        return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    const auto write = [](const std::string &file, std::span<const uint8_t> bytes) {
        std::ofstream out(file, std::ios::binary);
        out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return static_cast<bool>(out.flush());
    };
    const std::string folder = fs::path(path).parent_path().string();
    std::vector<std::string> lines;
    std::vector<subtitles::BitmapEvent> events;
    std::string out_path, done;
    if (pgs) {
        const auto raw = bytes_of(path);
        auto shifted = raw ? subtitles::shift_pgs(*raw, delay_ms, mapping ? &*mapping : nullptr, audit, true, &lines)
                           : Result<subtitles::PgsShift>(fail(Msg::FileUnreadable, path + " cannot be read"));
        out_path = py::path_join(folder, "bitmap_shifted_" + py::path_name(path));
        say_all(lines);
        if (!shifted || !write(out_path, shifted->data)) {
            say(std::format("[BitmapShifter] {}: shift failed ({}) — falling back to mkvmerge --sync", label,
                            shifted ? "the file could not be written" : shifted.error().text));
            return;
        }
        const subtitles::PgsSegments after = subtitles::walk_pgs_segments(shifted->data);
        for (const subtitles::PgsDisplayEvent &event : subtitles::extract_pgs_events(after.segments, shifted->data))
            events.push_back({static_cast<double>(event.start_pts_ticks) / subtitles::kPgsTicksPerMs,
                              event.end_pts_ticks
                                  ? std::optional(static_cast<double>(*event.end_pts_ticks) / subtitles::kPgsTicksPerMs)
                                  : std::nullopt,
                              std::format("pcs#{}", event.start_segment_index)});
        result.applied_delay_ms = shifted->applied_delay_ms;
        result.tier1 = subtitles::tier1_sanity(events, video_duration_ms, shifted->events_dropped);
        result.tier2 = shifted->tier2;
        done = std::format("shifted {} segment(s), dropped {} event(s)", shifted->segments_shifted,
                           shifted->events_dropped);
    } else {
        // only the .idx is written anew; the .sub goes along unchanged (mkvmerge takes the pictures' times from
        // the index)
        const auto idx = bytes_of(idx_path);
        const auto sub = bytes_of(path);
        if (!idx) {
            say(std::format("[BitmapShifter] {}: shift failed ({} cannot be read) — falling back to mkvmerge --sync",
                            label, idx_path));
            return;
        }
        const std::string idx_text(idx->begin(), idx->end()); // (bytes as they are: Python reads it as latin-1)
        const subtitles::VobSubShift shifted = subtitles::shift_vobsub(
            idx_text, mapping && sub ? std::optional<std::span<const uint8_t>>(*sub) : std::nullopt, delay_ms,
            mapping ? &*mapping : nullptr, audit, true, &lines);
        say_all(lines);
        const std::string stem = fs::path(path).stem().string();
        const std::string out_idx = py::path_join(folder, "bitmap_shifted_" + stem + ".idx");
        out_path = py::path_join(folder, "bitmap_shifted_" + stem + ".sub");
        const std::span<const uint8_t> new_idx(reinterpret_cast<const uint8_t *>(shifted.idx_text.data()),
                                               shifted.idx_text.size());
        if (!sub || !write(out_idx, new_idx) || !write(out_path, *sub)) {
            say(std::format("[BitmapShifter] {}: write failed ({}) — falling back to mkvmerge --sync", label,
                            sub ? "the files could not be written" : path + " cannot be read"));
            return;
        }
        const std::vector<subtitles::IdxTimestamp> entries = subtitles::parse_idx_timestamps(shifted.idx_text);
        const subtitles::IdxEndTimes ends =
            subtitles::infer_idx_end_times(entries, std::optional<std::span<const uint8_t>>(*sub));
        for (size_t i = 0; i < entries.size(); ++i)
            events.push_back(
                {static_cast<double>(entries[i].timestamp_ms),
                 i < ends.end_ms.size() ? std::optional(static_cast<double>(ends.end_ms[i])) : std::nullopt,
                 std::format("idx#{}", entries[i].index)});
        result.applied_delay_ms = shifted.applied_delay_ms;
        result.tier1 = subtitles::tier1_sanity(events, video_duration_ms, shifted.entries_dropped);
        result.tier2 = shifted.tier2;
        done =
            std::format("shifted {} entry(s), dropped {} entry(s)", shifted.entries_shifted, shifted.entries_dropped);
    }
    JobRun::first_seen(run.bitmap_audit_order, std::format("{}_t{}", item.track.source, item.track.id));
    const std::string audit_key = std::format("{}_t{}", item.track.source, item.track.id);
    // (with the debug setting on: every start and end, the frame it was meant for and the frame it is on)
    if (!run.debug.bitmap_timing.empty()) {
        const std::string report =
            py::path_join(run.debug.bitmap_timing, audit::bitmap_move_report_name(py::path_stem(source1), audit_key));
        std::error_code made;
        std::filesystem::create_directories(run.debug.bitmap_timing, made);
        std::ofstream file(report, std::ios::binary | std::ios::trunc);
        file << audit::bitmap_move_report(result);
        file.close();
        say(file ? "[BitmapShifter] Detail report: " + report
                 : "[BitmapShifter] Detail report write failed: " + report);
    }
    run.bitmap_audits[audit_key] = std::move(result);
    item.extracted_path = out_path;
    item.frame_adjusted = true; // (the delay is in the track: mkvmerge is told none)
    say(std::format("[BitmapShifter] {}: ✓ {}", label, done));
}

Engine::StepEnd Engine::subtitle_step(JobRun &run) {
    const std::string &source1 = run.job->sources.front().path;
    const bool any = std::any_of(run.items.begin(), run.items.end(), [](const mux::PlanItem &item) {
        return item.track.type == mux::TrackType::Subtitles;
    });
    // video-verified sync: every other source with subtitle rows is matched against Source 1's pictures first
    if (settings_.get_text("subtitle.sync_mode") == "video-verified") {
        video_verified_pass(run);
        if (cancel_.load()) return StepEnd{Status::Cancelled, false, Msg::JobStopped, {}};
    }
    // Source 1's video, looked at once: its length for the lines that outlast it, its frame rate for the grid
    std::optional<double> video_duration_ms;
    if (any) {
        if (!run.source1_properties) {
            run.source1_properties = media::detect_video_properties(source1, tool_path("ffprobe", true),
                                                                    mediainfo_path(), tool_log_options(), &cancel_);
            if (cancel_.load()) return StepEnd{Status::Cancelled, false, Msg::JobStopped, {}};
        }
        if (run.source1_properties->duration_ms > 0) video_duration_ms = run.source1_properties->duration_ms;
    }

    std::vector<mux::PlanItem> kept; // the image tracks kept beside their OCR'd text: added at the end
    for (mux::PlanItem &item : run.items) {
        if (item.track.type != mux::TrackType::Subtitles) continue;
        std::optional<subtitles::Data> read_by_ocr;
        if (item.perform_ocr && item.extracted_path) {
            read_by_ocr = ocr_row(run, item, kept);
            if (cancel_.load()) return StepEnd{Status::Cancelled, false, Msg::JobStopped, {}};
            if (!read_by_ocr) continue; // (the reading failed: the image track stays, moved by mkvmerge)
        }
        if (subtitle_row_passed_on(run, item)) {
            say(std::format("[Subtitles] Track {}: BYPASS mode - passing through unchanged for mkvmerge --sync",
                            item.track.id));
            say("[Subtitles]   (No OCR, style ops, stepping, or format conversion needed)");
            continue;
        }
        if (!item.extracted_path) continue;
        const std::string kind = ending(*item.extracted_path);
        if (kind == ".ass" || kind == ".ssa" || kind == ".srt" || kind == ".vtt" || read_by_ocr) {
            const auto done = subtitle_track(run, item, video_duration_ms, std::move(read_by_ocr));
            if (cancel_.load()) return StepEnd{Status::Cancelled, false, Msg::JobStopped, {}};
            if (!done) {
                say(std::format("[Subtitles] ERROR processing track {}: {}", item.track.id, done.error().text));
                return StepEnd{Status::Failed, false, Msg::JobStepFailed, done.error().text};
            }
        } else if (kind == ".sup" || kind == ".sub") {
            // an image track's delay is put into the track itself, in the app
            image_track(run, item, kind == ".sup");
            if (cancel_.load()) return StepEnd{Status::Cancelled, false, Msg::JobStopped, {}};
        } else {
            say(std::format("[Subtitles] Track {}: Bitmap format {} - using mkvmerge --sync for delay", item.track.id,
                            kind));
        }
    }
    // An image track kept beside its OCR'd text is a track of the output like any other: it is moved as an image
    // row of its own would be (in the app, on Source 1's frames, by the delay its source's subtitles get), or
    // left to mkvmerge where such a row would be. (The Python job adds it after the rows were gone through,
    // so mkvmerge always moved it. Fixed here, the maintainer, 2026-12-05.)
    for (mux::PlanItem &original : kept) {
        if (!original.extracted_path) continue;
        const std::string kind = py::lower_ascii(fs::path(*original.extracted_path).extension().string());
        if (kind != ".sup" && kind != ".sub") continue;
        mux::PlanItem as_row = original; // (the row without what was ticked for the text)
        as_row.perform_ocr = as_row.convert_to_ass = as_row.rescale = false;
        as_row.size_multiplier = 1.0;
        as_row.style_patch.clear();
        as_row.font_replacements.clear();
        as_row.script_edits.clear();
        if (subtitle_row_passed_on(run, as_row)) continue;
        image_track(run, original, kind == ".sup");
        if (cancel_.load()) return StepEnd{Status::Cancelled, false, Msg::JobStopped, {}};
    }
    run.items.insert(run.items.end(), std::make_move_iterator(kept.begin()), std::make_move_iterator(kept.end()));

    // ---- the check (StepValidator.validate_subtitles): a row converted to ASS is ASS; every row has its file ----
    std::string errors;
    std::error_code ec;
    for (const mux::PlanItem &item : run.items) {
        if (item.track.type != mux::TrackType::Subtitles || item.is_preserved || !item.extracted_path) continue;
        const std::string kind = ending(*item.extracted_path);
        if (item.perform_ocr && kind != ".srt" && kind != ".ass" && kind != ".ssa")
            errors += std::format("\nOCR track '{}' has wrong extension: {}", item.track.name, kind);
        if (item.convert_to_ass && kind != ".ass" && kind != ".ssa")
            errors += std::format("\nASS conversion failed for '{}': file is {}", item.track.name, kind);
        if (!fs::exists(*item.extracted_path, ec)) errors += "\nSubtitle file missing: " + *item.extracted_path;
    }
    if (!errors.empty())
        return StepEnd{Status::Failed, true, Msg::JobStepFailed, "Subtitle processing validation failed:" + errors};
    return {};
}

} // namespace vsg
