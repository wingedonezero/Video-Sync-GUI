// The steps of a merge after the analysis, the audio step apart
// (audio_step.cpp): the extraction (the tracks the layout names taken out of
// their files, each row made a plan item), the attachments (the fonts of the
// sources chosen for it), the plan made mkvmerge's options, and the merge
// itself (mkvmerge run, the output put in its place); each with its check.
//
// A port of the Python app's vsg_core/orchestrator/steps/extract_step.py
// (ExtractStep), attachments_step.py (AttachmentsStep), mux_step.py
// (MuxStep), of their checks in orchestrator/validation.py (StepValidator),
// and of the end of a job in vsg_core/pipeline.py (JobPipeline.run_job: the
// options file, mkvmerge, the output moved to its place). The log lines are
// the Python app's. What the steps call is in src/media and src/mux; here
// is the order of the calls and what a row of the layout becomes.

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>

#include "base/log.h"
#include "base/pyjson.h"
#include "base/pytext.h"
#include "engine/engine.h"
#include "engine/job_run.h"
#include "media/mkv_info.h"
#include "media/run_tool.h"
#include "media/track_list.h"
#include "mux/attachments.h"
#include "mux/extract.h"
#include "mux/options.h"
#include "subtitles/editor.h"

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

Engine::StepEnd Engine::attachments_step(JobRun &run) {
    // (AttachmentsStep, and the app's own rules for which of the files are attached and under which names:
    // mux/attachments.h)
    struct Found {
        std::string path, name, source;
    };
    std::vector<Found> found;
    const mux::ExtractTools tools = extract_tools();
    for (const std::string &name : run.attachment_sources) {
        const auto source = std::find_if(run.job->sources.begin(), run.job->sources.end(),
                                         [&](const jobs::Source &one) { return one.name == name; });
        if (source == run.job->sources.end()) continue;
        say(std::format("Extracting attachments from {}...", name));
        auto taken = mux::extract_attachments(source->path, run.temp, tools, name, tool_log_options(), &cancel_);
        if (cancel_.load()) return StepEnd{Status::Cancelled, false, Msg::JobStopped, {}};
        // (a step that fails is passed over by the job: it goes on without these fonts)
        if (!taken) return StepEnd{Status::Failed, false, Msg::JobStepFailed, taken.error().text};
        for (const std::string &path : *taken) {
            // the name the attachment had in its source: what follows "<source>_att_<its number>_" of the work file's
            std::string own = py::path_name(path);
            const std::string prefix = name + "_att_";
            if (own.starts_with(prefix)) {
                const size_t after = own.find('_', prefix.size());
                if (after != std::string::npos) own = own.substr(after + 1);
            }
            found.push_back({path, own, name});
        }
    }

    // the fonts folder keeps what it has not got yet (the app's own; not in the Python job)
    if (settings_.get_bool("fonts.add_from_jobs") && !found.empty()) {
        std::vector<std::string> taken;
        for (const Found &one : found) taken.push_back(one.path);
        keep_job_fonts(taken);
    }

    // ---- the font files the rows' font replacements name (the style editor's Fonts tab), copied into the work
    // folder and attached too. (The Python step gathers them in a set, whose order is not fixed: here by name.) ----
    std::vector<std::string> files;
    for (const mux::PlanItem &item : run.items) {
        if (item.font_replacements.empty()) continue;
        const auto fonts = subtitles::font_replacements_of(item.font_replacements);
        if (!fonts) continue;
        for (const subtitles::FontReplacement &one : *fonts)
            if (one.font_file_path && !one.font_file_path->empty() &&
                std::find(files.begin(), files.end(), *one.font_file_path) == files.end())
                files.push_back(*one.font_file_path);
    }
    std::error_code ec;
    if (!files.empty()) {
        std::sort(files.begin(), files.end());
        say(std::format("[Font] Copying {} replacement font(s)...", files.size()));
        const std::string folder = py::path_join(run.temp, "replacement_fonts");
        fs::create_directories(folder, ec);
        int64_t copied = 0;
        for (const std::string &file : files) {
            if (!fs::exists(file, ec)) {
                log_msg(Msg::JobRowLeftOut, LogLevel::Warning, "[Font] WARNING: Font file not found: {}", file);
                continue;
            }
            const std::string copy = py::path_join(folder, py::path_name(file));
            fs::copy_file(file, copy, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                log_msg(Msg::JobRowLeftOut, LogLevel::Warning, "[Font] WARNING: Failed to copy {}: {}",
                        py::path_name(file), ec.message());
                continue;
            }
            found.push_back({copy, py::path_name(file), "the replacement fonts"});
            ++copied;
            say("[Font] Copied: " + py::path_name(file));
        }
        if (copied) say(std::format("[Font] Added {} replacement font(s) to attachments.", copied));
    }
    if (found.empty()) return {};

    // ---- which of them are attached, and under which names ----
    std::vector<mux::FontCandidate> candidates;
    for (const Found &one : found) {
        mux::FontCandidate font;
        font.path = one.path;
        font.name = one.name;
        font.source = one.source;
        font.sha256 = sha256_of(one.path);
        const auto size = fs::file_size(one.path, ec);
        font.bytes = ec ? 0 : static_cast<int64_t>(size);
        // the font by its own names (a file that is no font has none, and is never taken for another's twin)
        if (const subtitles::FontNames names = subtitles::read_font_names(one.path); names.is_valid) {
            font.faces.push_back(py::lower(names.family_name) + "|" + py::lower(names.subfamily));
            font.font = names.subfamily.empty() ? names.family_name : names.family_name + " " + names.subfamily;
        }
        candidates.push_back(std::move(font));
    }
    const mux::AttachmentPlan plan = mux::plan_attachments(candidates);
    for (const std::string &line : plan.log) {
        if (line.find("WARNING") != std::string::npos)
            log_msg(Msg::FontSameInTwoFiles, LogLevel::Warning, "{}", line);
        else
            say(line);
    }
    // each under its name in a folder of its own: mkvmerge attaches a file under the name it has
    const std::string folder = py::path_join(run.temp, "attachments");
    fs::create_directories(folder, ec);
    for (const mux::Attached &one : plan.attached) {
        const std::string placed = py::path_join(folder, one.name);
        fs::rename(candidates[one.candidate].path, placed, ec);
        if (ec) {
            fs::copy_file(candidates[one.candidate].path, placed, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                log_msg(Msg::JobRowLeftOut, LogLevel::Warning, "[Attachments] WARNING: {} could not be made ready: {}",
                        one.name, ec.message());
                continue;
            }
        }
        run.attachments.push_back(placed);
    }
    run.same_fonts = plan.same_font;
    return {};
}

