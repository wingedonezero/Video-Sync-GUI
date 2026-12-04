// The steps of a merge after the analysis. So far: the extraction (the
// tracks the layout names taken out of their files, each row made a plan
// item) and the check after it.
//
// A port of the Python app's vsg_core/orchestrator/steps/extract_step.py
// (ExtractStep) and of the extraction's check in orchestrator/validation.py
// (StepValidator.validate_extraction). The log lines are the Python app's.
// What the step calls is in src/media and src/mux; here is the order of the
// calls and what a row of the layout becomes.

#include <algorithm>
#include <filesystem>
#include <format>
#include <map>

#include "base/log.h"
#include "base/pytext.h"
#include "engine/engine.h"
#include "engine/job_run.h"
#include "media/mkv_info.h"
#include "media/run_tool.h"
#include "media/track_list.h"
#include "mux/extract.h"

namespace vsg {

namespace fs = std::filesystem;

namespace {

void say(std::string text) {
    log_line({LogLevel::Info, Msg::None, {}, std::move(text), false});
}

mux::TrackType type_of(const std::string &name) {
    return name == "audio"       ? mux::TrackType::Audio
           : name == "subtitles" ? mux::TrackType::Subtitles
                                 : mux::TrackType::Video;
}

// A list of ids as Python prints a list: "[0, 1, 4]".
std::string python_list(const std::vector<int64_t> &ids) {
    std::string out = "[";
    for (size_t i = 0; i < ids.size(); ++i) out += (i ? ", " : "") + std::to_string(ids[i]);
    return out + "]";
}

} // namespace

Engine::StepEnd Engine::extraction_step(JobRun &run) {
    const auto failed = [](std::string why) {
        return StepEnd{Status::Failed, false, Msg::JobStepFailed, std::move(why)};
    };
    const auto stopped = [] { return StepEnd{Status::Cancelled, false, Msg::JobStopped, {}}; };
    const jobs::Job &job = *run.job;
    const media::ToolLogOptions log = tool_log_options();
    const mux::ExtractTools tools = extract_tools();

    // ---- pictures are taken from Source 1 only: such a row of another source is left out ----
    std::vector<jobs::LayoutItem> rows;
    for (jobs::LayoutItem &row : run.layout) {
        if (row.type == "video" && row.source != "Source 1") {
            log_msg(Msg::JobRowLeftOut, LogLevel::Warning,
                    "[WARNING] Skipping video track from {} (ID {}). Video is only allowed from Source 1.", row.source,
                    row.id);
            continue;
        }
        rows.push_back(std::move(row));
    }
    run.layout = std::move(rows);

    // ---- every source's container delays ----
    say("--- Reading Container Delays from Source Files ---");
    for (const jobs::Source &source : job.sources) {
        const auto info = media::read_mkv_info(tools.mkvmerge, source.path, log, &cancel_);
        if (cancel_.load()) return stopped();
        if (!info) continue; // (a file mkvmerge cannot list has no delays: the Python step passes over it)
        say(std::format("[Container Delays] Reading delays from {}:", source.name));
        // Source 1's audio is given relative to its pictures
        Ms video{0};
        if (source.name == "Source 1")
            for (const media::MkvTrack &track : info->tracks)
                if (track.type == "video") {
                    video = track.container_delay;
                    break;
                }
        std::map<int64_t, Ms> delays;
        bool any = false;
        for (const media::MkvTrack &track : info->tracks) {
            const Ms delay = track.container_delay;
            const Ms kept = source.name == "Source 1" && track.type == "audio" ? delay - video : delay;
            delays[track.id] = kept;
            any = any || kept.value != 0;
            if (delay.value != 0 && (track.type == "audio" || track.type == "video")) {
                std::string line = std::format("  Track {} ({}", track.id, track.type);
                if (track.language != "und") line += ", " + track.language;
                if (!track.track_name.empty()) line += ", '" + track.track_name + "'";
                say(line + std::format("): {:+.1f}ms", static_cast<double>(delay.value)));
            }
        }
        run.container_delays[source.name] = std::move(delays);
        if (!any) say("  All tracks have zero container delay");
    }

    // ---- every source's pictures: the shape they are shown in ----
    say("--- Reading Aspect Ratios from Source Files ---");
    std::map<std::string, std::map<int64_t, std::string>> shapes;
    for (const jobs::Source &source : job.sources) {
        const auto printed = media::run_tool(
            {tool_path("ffprobe", true), "-v", "error", "-show_streams", "-of", "json", source.path}, log, &cancel_);
        if (cancel_.load()) return stopped();
        if (!printed || printed->empty()) continue;
        const auto streams = media::parse_ffprobe_streams(*printed);
        if (!streams) {
            log_msg(Msg::JobRowLeftOut, LogLevel::Warning, "[WARNING] Could not parse ffprobe output for {}",
                    source.name);
            shapes[source.name] = {};
            continue;
        }
        for (const media::FfprobeStream &stream : *streams) {
            if (stream.codec_type != "video" || !stream.display_aspect_ratio || stream.display_aspect_ratio->empty())
                continue;
            // (ffprobe's stream number is taken for mkvmerge's track id: the Python step's rule)
            shapes[source.name][stream.index] = *stream.display_aspect_ratio;
            say(std::format("[{}] Video track {} aspect ratio: {}", source.name, stream.index,
                            *stream.display_aspect_ratio));
        }
    }

    // ---- the tracks taken out of their files ----
    std::map<std::pair<std::string, int64_t>, mux::ExtractedTrack> taken;
    for (const jobs::Source &source : job.sources) {
        std::vector<int64_t> ids;
        for (const jobs::LayoutItem &row : run.layout)
            if (row.source == source.name) ids.push_back(row.id);
        if (ids.empty()) continue;
        say(std::format("Preparing to extract {} track(s) from {}...", ids.size(), source.name));
        say(std::format("  [DEBUG] Source file: {}", source.path));
        say(std::format("  [DEBUG] Track IDs: {}", python_list(ids)));
        auto extracted = mux::extract_tracks(source.path, run.temp, tools, source.name, ids, log, &cancel_);
        if (cancel_.load()) return stopped();
        if (!extracted) return failed(extracted.error().text);
        for (mux::ExtractedTrack &track : *extracted) {
            const auto key = std::make_pair(source.name, track.id);
            taken[key] = std::move(track);
        }
    }

    // ---- every row of the layout a plan item ----
    std::error_code ec;
    for (const jobs::LayoutItem &row : run.layout) {
        mux::PlanItem item;
        if (row.source == "External") {
            // a subtitle file that is in no source: a copy of it in the work folder
            const std::string copy = py::path_join(run.temp, py::path_name(row.original_path));
            fs::copy_file(row.original_path, copy, fs::copy_options::overwrite_existing, ec);
            if (ec)
                return failed(
                    std::format("{} could not be copied into the work folder: {}", row.original_path, ec.message()));
            item.track = {"External", 0, mux::TrackType::Subtitles, row.codec_id, row.lang.empty() ? "und" : row.lang,
                          row.name};
            item.extracted_path = copy;
        } else {
            const auto found = taken.find({row.source, row.id});
            if (found == taken.end()) {
                log_msg(Msg::JobRowLeftOut, LogLevel::Warning,
                        "[WARNING] Could not find extracted file for {}_{}. Skipping.", row.source, row.id);
                continue;
            }
            const mux::ExtractedTrack &track = found->second;
            item.track = {
                row.source, track.id, type_of(track.type), track.codec_id, track.lang.empty() ? "und" : track.lang,
                track.name};
            item.extracted_path = track.path;
            if (const auto of_source = run.container_delays.find(row.source); of_source != run.container_delays.end())
                if (const auto delay = of_source->second.find(track.id); delay != of_source->second.end())
                    item.container_delay_ms = static_cast<double>(delay->second.value);
            if (item.track.type == mux::TrackType::Video)
                if (const auto of_source = shapes.find(row.source); of_source != shapes.end())
                    if (const auto shape = of_source->second.find(track.id); shape != of_source->second.end())
                        item.aspect_ratio = shape->second;
        }
        item.is_default = row.is_default;
        item.is_forced_display = row.is_forced_display;
        item.apply_track_name = row.apply_track_name;
        item.perform_ocr = row.perform_ocr;
        item.convert_to_ass = row.convert_to_ass;
        item.convert_to_flac = row.convert_to_flac;
        item.rescale = row.rescale;
        item.size_multiplier = row.size_multiplier == 0.0 ? 1.0 : row.size_multiplier; // (none given: 1)
        item.style_patch = row.style_patch;
        item.font_replacements = row.font_replacements;
        item.script_edits = row.script_edits; // (not the Python app's: the plan, "Fixed here")
        item.sync_to = row.sync_to;
        item.custom_lang = row.custom_lang;
        item.custom_name = row.custom_name;
        item.is_generated = row.is_generated;
        item.source_track_id = row.source_track_id;
        item.filter_config = row.filter_config;
        item.original_style_list = row.original_style_list;
        run.items.push_back(std::move(item));
    }

    // ---- a signs track: a copy of the track it is made of (its lines are chosen in the subtitle step) ----
    say("--- Processing Generated Tracks ---");
    std::vector<size_t> lost;
    int64_t copies = 0;
    for (size_t at = 0; at < run.items.size(); ++at) {
        mux::PlanItem &item = run.items[at];
        if (!item.is_generated) continue;
        say(std::format("[Generated Track] Preparing track from {} Track {}...", item.track.source,
                        item.source_track_id ? std::to_string(*item.source_track_id) : std::string("None")));
        // the track it is made of, as it was taken out: with it in the output the signs track has its delay and its
        // "Sync to"; alone, its own file is that track's
        const mux::PlanItem *made_of = nullptr;
        for (const mux::PlanItem &other : run.items)
            if (!other.is_generated && other.track.source == item.track.source && item.source_track_id &&
                other.track.id == *item.source_track_id) {
                made_of = &other;
                break;
            }
        std::optional<std::string> from = item.extracted_path;
        if (!made_of) {
            say("  Source track not in pipeline - using generated track's own extraction");
        } else {
            item.container_delay_ms = made_of->container_delay_ms;
            item.sync_to = made_of->sync_to;
            if (item.container_delay_ms != 0 || item.sync_to)
                say(std::format("  Inherited - Container delay: {}ms, Sync to: {}",
                                static_cast<int64_t>(item.container_delay_ms), item.sync_to.value_or("None")));
            from = made_of->extracted_path;
        }
        const std::string label = !item.custom_name.empty() ? item.custom_name : item.track.name;
        if (!from || !fs::exists(*from, ec)) {
            log_msg(Msg::JobRowLeftOut, LogLevel::Error, "[ERROR] Source file not found for generated track: {}",
                    from.value_or("None"));
            log_msg(Msg::JobRowLeftOut, LogLevel::Error, "[ERROR] Removing generated track '{}' from pipeline", label);
            lost.push_back(at);
            continue;
        }
        // (the Python step names the copy with an object's address; here the copies of a job are counted)
        const fs::path source(*from);
        std::string ending = source.extension().string();
        if (!ending.empty()) ending.erase(0, 1);
        const std::string name = std::format("{}_generated_{}.{}", source.stem().string(), ++copies, ending);
        const std::string copy = py::path_join(run.temp, name);
        fs::copy_file(source, copy, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            log_msg(Msg::JobRowLeftOut, LogLevel::Error, "[ERROR] Failed to prepare generated track: {}", ec.message());
            log_msg(Msg::JobRowLeftOut, LogLevel::Error, "[ERROR] Removing generated track '{}' from pipeline", label);
            lost.push_back(at);
            continue;
        }
        item.extracted_path = copy;
        say(std::format("  ✓ Copied source to: {}", name));
        say("  Style filtering will be applied in subtitles step");
    }
    if (!lost.empty()) {
        log_msg(Msg::JobRowLeftOut, LogLevel::Warning,
                "[WARNING] Removing {} generated track(s) that failed processing", lost.size());
        for (auto at = lost.rbegin(); at != lost.rend(); ++at)
            run.items.erase(run.items.begin() + static_cast<long>(*at));
    }

    // ---- the check: every row has its file (StepValidator.validate_extraction) ----
    const auto unfit = [](std::string why) {
        return StepEnd{Status::Failed, true, Msg::JobStepFailed, std::move(why)};
    };
    if (run.items.empty())
        return unfit("Extraction failed: No tracks extracted. Check that mkvextract completed successfully.");
    const size_t expected = run.layout.size();
    const size_t actual = static_cast<size_t>(std::count_if(
        run.items.begin(), run.items.end(), [](const mux::PlanItem &item) { return !item.is_preserved; }));
    if (actual < expected)
        return unfit(
            std::format("Extraction incomplete: Expected {} tracks, got {}. Some tracks may have failed to extract.",
                        expected, actual));
    for (const mux::PlanItem &item : run.items)
        if (!item.extracted_path || !fs::exists(*item.extracted_path, ec))
            return unfit(
                std::format("Extraction failed: Track file missing at {}", item.extracted_path.value_or("None")));
    return {};
}

EventJobPlan Engine::plan_event(const JobRun &run, const std::string &step) const {
    EventJobPlan plan;
    plan.name = py::path_name(run.job->sources.front().path);
    plan.step = step;
    plan.work_folder = run.temp;
    plan.global_shift = run.analysis.global_shift;
    for (const auto &[source, delay] : run.analysis.delays) plan.delays.emplace_back(source, delay);
    for (const auto &[source, delays] : run.container_delays)
        plan.container_delays.emplace_back(source, std::vector<std::pair<int64_t, Ms>>(delays.begin(), delays.end()));
    plan.items = run.items;
    plan.audio_results = run.audio_results;
    plan.flac_conversions = run.flac_conversions;
    plan.flac_conversion_skips = run.flac_conversion_skips;
    plan.flac_conversion_failures = run.flac_conversion_failures;
    plan.passthrough_cut_failures = run.passthrough_cut_failures;
    plan.passthrough_warnings = run.passthrough_warnings;
    return plan;
}

} // namespace vsg
