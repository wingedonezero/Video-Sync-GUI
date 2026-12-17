// The analysis of a queue of jobs: the queue walked top to bottom, each
// job's shell (its folder, its log, the tools checked, its temp folder), and
// the analysis step itself.
//
// A port of the Python app's vsg_qt/worker/runner.py (JobWorker.run: the
// jobs one after another), vsg_core/pipeline.py (JobPipeline.run_job, for a
// job that is only analysed), vsg_core/orchestrator/pipeline.py (the temp
// folder, the analysis phase and its check) and
// vsg_core/orchestrator/steps/analysis_step.py (AnalysisStep). The log lines
// are the Python app's. What the step calls is in src/analysis; here is only
// the order of the calls.
//
// Not carried over yet, each waiting for the part of the app it belongs to:
// the layout (which tracks are merged: with none, no source "gives audio",
// so no global shift is needed and a stepped source keeps its usual delay),
// the per-source choices (which track to correlate, source separation), the
// audit trail, the batch report.

#include <chrono>
#include <cmath>
#include <filesystem>
#include <map>

#include "analysis/global_shift.h"
#include "analysis/tracks.h"
#include "base/log.h"
#include "base/pytext.h"
#include "base/zip.h"
#include "engine/engine.h"
#include "engine/job_run.h"
#include "engine/text.h"
#include "jobs/discover.h"
#include "media/mkv_info.h"
#include "media/tools.h"
#include "stepping/data_io.h"