Engine::StepEnd Engine::plan_step(JobRun &run) {
    // ---- the plan made mkvmerge's options (MuxStep) ----
    mux::MergePlan plan;
    plan.items = run.items;
    for (const auto &[source, delay] : run.analysis.delays)
        plan.delays.source_delays_ms[source] = static_cast<double>(delay.value);
    plan.delays.raw_source_delays_ms = run.analysis.raw_delays;
    plan.delays.global_shift = run.analysis.global_shift;
    plan.attachments = run.attachments;
    plan.chapters_xml = run.chapters_xml;
    plan.subtitle_delays_ms = run.subtitle_delays_ms; // (video-verified sync: a source's delay for its subtitles)
    mux::MuxSettings settings;
    settings.apply_dialog_norm_gain = settings_.get_bool("mux.apply_dialog_norm_gain");
    settings.disable_track_statistics_tags = settings_.get_bool("mux.disable_track_statistics_tags");
    settings.disable_header_compression = settings_.get_bool("mux.disable_header_compression");
    auto options = mux::build_mkvmerge_options(plan, settings);
    if (!options) return StepEnd{Status::Failed, false, Msg::JobStepFailed, options.error().text};
    run.tokens = std::move(options->tokens);

    // ---- the check: every file the options name is there (StepValidator.validate_mux) ----
    const auto unfit = [](std::string why) {
        return StepEnd{Status::Failed, true, Msg::JobStepFailed, std::move(why)};
    };
    if (run.tokens.empty()) return unfit("Merge planning failed: No mkvmerge command tokens generated");
    std::string missing;
    std::error_code ec;
    bool in_parens = false;
    for (size_t i = 0; i < run.tokens.size(); ++i) {
        const std::string &token = run.tokens[i];
        if (token == "(" || token == ")") {
            in_parens = token == "(";
            continue;
        }
        const bool named = i > 0 && (run.tokens[i - 1] == "--chapters" || run.tokens[i - 1] == "--attach-file");
        if ((named || in_parens) && !fs::exists(token, ec))
            missing += "\n  - Input file missing from mux command: " + token;
    }
    if (!missing.empty()) return unfit("Merge planning validation failed:" + missing);
    return {};
}

