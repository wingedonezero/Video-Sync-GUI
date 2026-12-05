// The chapters step of a merge: a source's chapters made ready for the
// output.
//
// By default they are Source 1's. When the set-up names another source, its
// chapters are taken instead, moved onto Source 1's timeline by what puts
// that source in step with Source 1's pictures, and snapped to Source 1's
// keyframes; only when both videos are modern progressive video at the same
// frame rate (mux/chapter_source.h). Anything in the way of that (the source
// is not in the job, its video is refused, it has no chapters) falls back to
// Source 1's chapters and is said. "None" leaves the output without
// chapters. Nothing here ends a job: without chapters it goes on.
//
// A port of the Python app's vsg_core/orchestrator/steps/chapters_step.py
// (ChaptersStep, _resolve_donor_offset_ms) and of the tool calls of
// chapters/process.py and keyframes.py. The log lines are the Python app's.
// What is done to the chapter file is in src/mux/chapters; here is the order.

#include <filesystem>
#include <format>
#include <fstream>

#include "base/log.h"
#include "base/pytext.h"
#include "engine/engine.h"
#include "engine/job_run.h"
#include "media/run_tool.h"
#include "mux/chapter_source.h"
#include "mux/chapters.h"

namespace vsg {

namespace fs = std::filesystem;

namespace {

void say(std::string text) {
    log_line({LogLevel::Info, Msg::None, {}, std::move(text), false});
}

void warn(std::string text) {
    log_line({LogLevel::Warning, Msg::ChaptersNotUsed, {}, std::move(text), false});
}

} // namespace

std::optional<std::string> Engine::chapter_file(JobRun &run, const std::string &from, const mux::ChapterWork &how) {
    // (chapters/process.process_chapters: the chapter file mkvextract prints, worked on and written for mkvmerge)
    const std::string &source1 = run.job->sources.front().path;
    const auto printed =
        media::run_tool({extract_tools().mkvextract, from, "chapters", "-"}, tool_log_options(), &cancel_);
    if (cancel_.load()) return std::nullopt;
    if (!printed || py::strip(*printed).empty()) {
        say("No chapters found in reference file.");
        return std::nullopt;
    }
    mux::ChapterWork work = how;
    work.log = [](const std::string &line) { say(line); };
    // Source 1's keyframes and its length: the chapters go into the output beside its pictures
    const auto asked = [this, &source1](std::vector<std::string> args, const char *what) -> std::optional<std::string> {
        args.insert(args.begin(), tool_path("ffprobe", true));
        args.push_back(source1);
        const auto answer = media::run_tool(args, tool_log_options(), &cancel_);
        if (answer && !answer->empty()) return *answer;
        log_line({LogLevel::Warning,
                  Msg::ChaptersNotUsed,
                  {},
                  std::format("[WARN] ffprobe for {} produced no output.", what),
                  false});
        return std::nullopt;
    };
    const auto tell = [](std::vector<std::string> &lines) {
        for (const std::string &line : lines) say(line);
    };
    work.keyframes = [&]() -> std::optional<mux::KeyframeTimes> {
        const auto answer = asked({"-v", "error", "-select_streams", "v:0", "-show_entries",
                                   "packet=pts,flags:stream=time_base", "-of", "json"},
                                  "keyframes");
        if (!answer) return std::nullopt;
        std::vector<std::string> lines;
        auto found = mux::parse_keyframes(*answer, lines);
        tell(lines);
        return found;
    };
    work.duration = [&]() -> std::optional<Ns> {
        const auto answer = asked({"-v", "error", "-show_entries", "format=duration", "-of", "json"}, "duration");
        if (!answer) return std::nullopt;
        std::vector<std::string> lines;
        auto found = mux::parse_format_duration(*answer, lines);
        tell(lines);
        return found;
    };
    auto done = mux::process_chapters(*printed, work);
    if (cancel_.load()) return std::nullopt;
    const std::string path = py::path_join(run.temp, py::path_stem(from) + "_chapters_modified.xml");
    if (done) {
        std::ofstream file(path, std::ios::binary);
        file << done->xml;
        if (!file.flush()) done = fail(Msg::ChaptersInvalid, path + " could not be written");
    }
    if (!done) {
        log_line(
            {LogLevel::Error, done.error().code, {}, "[ERROR] Chapter processing failed: " + done.error().text, false});
        return std::nullopt;
    }
    if (done->pinned_from) run.chapter_outcome.pinned_from = done->pinned_from;
    say("Chapters XML written to: " + path);
    return path;
}

void Engine::chapters_step(JobRun &run) {
    const std::string &source1 = run.job->sources.front().path;
    std::string chosen = run.chapter_source.empty() ? "Source 1" : run.chapter_source;
    JobRun::ChapterOutcome &outcome = run.chapter_outcome;
    outcome.requested = chosen;
    outcome.actual = chosen;
    if (chosen == "None") {
        say("[Chapters] chapter_source = None — skipping chapters entirely.");
        return;
    }

    // ---- another source's chapters: only when its video goes together with Source 1's ----
    std::string from = source1;
    int64_t donor_offset_ns = 0;
    if (chosen != "Source 1") {
        const auto donor = std::find_if(run.job->sources.begin(), run.job->sources.end(),
                                        [&](const jobs::Source &one) { return one.name == chosen; });
        if (donor == run.job->sources.end()) {
            outcome.reason = std::format("donor '{}' not present in this job's sources", chosen);
            warn(std::format("[Chapters][WARN] chapter_source '{}' not present in this job's sources. Falling back to "
                             "Source 1's chapters.",
                             chosen));
            chosen = "Source 1";
        } else {
            const std::string ffprobe = tool_path("ffprobe", true);
            const mux::ChapterProbe first = mux::probe_chapter_video(source1, ffprobe, tool_log_options(), &cancel_);
            const mux::ChapterProbe other =
                mux::probe_chapter_video(donor->path, ffprobe, tool_log_options(), &cancel_);
            if (cancel_.load()) return;
            if (const auto refusal = mux::chapter_donor_refusal(first, other)) {
                outcome.reason = refusal->empty() ? "incompatible donor" : *refusal;
                warn(std::format("[Chapters][WARN] Donor '{}' is incompatible: {}. Falling back to Source 1's "
                                 "chapters.",
                                 chosen, *refusal));
                chosen = "Source 1";
            } else {
                from = donor->path;
                // What puts the donor's times on Source 1's pictures. Chapters mark scenes, so the delay
                // measured on the pictures is the right one when there is one (already measured for the
                // donor's subtitles, or measured now when the sync mode is video-verified); else the audio's.
                double offset_ms = 0.0;
                std::string by = "audio correlation";
                const double seed = [&] {
                    const auto raw = run.analysis.raw_delays.find(chosen);
                    return raw == run.analysis.raw_delays.end() ? 0.0 : raw->second;
                }();
                if (const auto known = run.video_verified.find(chosen); known != run.video_verified.end()) {
                    offset_ms = known->second.corrected_delay_ms;
                    by = known->second.fallback ? "audio correlation (video-verified fell back)"
                                                : "video-verified (cached)";
                } else if (settings_.get_text("subtitle.sync_mode") == "video-verified") {
                    say(std::format("[Chapters] Running video-verified pass for donor '{}' (chapter-only donor, no "
                                    "cached result). Seed offset: {:+.3f}ms.",
                                    chosen, seed));
                    VideoVerify work;
                    work.source = donor->path;
                    work.target = source1;
                    work.index_folder = py::path_join(run.temp, "ffindex");
                    work.total_delay_ms = seed;
                    work.global_shift_ms = run.analysis.raw_global_shift_ms;
                    work.source_key = chosen;
                    work.report_folder = run.debug.sliding_verify;
                    std::error_code ignored;
                    fs::create_directories(work.index_folder, ignored);
                    VideoMatch match = match_videos(work);
                    if (cancel_.load()) return;
                    JobRun::VideoVerified found = JobRun::verified_of(std::move(match), seed);
                    offset_ms = found.corrected_delay_ms;
                    by = "video-verified (chapter donor)";
                    JobRun::first_seen(run.video_verified_order, chosen);
                    run.video_verified[chosen] = std::move(found);
                } else {
                    offset_ms = seed;
                }
                donor_offset_ns = py::round_half_even(offset_ms * 1'000'000);
                say(std::format("[Chapters] Using donor '{}' ({}) for chapters.", chosen, donor->path));
                say(std::format("[Chapters] Donor offset: {:+.3f}ms ({:+d}ns) via {} — donor → Source 1 video time.",
                                offset_ms, donor_offset_ns, by));
            }
        }
    }

    // ---- the global shift: the chapters are moved by what mkvmerge moves the video by, in whole milliseconds,
    // so that a chapter on a keyframe is on it in the output ----
    const Ms shift = run.analysis.global_shift;
    if (shift.value != 0) {
        say(std::format("[Chapters] Applying global shift of +{}ms to chapter timestamps", shift.value));
        say("[Chapters] This matches the video container delay for correct keyframe alignment");
    } else if (donor_offset_ns == 0) {
        say("[Chapters] No global shift needed for chapters");
    }

    mux::ChapterWork work;
    work.settings.snap = settings_.get_bool("chapters.snap_chapters");
    work.settings.snap_mode = settings_.get_text("chapters.snap_mode");
    work.settings.snap_threshold_ms = settings_.get_int("chapters.snap_threshold_ms");
    work.settings.snap_starts_only = settings_.get_bool("chapters.snap_starts_only");
    work.settings.rename = settings_.get_bool("chapters.rename_chapters");
    work.shift = shift;
    mux::ChapterWork of_donor = work;
    of_donor.donor_offset = Ns(donor_offset_ns);
    // (another source's first chapter, when it stood at 0, stays at the file's start)
    of_donor.pin_first_to_zero = chosen != "Source 1";

    if (auto file = chapter_file(run, from, of_donor)) {
        run.chapters_xml = *file;
        say("[Chapters] Successfully processed chapters: " + *file);
    } else if (cancel_.load()) {
        return;
    } else if (chosen != "Source 1") {
        // the other source was let through and has no chapters of its own: Source 1's, as a last resort
        outcome.reason = std::format("donor '{}' has no chapters", chosen);
        warn(std::format("[Chapters][WARN] Donor '{}' has no chapters. Falling back to Source 1's chapters.", chosen));
        chosen = "Source 1";
        if (auto own = chapter_file(run, source1, work)) {
            run.chapters_xml = *own;
            say("[Chapters] Successfully processed Source 1 chapters: " + *own);
        } else {
            say("[Chapters] No chapters found in Source 1 either.");
        }
    } else {
        say("[Chapters] No chapters found in source file");
    }
    outcome.actual = chosen;
}

} // namespace vsg