namespace vsg {

namespace {

void say(std::string text) {
    log_line({LogLevel::Info, Msg::None, {}, std::move(text), false});
}

// A line the Python app starts with an empty one.
void say_after_gap(std::string text) {
    say("");
    say(std::move(text));
}

void log_notes(std::vector<analysis::Note> &notes) {
    for (analysis::Note &note : notes) log_line({note.level, note.code, {}, std::move(note.text), false});
    notes.clear();
}

double ms(Ms value) {
    return static_cast<double>(value.value);
}

// Where a job writes, under the output folder: a batch's jobs into one
// folder named after the folder their Source 1 files are in; a job added
// alone into a folder of its own, named after its Source 1 file. (The
// Python app gives a batch its folder and puts a single job's files
// straight into the output folder, where the files of two single jobs mix.)
std::string job_folder(const std::string &output, bool batch, const std::string &source1) {
    std::error_code ec;
    const std::filesystem::path file = std::filesystem::absolute(source1, ec);
    std::string name = batch ? file.parent_path().filename().string() : py::path_stem(source1);
    if (name.empty()) name = batch ? "batch" : "job";
    return output + "/" + name;
}

} // namespace

Status Engine::analyze(const std::vector<QueueEntry> &queue) {
    begin();
    return finish("analyze", run_queue(queue));
}

Status Engine::analyze_sources(const std::vector<std::string> &paths) {
    begin();
    Result<jobs::Found> found = jobs::discover_jobs(paths);
    if (!found) {
        log_error(found.error());
        return finish("analyze", Status::Failed);
    }
    for (const Error &note : found->left_out) log_line({LogLevel::Warning, note.code, {}, note.text, false});
    jobs::sort_for_queue(found->jobs);
    if (found->jobs.empty()) {
        log_msg(Msg::JobFailed, LogLevel::Error, "No valid jobs found.");
        return finish("analyze", Status::Failed);
    }
    return finish("analyze", run_queue({QueueEntry{found->batch, std::move(found->jobs)}}));
}

Status Engine::merge(const std::vector<QueueEntry> &queue, const std::string &stop_after, bool skip_unconfigured,
                     const std::string &ocr_answers) {
    begin();
    merge_ocr_answers_ = ocr_answers;
    return finish("merge", run_queue(queue, &stop_after, skip_unconfigured));
}

Status Engine::merge_sources(const std::vector<std::string> &paths, const std::string &stop_after,
                             const std::string &ocr_answers) {
    begin();
    merge_ocr_answers_ = ocr_answers;
    Result<jobs::Found> found = jobs::discover_jobs(paths);
    if (!found) {
        log_error(found.error());
        return finish("merge", Status::Failed);
    }
    for (const Error &note : found->left_out) log_line({LogLevel::Warning, note.code, {}, note.text, false});
    jobs::sort_for_queue(found->jobs);
    if (found->jobs.empty()) {
        log_msg(Msg::JobFailed, LogLevel::Error, "No valid jobs found.");
        return finish("merge", Status::Failed);
    }
    return finish("merge", run_queue({QueueEntry{found->batch, std::move(found->jobs)}}, &stop_after));
}

Status Engine::run_queue(const std::vector<QueueEntry> &queue, const std::string *merge, bool skip_unconfigured) {
    // a merge that passes over the jobs that were never set up (the Python queue window's way: it hands its
    // worker the configured jobs only): they are not counted among the jobs to run
    std::vector<std::vector<bool>> passed_over(queue.size());
    std::vector<std::vector<std::string>> passed_why(queue.size()); // (a layout that is there and cannot be read)
    int64_t total = 0;
    for (size_t e = 0; e < queue.size(); ++e)
        for (const jobs::Job &job : queue[e].jobs) {
            bool skip = false;
            std::string why;
            if (merge && skip_unconfigured && !job.sources.empty()) {
                const auto saved = jobs::load_layout(layouts_folder(), jobs::job_id(job));
                skip = !saved || !*saved;
                if (!saved) why = saved.error().text;
            }
            passed_over[e].push_back(skip);
            passed_why[e].push_back(std::move(why));
            total += skip ? 0 : 1;
        }
    int64_t number = 0, analyzed = 0, failed = 0, noted = 0, damaged = 0;
    bool stopped = false;
    for (size_t e = 0; e < queue.size() && !stopped; ++e) {
        int64_t ran_of_batch = 0;
        std::string batch_folder; // where the batch's first job put its output
        for (size_t j = 0; j < queue[e].jobs.size(); ++j) {
            if (passed_over[e][j]) {
                EventJobFinished skipped;
                skipped.entry = static_cast<int64_t>(e);
                skipped.job = static_cast<int64_t>(j);
                skipped.name = py::path_name(queue[e].jobs[j].sources.front().path);
                skipped.status = "Skipped";
                skipped.error = passed_why[e][j].empty()
                                    ? "Not configured: the job has no layout."
                                    : "Not configured: its saved layout cannot be read: " + passed_why[e][j];
                send(skipped);
                continue;
            }
            ++number;
            if (cancel_.load()) {
                log_msg(Msg::JobStopped, LogLevel::Warning, "[WORKER] Cancelled by user, stopping at job {}/{}", number,
                        total);
                stopped = true;
                break;
            }
            const jobs::Job &job = queue[e].jobs[j];
            if (job.sources.empty() || job.sources.front().name != "Source 1") {
                log_msg(Msg::JobFailed, LogLevel::Error, "[FATAL WORKER ERROR] Job {} is missing 'Source 1'. Skipping.",
                        number);
                ++failed;
                continue;
            }
            const EventJobFinished done =
                run_job(queue[e], static_cast<int64_t>(e), static_cast<int64_t>(j), number, total, merge);
            send(done);
            if (++ran_of_batch == 1 && !done.output.empty()) batch_folder = done.folder;
            if (done.status == "Analyzed" || done.status == "Partial" || done.status == "Merged") ++analyzed;
            if (!done.notes.empty()) ++noted;
            if (done.damaged_tracks > 0) ++damaged;
            if (done.status == "Failed") ++failed;
            if (done.status == "Stopped") {
                stopped = true;
                break;
            }
        }
        // a batch's debug folders, each zipped into one file once its jobs are through (DebugOutputManager.
        // finalize_batch: more than one job; a job added alone keeps its folders open)
        if (merge && queue[e].batch && ran_of_batch > 1 && !batch_folder.empty()) archive_debug(batch_folder);
        // a batch's logs, zipped into one file once its jobs are through (the Python window's "Archive logs to
        // a zip file on batch completion": more than one job, and the first one has an output)
        if (merge && queue[e].batch && ran_of_batch > 1 && !batch_folder.empty() &&
            settings_.get_bool("log.archive_logs"))
            archive_logs(static_cast<int64_t>(e), batch_folder);
    }
    say_after_gap("--- Batch Summary ---");
    say(std::format("  - Successful jobs: {}", analyzed));
    say(std::format("  - Jobs with notes: {}", noted));
    if (damaged > 0) say(std::format("  - Jobs with a damaged track: {}", damaged));
    say(std::format("  - Failed jobs: {}", failed));
    if (stopped) say(std::format("  - Not run (stopped): {}", total - analyzed - failed));
    return stopped ? Status::Cancelled : failed > 0 ? Status::Failed : Status::Ok;
}

void Engine::archive_debug(const std::string &folder) {
    // (reporting/debug_manager.py: finalize_batch, _zip_debug_feature)
    namespace fs = std::filesystem;
    const std::string root = py::path_join(folder, "debug");
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return;
    say(std::format("[DebugManager] Archiving debug outputs in {}", root));
    // the folders the debug settings ask for, in the Python manager's order
    const std::pair<const char *, const char *> features[] = {{"ocr_debug", "ocr.debug_output"},
                                                              {"frame_audit", "video_verified.frame_audit"},
                                                              {"sliding_verify", "video_verified.debug_report"},
                                                              {"bitmap_timing", "subtitle.bitmap_timing_debug_report"}};
    for (const auto &[name, setting] : features) {
        if (!settings_.get_bool(setting)) continue;
        const std::string feature = py::path_join(root, name);
        if (!fs::is_directory(feature, ec)) continue;
        std::vector<ZipEntry> files;
        for (fs::recursive_directory_iterator it(feature, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec))
                files.push_back({it->path().lexically_relative(feature).generic_string(), it->path().string()});
        if (files.empty()) {
            // (a folder is made for every job before it is known whether the job writes into it)
            say(std::format("[DebugManager] {}/ has no files, skipping archive", name));
            fs::remove_all(feature, ec);
            continue;
        }
        std::sort(files.begin(), files.end(), [](const ZipEntry &a, const ZipEntry &b) { return a.name < b.name; });
        const std::string zip = py::path_join(root, std::string(name) + ".zip");
        if (const auto written = write_zip(zip, files); !written) {
            // (the folder stays when it could not be zipped)
            log_line({LogLevel::Error,
                      written.error().code,
                      {},
                      std::format("[DebugManager] ERROR: Failed to archive {}/: {}", name, written.error().text),
                      false});
            continue;
        }
        fs::remove_all(feature, ec);
        say(std::format("[DebugManager] Created archive: {}.zip", name));
    }
    say("[DebugManager] Debug output archiving complete");
}

void Engine::archive_logs(int64_t entry, const std::string &folder) {
    // (MainController._archive_logs_for_batch)
    say(std::format("--- Archiving logs in {} ---", folder));
    std::vector<ZipEntry> logs;
    std::error_code ec;
    for (const auto &file : std::filesystem::directory_iterator(folder, ec))
        if (file.is_regular_file(ec) && file.path().extension() == ".log")
            logs.push_back({file.path().filename().string(), file.path().string()});
    if (logs.empty()) {
        say("No log files found to archive.");
        return;
    }
    std::sort(logs.begin(), logs.end(), [](const ZipEntry &a, const ZipEntry &b) { return a.name < b.name; });
    const std::string zip = py::path_join(folder, py::path_name(folder) + ".zip");
    if (const auto written = write_zip(zip, logs); !written) {
        log_line({LogLevel::Error,
                  written.error().code,
                  {},
                  "[ERROR] Failed to archive logs: " + written.error().text,
                  false});
        return;
    }
    EventLogsArchived archived{entry, folder, zip, {}};
    for (const ZipEntry &log : logs) {
        std::filesystem::remove(log.path, ec);
        archived.files.push_back(log.name);
    }
    say("Successfully created log archive: " + zip);
    send(archived);
}

EventJobFinished Engine::run_job(const QueueEntry &entry, int64_t entry_at, int64_t job_at, int64_t number,
                                 int64_t total, const std::string *merge) {
    const jobs::Job &job = entry.jobs[static_cast<size_t>(job_at)];
    const std::string &source1 = job.sources.front().path;
    EventJobFinished done;
    done.entry = entry_at;
    done.job = job_at;
    done.name = py::path_name(source1);
    done.status = "Failed";
    const auto fail = [&done](Msg code, std::string text) {
        log_line({LogLevel::Error, code, {}, text, false});
        done.error = std::move(text);
    };
    // how the job ended, said by the job itself: inside its own log file when it has one (the queue said it after
    // the file was closed, so the file never held it)
    const auto summary = [&] {
        say(std::format("--- Job Summary for {}: {} ---", done.name, py::upper_ascii(done.status)));
    };

    // ---- the job's folder and its own log ----
    const Folders folders = where();
    done.folder = job_folder(folders.output, entry.batch, source1);
    std::error_code ec;
    std::filesystem::create_directories(done.folder, ec);
    if (ec) {
        fail(Msg::JobFolderFailed,
             std::format("The job's folder could not be made: {}: {}", done.folder, ec.message()));
        summary();
        return done;
    }
    done.log_file = done.folder + "/" + py::path_stem(source1) + ".log";
    // (a run that keeps everything in a file of the user's choosing has that file as its log)
    const bool own_log = !results_to_file_;
    if (own_log) {
        if (auto opened = log_open_job_files(done.log_file, "", true); !opened) {
            fail(Msg::JobFolderFailed, opened.error().text);
            summary();
            return done;
        }
    }
    send(EventJobStarted{entry_at, job_at, number, total, done.name, done.folder, done.log_file});
    send(EventProgress{std::format("Processing {}/{}: {}", number, total, done.name), 0.0});
    std::string temp;       // the job's work folder, gone when the job ends
    bool keep_temp = false; // (a merge that was asked to end after a step: what the step left is to be looked at)
    const auto close = [&] {
        if (!temp.empty() && !keep_temp) std::filesystem::remove_all(temp, ec);
        // (a debug folder is made by what writes into it: a job that wrote nothing has none to point at)
        if (!done.debug_folder.empty() && !std::filesystem::is_directory(done.debug_folder, ec))
            done.debug_folder.clear();
        say("=== Job Finished ===");
        summary();
        if (own_log) log_close_job_files();
    };

    // ---- the programs every job needs ----
    struct Needed {
        const char *name;
        bool bundled;
    };
    std::vector<media::ToolInfo> ffmpeg_tools;
    for (const Needed &tool : {Needed{"ffmpeg", true}, Needed{"ffprobe", true}, Needed{"mkvmerge", false},
                               Needed{"mkvextract", false}, Needed{"mkvpropedit", false}}) {
        media::ToolInfo found =
            media::find_tool(tool.name, settings_.get_text(std::string("tools.") + tool.name), tool.bundled);
        if (!found.found) {
            fail(Msg::JobToolMissing, std::format("[ERROR] Required tool '{}' not found in PATH.", tool.name));
            close();
            return done;
        }
        if (tool.bundled) ffmpeg_tools.push_back(std::move(found));
    }
    say(std::format("=== Starting Job: {} ===", done.name));
    for (const media::ToolInfo &tool : ffmpeg_tools) {
        // the build alone, as the Python app writes it (tool_version): of
        // "ffmpeg version n9.0.2-9-gcfc00ad114d Copyright ..." the third word
        const std::vector<std::string> words = py::split(tool.version);
        const std::string build = words.size() >= 3 && words[1] == "version" ? words[2]
                                  : tool.version.empty()                     ? "unknown version"
                                                                             : tool.version;
        say(std::format("[Tools] {}: {} ({})", tool.name, tool.path, build));
    }

    // ---- a merge is made by the job's layout: a job that was never set up has none ----
    JobRun run;
    run.job = &job;
    if (merge) {
        auto saved = jobs::load_layout(layouts_folder(), jobs::job_id(job));
        if (!saved) log_line({LogLevel::Warning, saved.error().code, {}, saved.error().text, false});
        if (!saved || !*saved) {
            fail(Msg::JobNoLayout, "[ERROR] Manual layout required for merge.");
            done.error = "Manual layout required for merge.";
            close();
            return done;
        }
        // (the rows in the user's order, as the Python queue hands them to the job)
        run.layout = (*saved)->enhanced_layout;
        std::stable_sort(run.layout.begin(), run.layout.end(),
                         [](const jobs::LayoutItem &a, const jobs::LayoutItem &b) {
                             return a.user_order_index < b.user_order_index;
                         });
        run.attachment_sources = (*saved)->attachment_sources;
        run.chapter_source = (*saved)->chapter_source;

        // ---- what a job is not started for (neither is the Python job's: see the plan, "The job after the
        // analysis") ----
        const bool whole = merge->empty() || (*merge != "extract" && *merge != "audio");
        // the output takes Source 1's file name: never over one of the job's own sources
        const std::string output = py::path_join(done.folder, done.name);
        for (const jobs::Source &source : job.sources) {
            if (!whole || !std::filesystem::exists(output, ec) || !std::filesystem::equivalent(output, source.path, ec))
                continue;
            fail(Msg::JobOutputIsSource,
                 std::format("[ERROR] The output file would replace {} of this job ({}). Choose another output "
                             "folder.",
                             source.name, output));
            done.error = std::format("The output file would replace {} of this job.", source.name);
            close();
            return done;
        }
    }

    // ---- the job's work folder ----
    const auto now =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    temp = std::format("{}/orch_{}_{}", folders.temp, py::path_stem(source1), now);
    std::filesystem::create_directories(temp, ec);
    if (ec) {
        const std::string why = std::format("The job's work folder could not be made: {}: {}", temp, ec.message());
        temp.clear();
        fail(Msg::JobFolderFailed, "[FATAL ERROR] Job failed: " + why);
        done.error = why;
        close();
        return done;
    }

    // ---- the analysis ----
    say("--- Analysis Phase ---");
    send(EventProgress{"analysis", 0.10});
    StepOutcome step = analysis_step(job, run.layout, temp, merge != nullptr);
    if (step.status == Status::Cancelled) {
        log_msg(Msg::JobStopped, LogLevel::Warning, "[STOPPED] The job was stopped.");
        done.status = "Stopped";
        close();
        return done;
    }
    if (step.status == Status::Failed) {
        log_line({LogLevel::Error, step.code, {}, "[FATAL] Analysis phase failed: " + step.error, false});
        done.error = "Analysis phase failed: " + step.error;
        log_line({LogLevel::Error, Msg::JobFailed, {}, "[FATAL ERROR] Job failed: " + done.error, false});
        close();
        return done;
    }
    // (StepValidator.validate_analysis: a merge needs a delay for every source; no delay may be beyond an hour)
    if (merge)
        for (const jobs::Source &source : job.sources) {
            if (source.name == "Source 1" || step.delays.contains(source.name)) continue;
            done.error = std::format(
                "Analysis incomplete: No delay calculated for {}. Audio correlation may have failed.", source.name);
            log_line({LogLevel::Error, Msg::JobFailed, {}, "[FATAL] Analysis validation failed: " + done.error, false});
            log_line({LogLevel::Error, Msg::JobFailed, {}, "[FATAL ERROR] Job failed: " + done.error, false});
            close();
            return done;
        }
    for (const auto &[source, delay] : step.delays) {
        if (delay.value >= -3600000 && delay.value <= 3600000) continue;
        done.error = std::format("Unreasonable delay for {}: {}ms. This likely indicates an analysis error.", source,
                                 delay.value);
        log_line({LogLevel::Error, Msg::JobFailed, {}, "[FATAL] Analysis validation failed: " + done.error, false});
        log_line({LogLevel::Error, Msg::JobFailed, {}, "[FATAL ERROR] Job failed: " + done.error, false});
        close();
        return done;
    }
    say("[Validation] Analysis phase validated successfully.");
    if (!merge) {
        // (said twice in the Python app: by the step runner, and by the job)
        say("--- Analysis Complete (No Merge) ---");
        say("--- Analysis Complete (No Merge) ---");
        send(EventProgress{"analysis", 1.0});
    }

    done.status = merge ? "Partial" : "Analyzed";
    for (const auto &[source, delay] : step.delays) done.delays.push_back({source, delay, step.raw_delays[source]});
    done.global_shift = step.global_shift;
    done.raw_global_shift_ms = step.raw_global_shift_ms;
    for (const StepOutcome::SteppingPlan &plan : step.stepping_plans)
        done.stepping_noted.push_back(
            {plan.source, plan.track_id, plan.subs_only, plan.valid_clusters, py::path_name(plan.data_path)});
    done.stepping_sources = step.stepping_sources; // (kept: the final audit counts them)
    done.stepping_detected_disabled = std::move(step.stepping_detected_disabled);
    done.stepping_detected_separated = std::move(step.stepping_detected_separated);
    done.sync_stability = std::move(step.stability);
    // what wants a look (the Python app gathers the same in its batch report: the jobs with steps, the jobs whose delay
    // varies)
    for (const std::string &source : done.stepping_sources)
        done.notes.push_back(std::format("{}: delays in steps (stepping correction is on)", source));
    for (const std::string &source : done.stepping_detected_disabled)
        done.notes.push_back(std::format("{}: delays in steps, and stepping correction is off", source));
    for (const std::string &source : done.stepping_detected_separated)
        done.notes.push_back(std::format("{}: delays in steps; a separated source is not corrected", source));
    for (const analysis::SyncStability &stability : done.sync_stability) {
        if (!stability.variance_detected) continue;
        done.notes.push_back(
            stability.is_stepping
                ? std::format("{}: the delay varies inside its steps (by up to {:.3f} ms)", stability.source,
                              stability.max_variance_ms)
                : std::format("{}: the delay varies between windows (by up to {:.3f} ms, {} window(s) stand out)",
                              stability.source, stability.max_variance_ms, stability.outlier_count));
    }
    if (!merge) {
        close();
        return done;
    }

    // ---- the steps of a merge, each with its check (merge.cpp) ----
    run.temp = temp;
    // ---- the job's debug folder (reporting/debug_manager.py): where each debug setting's output would go. The
    // Python manager makes every folder here, used or not, and so leaves empty ones behind (an ocr_debug folder
    // for a job with no OCR). Here a folder is made by the step that writes into it, when it writes. ----
    run.debug = audit::debug_folders(
        done.folder, source1, entry.batch,
        {settings_.get_bool("ocr.debug_output"), settings_.get_bool("video_verified.frame_audit"),
         settings_.get_bool("video_verified.debug_report"), settings_.get_bool("subtitle.bitmap_timing_debug_report")});
    if (!run.debug.ocr.empty() || !run.debug.frame_audit.empty() || !run.debug.sliding_verify.empty() ||
        !run.debug.bitmap_timing.empty())
        done.debug_folder = run.debug.root;
    run.analysis = std::move(step);
    // a step that failed, or was stopped: the job's end. phase: the step's name in the Python job's lines
    const auto ended = [&](const StepEnd &end, const std::string &phase) {
        if (end.status == Status::Ok) return false;
        if (end.status == Status::Cancelled) {
            log_msg(Msg::JobStopped, LogLevel::Warning, "[STOPPED] The job was stopped.");
            done.status = "Stopped";
        } else {
            done.status = "Failed";
            if (end.check) {
                done.error = end.error;
                log_line({LogLevel::Error,
                          end.code,
                          {},
                          std::format("[FATAL] {} validation failed: {}", phase, end.error),
                          false});
            } else {
                done.error = std::format("{} phase failed: {}", phase, end.error);
                log_line({LogLevel::Error, end.code, {}, "[FATAL] " + done.error, false});
            }
            log_line({LogLevel::Error, Msg::JobFailed, {}, "[FATAL ERROR] Job failed: " + done.error, false});
        }
        close();
        return true;
    };
    // the job ends after this step when that was asked for: its work folder stays
    const auto last = [&](const std::string &name) {
        done.reached = name;
        if (*merge != name) return false;
        EventJobPlan plan = plan_event(run, name);
        plan.entry = entry_at, plan.job = job_at;
        send(std::move(plan));
        keep_temp = true;
        say(std::format("[Stopped after {}] The job's work folder is kept: {}", name, temp));
        close();
        return true;
    };

    say("--- Extraction Phase ---");
    send(EventProgress{"extract", 0.40});
    if (ended(extraction_step(run), "Extraction")) return done;
    say("[Validation] Extraction phase validated successfully.");
    if (last("extract")) return done;

    say("--- Audio Processing Phase ---");
    send(EventProgress{"audio", 0.45});
    if (ended(audio_step(run), "Audio processing")) return done;
    say("[Validation] Audio processing phase validated successfully.");
    // what stepping correction did, and what of it wants a look (the Python app's batch report lists the same)
    for (const auto &[source, edl] : run.stepping_edls)
        done.notes.push_back(run.stepping_corrections.contains(source)
                                 ? std::format("{}: stepping corrected in {} parts; each corrected track has its "
                                               "original kept beside it",
                                               source, edl.size())
                                 : std::format("{}: its subtitles are moved in {} parts (none of its audio is in the "
                                               "output)",
                                               source, edl.size()));
    for (const SteppingIssue &issue : run.stepping_issues)
        done.notes.push_back(
            std::format("stepping correction, {} ({}): {}", issue.source, issue.severity, issue.message));
    if (last("audio")) return done;

    // ---- the subtitle step (subtitle_step.cpp) ----
    say("--- Subtitle Processing Phase ---");
    // (the Python job has no mark of its own for this step, the chapters or the audit: its bar stands at the
    // audio's 45 % through all of the subtitles. A front end that names the step would name the wrong one.)
    send(EventProgress{"subtitles", 0.50});
    if (ended(subtitle_step(run), "Subtitle processing")) return done;
    say("[Validation] Subtitle processing phase validated successfully.");
    if (last("subtitles")) return done;

    // ---- the chapters (chapters_step.cpp): never the end of a job ----
    say("--- Chapters Phase ---");
    send(EventProgress{"chapters", 0.58});
    chapters_step(run);
    if (cancel_.load()) {
        if (ended(StepEnd{Status::Cancelled, false, Msg::JobStopped, {}}, "Chapters")) return done;
    }
    say("[Validation] Chapters phase completed.");
    if (run.chapter_outcome.fallback())
        done.notes.push_back(std::format("chapters: those of {} were asked for, those of {} are used ({})",
                                         run.chapter_outcome.requested, run.chapter_outcome.actual,
                                         run.chapter_outcome.reason));
    if (last("chapters")) return done;

    say("--- Attachments Phase ---");
    send(EventProgress{"attachments", 0.60});
    if (const StepEnd end = attachments_step(run); end.status == Status::Cancelled) {
        if (ended(end, "Attachments")) return done;
    } else if (end.status == Status::Failed) {
        // (a failure here does not end the job: it goes on without the fonts)
        log_msg(end.code, LogLevel::Warning, "[WARNING] Attachments phase had issues (non-fatal): {}", end.error);
    } else {
        say("[Validation] Attachments phase completed.");
    }
    if (last("attachments")) return done;

    say("--- Merge Planning Phase ---");
    send(EventProgress{"plan", 0.75});
    if (ended(plan_step(run), "Merge planning")) return done;
    say("[Validation] Merge planning phase validated successfully.");
    if (last("plan")) return done;
    send(EventProgress{"merge", 0.80});

    // ---- the merge itself (JobPipeline.run_job: its failures are the job's, said without a phase) ----
    if (const StepEnd end = merge_output(run, done.folder); end.status == Status::Cancelled) {
        if (ended(end, "Merge")) return done;
    } else if (end.status == Status::Failed) {
        done.status = "Failed";
        done.error = end.error;
        log_line({LogLevel::Error, end.code, {}, "[FATAL ERROR] Job failed: " + done.error, false});
        close();
        return done;
    }

    done.output = run.output;
    // ---- the final audit (audit_step.cpp): it changes nothing and never ends a job ----
    send(EventProgress{"final audit", 0.90});
    const audit::Outcome audited = audit_step(run);
    if (cancel_.load()) {
        if (ended(StepEnd{Status::Cancelled, false, Msg::JobStopped, {}}, "Final audit")) return done;
    }
    done.audited = audited.read;
    done.audit_issues = audited.issues;
    done.audit_not_built = audited.not_built;
    if (!audited.read) done.notes.push_back("the output was not checked: its track list could not be read back");
    for (const audit::Issue &issue : audited.issues) {
        done.notes.push_back(std::format("final audit, {}: {}", issue.auditor, issue.message));
        if (issue.severity == "error") ++done.damaged_tracks;
    }
    // (what the audit's stepping check found is the correction's note as well, as in the Python job's result)
    for (const audit::SteppingNote &note : audited.stepping_notes)
        done.notes.push_back(std::format("stepping correction, {} ({}): {}", note.source, note.severity, note.message));
    if (!audited.not_built.empty()) {
        // (the checks that are not built yet: said, never passed over in silence)
        std::string names;
        for (const std::string &label : audited.not_built) names += (names.empty() ? "" : "; ") + label;
        log_msg(Msg::JobStepNotBuilt, LogLevel::Warning,
                "[Audit] {} of the final audit's {} checks are not built in this app yet: {}", audited.not_built.size(),
                audit::checks().size(), names);
        done.notes.push_back(std::format("final audit: {} of its {} checks are not built yet", audited.not_built.size(),
                                         audit::checks().size()));
    }

    done.status = "Merged";
    done.reached.clear();
    done.flac_conversions = run.flac_conversions;
    done.flac_conversion_skips = run.flac_conversion_skips;
    done.flac_conversion_failures = run.flac_conversion_failures;
    for (const std::string &track : run.flac_conversion_skips) done.notes.push_back("not made a FLAC: " + track);
    for (const std::string &track : run.flac_conversion_failures)
        done.notes.push_back("FLAC failed, the original is kept: " + track);
    for (const std::string &track : run.passthrough_cut_failures)
        done.notes.push_back("not cut by the app, left to mkvmerge: " + track);
    for (const std::string &track : run.ocr_failures)
        done.notes.push_back("OCR failed, the image track is kept: " + track);
    EventJobPlan plan = plan_event(run, "merge");
    plan.entry = entry_at, plan.job = job_at;
    send(std::move(plan));
    send(EventProgress{"merge", 1.0});
    close();
    return done;
}

Engine::StepOutcome Engine::analysis_step(const jobs::Job &job, const std::vector<jobs::LayoutItem> &rows,
                                          const std::string &temp, bool merging) {
    StepOutcome out;
    const auto failed = [&out](Msg code, std::string why) {
        out.status = Status::Failed;
        out.code = code;
        out.error = std::move(why);
        return out;
    };
    const std::string &source1 = job.sources.front().path;
    const std::string mkvmerge = tool_path("mkvmerge", false);
    // which tracks are merged (none for a job that is only analysed): what the global shift and a stepped source
    // need of the layout
    std::vector<analysis::LayoutItem> layout;
    for (const jobs::LayoutItem &row : rows) layout.push_back({row.source, row.type});
    // What the job's set-up says of its sources, when it has one: which audio track of a source is measured, and
    // whether the two are separated first (jobs/setup.h; the Python job is handed these with its layout).
    std::vector<jobs::SourceSettings> source_settings;
    if (auto saved = jobs::load_layout(layouts_folder(), jobs::job_id(job)); saved && *saved) {
        source_settings = (*saved)->source_settings;
    } else if (!saved) {
        log_line({LogLevel::Warning, saved.error().code, {}, saved.error().text, false});
    }
    const auto settings_of = [&](const std::string &source) {
        for (const jobs::SourceSettings &one : source_settings)
            if (one.source == source) return one;
        return jobs::SourceSettings{};
    };
    const std::optional<int64_t> correlation_ref_track = settings_of("Source 1").correlation_ref_track;
    std::map<std::pair<std::string, int64_t>, std::vector<float>>
        separated_refs; // Source 1 separated, by file and track

    // ---- Part 1: is a global shift required? ----
    const std::string sync_mode = settings_.get_text("analysis.sync_mode");
    bool has_secondary_audio = false;
    for (const analysis::LayoutItem &item : layout)
        has_secondary_audio = has_secondary_audio || (item.type == "audio" && item.source != "Source 1");
    say(std::string(60, '='));
    say(std::format("=== TIMING SYNC MODE: {} ===", py::upper_ascii(sync_mode)));
    say(std::string(60, '='));
    bool shift_required = false;
    if (sync_mode == "allow_negative") {
        say("[SYNC MODE] Negative delays are ALLOWED (no global shift).");
        say("[SYNC MODE] Source 1 remains reference (delay = 0).");
        say("[SYNC MODE] Secondary sources can have negative delays.");
    } else {
        shift_required = has_secondary_audio;
        if (shift_required) {
            say("[SYNC MODE] Positive-only mode - global shift will eliminate negative delays.");
            say("[SYNC MODE] All tracks will be shifted to be non-negative.");
        } else {
            say("[SYNC MODE] Positive-only mode (but no secondary audio detected).");
            say("[SYNC MODE] Global shift will not be applied (subtitle-only exception).");
        }
    }

    // Only Source 1: nothing to measure.
    if (job.sources.size() == 1) {
        say("--- Analysis Phase: Skipped (Remux-only mode - no sync sources) ---");
        return out;
    }

    // ---- Step 1: Source 1's container delays, and the track of it that is analysed ----
    say("--- Getting Source 1 Container Delays for Analysis ---");
    // The analysis languages as three-letter codes ("en" is "eng"), for every
    // place a track is looked for by its language. (The Python app translates
    // a two-letter code only where the track to decode is looked for and
    // compares it as typed where the track is chosen: with "en" it could
    // choose one track and decode another. Fixed here, maintainer 2026-12-02.)
    const std::string lang_source1 = analysis::normalize_lang(settings_.get_text("analysis.lang_source1")).value_or("");
    const std::string lang_others = analysis::normalize_lang(settings_.get_text("analysis.lang_others")).value_or("");
    const Result<media::MkvInfo> info1 = media::read_mkv_info(mkvmerge, source1, tool_log_options(), &cancel_);
    if (cancel_.load()) return (out.status = Status::Cancelled, out);
    std::optional<analysis::ContainerDelayInfo> container;
    Ms source1_audio_delay{0}, source1_video_delay{0};
    if (info1) {
        analysis::ContainerDelays delays = analysis::container_delay_info(*info1, "Source 1");
        log_notes(delays.log);
        container = delays.info;
        source1_video_delay = container->video_delay;
        std::vector<media::MkvTrack> audio;
        for (const media::MkvTrack &track : info1->tracks)
            if (track.type == "audio") audio.push_back(track);
        analysis::TrackChoice choice =
            analysis::select_audio_track(audio, lang_source1, correlation_ref_track, "Source 1");
        log_notes(choice.log);
        if (choice.track) {
            source1_audio_delay = container->audio_delay(choice.track->track_id);
            out.source1_audio_delay = source1_audio_delay;
            if (source1_audio_delay.value != 0)
                say(std::format("[Container Delay] Audio track {} relative delay (audio relative to video): {:+.1f}ms. "
                                "This will be added to all "
                                "correlation results.",
                                choice.track->track_id, ms(source1_audio_delay)));
        }
    } else {
        say(std::format("[WARN] Could not extract stream info from {}", source1));
    }

    // ---- Step 2: every other source against Source 1 ----
    const bool videodiff_mode = settings_.get_text("analysis.correlation_method") == "VideoDiff";
    say_after_gap(videodiff_mode ? "--- Running VideoDiff (Frame Matching) Analysis ---"
                                 : "--- Running Audio Correlation Analysis ---");

    std::map<std::string, std::string> sources; // by name, as the Python app sorts them
    for (const jobs::Source &source : job.sources) sources[source.name] = source.path;
    for (const auto &[key, file] : sources) {
        if (key == "Source 1") continue;
        if (cancel_.load()) return (out.status = Status::Cancelled, out);
        say_after_gap(std::format("[Analyzing {}]", key));

        // ---- by the pictures ----
        if (videodiff_mode) {
            std::optional<EventVideoDiff> measured;
            Error error;
            const Status status = videodiff_pair(source1, file, measured, error);
            if (status == Status::Cancelled) return (out.status = Status::Cancelled, out);
            if (status == Status::Failed || !measured) return failed(error.code, error.text);
            const analysis::VideoDiffResult &result = measured->result;
            analysis::DelayChain chain =
                analysis::calculate_delay_chain(result.offset, result.raw_offset_ms, source1_video_delay, key);
            log_notes(chain.log);
            say(std::format("[VideoDiff] Confidence: {} (inliers: {}/{}, residual: {:.1f}ms)", result.confidence,
                            result.inlier_count, result.matched_frames, result.mean_residual_ms));
            if (result.speed_drift_detected)
                say("[VideoDiff] WARNING: Speed drift detected between sources. The offset is valid but timing may "
                    "drift over the video duration.");
            out.delays[key] = chain.final_delay;
            out.raw_delays[key] = chain.final_raw_ms;
            continue;
        }

        // ---- by the audio ----
        const jobs::SourceSettings own = settings_of(key);
        // the reference track chosen for the job, said again for every source
        if (correlation_ref_track && info1) {
            std::vector<media::MkvTrack> audio1;
            for (const media::MkvTrack &track : info1->tracks)
                if (track.type == "audio") audio1.push_back(track);
            if (*correlation_ref_track >= 0 && static_cast<size_t>(*correlation_ref_track) < audio1.size())
                say(std::format("[Source 1] Selected (explicit): {}",
                                analysis::format_track_details(audio1[static_cast<size_t>(*correlation_ref_track)],
                                                               static_cast<size_t>(*correlation_ref_track))));
            else
                say(std::format("[Source 1] WARNING: Invalid track index {}, using previously selected track",
                                *correlation_ref_track));
        }
        // separated when the source's own settings ask for it, and a separation mode is set
        const bool separated =
            settings_.get_text("analysis.source_separation_mode") != "none" && own.use_source_separation;
        const std::string delay_mode = settings_.get_text(separated ? "analysis.delay_selection_mode_source_separated"
                                                                    : "analysis.delay_selection_mode");
        say(separated ? "[Analysis Config] Source separation enabled - using:"
                      : "[Analysis Config] Standard mode - using:");
        say(std::format("  Correlation: {}",
                        settings_.get_text(separated ? "analysis.correlation_method_source_separated"
                                                     : "analysis.correlation_method")));
        say(std::format("  Delay Mode: {}", delay_mode));

        const Result<media::MkvInfo> info = media::read_mkv_info(mkvmerge, file, tool_log_options(), &cancel_);
        if (cancel_.load()) return (out.status = Status::Cancelled, out);
        if (!info) {
            log_msg(Msg::AnalysisSourceSkipped, LogLevel::Warning, "[WARN] Could not get stream info for {}. Skipping.",
                    key);
            continue;
        }
        std::vector<media::MkvTrack> audio;
        for (const media::MkvTrack &track : info->tracks)
            if (track.type == "audio") audio.push_back(track);
        if (audio.empty()) {
            log_msg(Msg::AnalysisSourceSkipped, LogLevel::Warning, "[WARN] No audio tracks found in {}. Skipping.",
                    key);
            continue;
        }
        // the track the source's settings name, or the one of the analysis language
        analysis::TrackChoice target = analysis::select_audio_track(
            audio, own.correlation_source_track ? std::string() : lang_others, own.correlation_source_track, key);
        log_notes(target.log);
        if (!target.track) {
            log_msg(Msg::AnalysisSourceSkipped, LogLevel::Warning,
                    "[WARN] No suitable audio track found in {} for analysis. Skipping.", key);
            continue;
        }
        out.correlation_track_ids[key] = target.track->track_id; // (for the final audit)

        // the streams to decode: Source 1's the one chosen for the job (taken as given, as in the Python app: one
        // the file has not fails at the decode) or the one of its language; the other source's the one just chosen
        const std::optional<std::string> ref_lang = analysis::normalize_lang(lang_source1);
        std::optional<int64_t> ref_index = correlation_ref_track;
        if (ref_index) {
            say(std::format("Using explicit reference track index: {}", *ref_index));
        } else if (const auto found =
                       info1 ? analysis::audio_stream_for(*info1, ref_lang.value_or("")) : std::nullopt) {
            ref_index = static_cast<int64_t>(found->first);
        }
        say(std::format("Using explicit target track index: {}", target.track->track_index));
        if (!ref_index) return failed(Msg::JobFailed, "Could not locate required audio streams for correlation.");
        out.source1_ref_index = ref_index;
        say(std::format("Selected streams: REF ({}, index={}), {} (explicit track {}, index={})",
                        correlation_ref_track ? std::format("explicit track {}", *correlation_ref_track)
                                              : std::format("lang='{}'", ref_lang.value_or("first")),
                        *ref_index, py::upper_ascii(key), target.track->track_index, target.track->track_index));

        PairWork work;
        work.ref_path = source1;
        work.ref_stream = *ref_index;
        work.separated_ref = &separated_refs[{source1, *ref_index}];
        work.tgt_path = file;
        work.tgt_stream = static_cast<int64_t>(target.track->track_index);
        work.role = key;
        work.separate = separated;
        work.step_lines = true;
        const bool stepping_enabled = settings_.get_bool("analysis.stepping_enabled");
        work.after_diagnosis =
            [&](const analysis::Diagnosis &diagnosis,
                std::span<const analysis::WindowResult> results) -> std::optional<std::pair<Ms, double>> {
            // a source whose delays come in steps (AnalysisStep._handle_stepping)
            if (diagnosis.kind != analysis::DiagnosisKind::Stepping) return std::nullopt;
            bool gives_audio = false;
            for (const analysis::LayoutItem &item : layout)
                gives_audio = gives_audio || (item.type == "audio" && item.source == key);
            if (stepping_enabled && !separated) {
                out.stepping_sources.push_back(key);
                if (!gives_audio) {
                    say(std::format("[Stepping Detected] Found stepping in {}", key));
                    say("[Stepping] No audio tracks from this source are being merged");
                    say(std::format("[Stepping] Using delay_selection_mode='{}' instead of first segment (stepping "
                                    "correction won't run)",
                                    delay_mode));
                    return std::nullopt;
                }
                // With audio of this source in the output its delay is that of its first part, and the
                // correction puts the later parts right. (The Python step asks for it twice, once rounded and
                // once not, and each asking writes its lines.)
                analysis::DelaySettings first_settings;
                first_settings.min_accepted_pct = settings_.get_number("analysis.min_accepted_pct");
                first_settings.first_stable_early_pct = settings_.get_number("analysis.first_stable_early_pct");
                first_settings.early_cluster_early_pct = settings_.get_number("analysis.early_cluster_early_pct");
                first_settings.early_cluster_min_presence_pct =
                    settings_.get_number("analysis.early_cluster_min_presence_pct");
                analysis::FirstStable first = analysis::find_first_stable_segment_delay(results, first_settings);
                log_notes(first.log);
                if (!first.rounded || !first.raw) return std::nullopt;
                say(std::format("[Stepping Detected] Found stepping in {}", key));
                say(std::format("[Stepping Override] Using first segment's delay: {:+d}ms (raw: {:.3f}ms)",
                                *first.rounded, *first.raw));
                say(std::format(
                    "[Stepping Override] This delay will be used for ALL tracks (audio + subtitles) from {}", key));
                say("[Stepping Override] Stepping correction will be applied to audio tracks during processing");
                say(std::format("{} delay determined: {:+d} ms (first segment, stepping corrected).",
                                py::capitalize_ascii(key), *first.rounded));
                return std::pair(Ms(*first.rounded), *first.raw);
            } else if (separated) {
                out.stepping_detected_separated.push_back(key);
                say(std::format("[Stepping Detected] Found stepping in {}", key));
                say("[Stepping Disabled] Source separation is enabled - stepping correction is unreliable on separated "
                    "stems");
                say("[Stepping Disabled] Separated stems have different waveform characteristics that break stepping "
                    "detection");
                say(std::format("[Stepping Disabled] Using delay_selection_mode='{}' instead", delay_mode));
            } else {
                out.stepping_detected_disabled.push_back(key);
                say(std::format("[Stepping Detected] Found stepping in {}", key));
                say("[Stepping Disabled] Stepping correction is disabled - timing may be inconsistent");
                say("[Recommendation] Enable 'Stepping Correction' in settings if you want automatic correction");
                say("[Manual Review] You should manually review this file's sync quality");
            }
            return std::nullopt;
        };
        std::optional<EventCorrelation> measured;
        Error error;
        work.merging = merging;
        const Status status = correlate_pair(work, measured, error);
        if (status == Status::Cancelled) return (out.status = Status::Cancelled, out);
        if (status == Status::Failed || !measured) return failed(error.code, error.text);

        if (!measured->delay) {
            // too few windows matched: the Python app's own words
            const std::vector<analysis::WindowResult> &results = measured->methods.front().results;
            int64_t accepted = 0;
            for (const analysis::WindowResult &result : results) accepted += result.accepted ? 1 : 0;
            const int64_t windows = static_cast<int64_t>(results.size());
            const double min_accepted_pct = settings_.get_number("analysis.min_accepted_pct");
            const int64_t required =
                std::max<int64_t>(10, static_cast<int64_t>(static_cast<double>(windows) * min_accepted_pct / 100.0));
            return failed(Msg::JobFailed, std::format("Analysis failed for {}: Could not determine a reliable delay.\n"
                                                      "  - Accepted windows: {}\n"
                                                      "  - Minimum required: {} ({:.0f}% of {})\n"
                                                      "  - Total windows scanned: {}\n"
                                                      "  - Match threshold: {}%\n"
                                                      "\n"
                                                      "Possible causes:\n"
                                                      "  - Audio quality is too poor for reliable correlation\n"
                                                      "  - Audio tracks are not from the same source material\n"
                                                      "  - Excessive noise or compression artifacts\n"
                                                      "  - Wrong language tracks selected for analysis\n"
                                                      "\n"
                                                      "Solutions:\n"
                                                      "  - Try lowering the \"Minimum Match %\" threshold\n"
                                                      "  - Try a smaller window size or hop size\n"
                                                      "  - Try selecting different audio tracks\n"
                                                      "  - Use VideoDiff mode instead of Audio Correlation\n"
                                                      "  - Check that both files are from the same video source",
                                                      key, accepted, required, min_accepted_pct, windows, windows,
                                                      py::repr_float(settings_.get_number("analysis.min_match_pct"))));
        }

        if (measured->stability) out.stability.push_back(*measured->stability);

        // the delay chain: the measured delay and the container delay of the Source 1 track it was measured against
        Ms container_delay = source1_audio_delay;
        if (container && info1) {
            // (the container delay of the track measured against: the one picked in the set-up, when one is. The
            // Python job looked it up by the language alone, which can be another track. Fixed here.)
            analysis::TrackDelay actual = analysis::find_actual_correlation_track_delay(
                *container, &*info1, correlation_ref_track, lang_source1, source1_audio_delay);
            log_notes(actual.log);
            container_delay = actual.delay;
        }
        analysis::DelayChain chain =
            analysis::calculate_delay_chain(measured->delay->rounded, measured->delay->raw_ms, container_delay, key);
        log_notes(chain.log);
        out.delays[key] = chain.final_delay;
        out.raw_delays[key] = chain.final_raw_ms;

        // what the results showed besides one delay (AnalysisStep._record_drift_flags). A drift is not corrected:
        // with audio of the source in the output the audio step says so, else it is said here.
        bool gives_audio = false;
        for (const analysis::LayoutItem &item : layout)
            gives_audio = gives_audio || (item.type == "audio" && item.source == key);
        switch (measured->diagnosis.kind) {
        case analysis::DiagnosisKind::Uniform: break;
        case analysis::DiagnosisKind::PalDrift:
            if (separated)
                say(std::format("[PAL Drift Detected] PAL drift detected in {}, but source separation is enabled. PAL "
                                "correction is unreliable on separated stems - skipping.",
                                key));
            else if (gives_audio)
                out.drift.push_back({"PAL", key, measured->diagnosis.rate});
            else
                say(std::format("[PAL Drift Detected] PAL drift detected in {}, but no audio tracks from this source "
                                "are being used. Skipping PAL correction for {}.",
                                key, key));
            break;
        case analysis::DiagnosisKind::LinearDrift:
            if (separated)
                say(std::format("[Linear Drift Detected] Linear drift detected in {}, but source separation is "
                                "enabled. Linear drift correction is unreliable on separated stems - skipping.",
                                key));
            else if (gives_audio)
                out.drift.push_back({"Linear", key, measured->diagnosis.rate});
            else
                say(std::format("[Linear Drift Detected] Linear drift detected in {}, but no audio tracks from this "
                                "source are being used. Skipping linear drift correction for {}.",
                                key, key));
            break;
        case analysis::DiagnosisKind::Stepping: {
            // The Python job notes such a source here for its correction (whether or not the switch is on: the
            // correction step looks at the switch): of its audio, or, with none of its audio in the output, of
            // its subtitles alone. A separated source is never corrected. What the analysis found of it is kept
            // in the work folder for the correction.
            if (separated) break;
            bool gives_subtitles = false;
            for (const analysis::LayoutItem &item : layout)
                gives_subtitles = gives_subtitles || (item.type == "subtitles" && item.source == key);
            const std::string flag_key = std::format("{}_{}", key, target.track->track_id);
            const bool subtitles_alone =
                !gives_audio && gives_subtitles && settings_.get_bool("analysis.stepping_adjust_subtitles_no_audio");
            if (gives_audio) {
                out.stepping_flags.push_back({flag_key, false});
                say(std::format("[Stepping] Stepping correction will be applied to audio tracks from {}.", key));
            } else if (subtitles_alone) {
                say(std::format("[Stepping Detected] Stepping detected in {}. No audio tracks from this source, but "
                                "subtitles will use verified stepping EDL.",
                                key));
                out.stepping_flags.push_back({flag_key, true});
                say("[Stepping] Full stepping analysis will run for verified subtitle EDL.");
            } else {
                say(std::format("[Stepping Detected] Stepping detected in {}, but no audio or subtitle tracks from "
                                "this source are being used. Skipping stepping correction.",
                                key));
                break;
            }
            StepOutcome::SteppingPlan plan;
            plan.source = key;
            plan.track_id = target.track->track_id;
            plan.subs_only = subtitles_alone;
            for (const auto &[label, members] : measured->diagnosis.valid_clusters)
                plan.valid_clusters.push_back(label);
            const auto saved = stepping::save_stepping_data(temp, key, target.track->track_id,
                                                            measured->methods.front().results, measured->diagnosis);
            if (!saved) {
                log_error(saved.error());
            } else {
                plan.data_path = *saved;
                say(std::format("[Stepping] Dense analysis data saved to {}", py::path_name(*saved)));
            }
            out.stepping_plans.push_back(std::move(plan));
            break;
        }
        }
    }

    // ---- Step 3: the global shift, and the delays as they stand ----
    out.delays["Source 1"] = Ms(0);
    out.raw_delays["Source 1"] = 0.0;
    say_after_gap("--- Calculating Global Shift ---");
    analysis::GlobalShift shift = analysis::calculate_global_shift(out.delays, out.raw_delays, layout,
                                                                   container ? &*container : nullptr, shift_required);
    log_notes(shift.log);
    if (shift.applied) {
        analysis::ShiftedDelays shifted = analysis::apply_global_shift_to_delays(out.delays, out.raw_delays, shift);
        log_notes(shifted.log);
        out.delays = std::move(shifted.delays);
        out.raw_delays = std::move(shifted.raw_delays);
        if (container && info1) {
            say(std::format("[Delay] Source 1 container delays (will have +{}ms added during mux):",
                            shift.shift.value));
            for (const media::MkvTrack &track : info1->tracks) {
                if (track.type != "audio" && track.type != "video") continue;
                const Ms delay = track.type == "audio" ? container->audio_delay(track.id) : container->video_delay;
                say(std::format("  - Track {} ({}): {:+.1f}ms -> {:+.1f}ms{}", track.id, track.type, ms(delay),
                                ms(delay + shift.shift),
                                track.type == "video" ? " (will be ignored - video defines timeline)" : ""));
            }
        }
    }
    out.global_shift = shift.shift;
    out.raw_global_shift_ms = shift.raw_shift_ms;

    say_after_gap(std::format("[Delay] === FINAL DELAYS (Sync Mode: {}, Global Shift: +{}ms) ===",
                              py::upper_ascii(sync_mode), shift.shift.value));
    for (const auto &[key, delay] : out.delays)
        say(std::format("  - {}: {:+d}ms (raw: {:+.6f}ms)", key, delay.value, out.raw_delays[key]));
    if (sync_mode == "allow_negative" && shift.shift.value == 0) {
        say_after_gap(
            "[INFO] Negative delays retained (allow_negative mode). Secondary sources may have negative delays.");
    } else if (shift.shift.value > 0) {
        say_after_gap(std::format("[INFO] All delays shifted by +{}ms to eliminate negatives.", shift.shift.value));
    }
    return out;
}

} // namespace vsg