Engine::StepEnd Engine::merge_output(JobRun &run, const std::string &folder) {
    // (JobPipeline.run_job, from its step 8: these failures are the job's own, said without a phase)
    const auto failed = [](std::string why) {
        return StepEnd{Status::Failed, true, Msg::JobStepFailed, std::move(why)};
    };
    const std::string name = py::path_name(run.job->sources.front().path);
    const std::string final_path = py::path_join(folder, name);
    const std::string merged = py::path_join(run.temp, "temp_" + name);
    run.tokens.insert(run.tokens.begin(), {"--output", merged});

    // ---- mkvmerge's options, as a file ----
    const std::string options_path = py::path_join(run.temp, "opts.json");
    {
        std::ofstream file(options_path, std::ios::binary);
        file << mux::options_file_text(run.tokens);
        if (!file.flush())
            return failed(std::format("Failed to write mkvmerge options file: {}", std::strerror(errno)));
    }
    if (settings_.get_bool("log.show_options_json")) {
        py::JsonWriter json(false);
        json.open('[');
        for (const std::string &token : run.tokens) json.item(), json.text(token);
        json.close(']');
        say("--- mkvmerge options (json) ---\n" + json.out + "\n-------------------------------");
    }
    if (settings_.get_bool("log.show_options_pretty")) {
        std::string pretty;
        for (const std::string &token : run.tokens) pretty += (pretty.empty() ? "" : " \\\n  ") + token;
        say("--- mkvmerge options (pretty) ---\n" + pretty + "\n-------------------------------");
    }

    // ---- the merge ----
    const auto ran = media::run_tool({extract_tools().mkvmerge, "@" + options_path}, tool_log_options(), &cancel_);
    if (cancel_.load()) return StepEnd{Status::Cancelled, false, Msg::JobStopped, {}};
    if (!ran) return failed("mkvmerge execution failed.");

    // ---- the output in its place (an older file of that name is replaced) ----
    std::error_code ec;
    fs::rename(merged, final_path, ec);
    if (ec) {
        // (another disk: copied, then the copy in the work folder removed)
        fs::copy_file(merged, final_path, fs::copy_options::overwrite_existing, ec);
        if (ec) return failed(std::format("The output could not be moved to {}: {}", final_path, ec.message()));
        fs::remove(merged, ec);
    }
    run.output = final_path;
    say(std::format("[SUCCESS] Output file created: {}", final_path));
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
    plan.attachments = run.attachments;
    plan.tokens = run.tokens;
    plan.chapters_xml = run.chapters_xml;
    plan.chapter_source_requested = run.chapter_outcome.requested;
    plan.chapter_source_used = run.chapter_outcome.actual;
    plan.chapter_source_reason = run.chapter_outcome.reason;
    for (const auto &[source, edl] : run.stepping_edls)
        plan.stepping_edls.push_back({source, edl, run.stepping_corrections.contains(source)});
    plan.stepping_issues = run.stepping_issues;
    return plan;
}

} // namespace vsg
