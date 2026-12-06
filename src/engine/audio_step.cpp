// The audio step of a merge: every change to a job's audio before the merge
// happens here, and each audio track goes one way.
//
//   flac         a track whose samples come back exactly from its codec and
//                that the user asked to convert, or a track that is FLAC
//                already and needs a change: one checked FLAC encode puts
//                the whole delay into the samples (a cut at the start, or
//                digital silence) and, with "trim audio to the video end"
//                on, cuts the end where the pictures end (never Source 1's).
//                mkvmerge then applies no delay to it.
//   passthrough  every other track in a codec the app can cut: it keeps its
//                codec, the app drops whole units before the delay point
//                and, with the trim on, after the video's end; mkvmerge gets
//                what is left of the delay (0 or more).
//   untouched    a codec the app does not cut: merged as it was taken out,
//                with mkvmerge's --sync as before.
//   corrected    a stepped source's track, when the correction step
//                (correction_step.cpp, run first) left a verified edit list
//                for the source: one checked FLAC encode makes every edit
//                of the list (the start's delay, a cut or silence at each
//                place), mkvmerge applies no delay, and the original track
//                is kept beside it, cut in its own codec like any other.
//                A track whose encode fails keeps its original, with the
//                first part's delay, and the job's result says so.
//
// A request for FLAC is never lost without a word: a track that cannot be
// one is listed with the reason, and a failed encode keeps the original
// track (cut in its own codec) and is listed too.
//
// A port of the Python app's
// vsg_core/orchestrator/steps/audio_processing_step.py (AudioProcessingStep)
// and of its check in orchestrator/validation.py
// (StepValidator.validate_audio_processing). The log lines are the Python
// app's. The rules it asks are in src/audio (route.h: which track may be a
// FLAC, the delay each gets, the video's end); here is their order.

#include <algorithm>
#include <filesystem>
#include <format>

#include "audio/finisher.h"
#include "audio/passthrough.h"
#include "audio/route.h"
#include "audio/samples.h"
#include "base/log.h"
#include "base/pytext.h"
#include "engine/engine.h"
#include "engine/job_run.h"
#include "media/mkv_info.h"
#include "media/run_tool.h"
#include "stepping/edits.h"

namespace vsg {

namespace fs = std::filesystem;

namespace {

void say(std::string text) {
    log_line({LogLevel::Info, Msg::None, {}, std::move(text), false});
}

std::string joined(const std::vector<std::string> &parts, std::string_view with) {
    std::string out;
    for (const std::string &part : parts) out += (out.empty() ? "" : std::string(with)) + part;
    return out;
}

// The step ends here: the job was stopped, or something Python's step would
// have raised (the job then fails with these words).
std::unexpected<Error> stopped() {
    return fail(Msg::JobStopped, {});
}

// One job's audio step: what it reads of the job, and each track's way.
class AudioStep {
  public:
    struct Needs {
        std::string ffmpeg, ffprobe, mkvmerge;
        media::ToolLogOptions log;
        const std::atomic<bool> *cancel = nullptr;
        bool trim_to_video_end = false; // "trim audio to the video end"
        bool remove_dialnorm = false;   // "remove dialog normalization gain"
        std::string source1;            // Source 1's file
        std::string temp;               // the job's work folder
        audio::JobDelays delays;
        // Source 1's frame times, read once in a job; null: they cannot be read
        std::function<const subtitles::FrameTable *()> source1_frames;
        // ---- a stepped source's tracks ----
        // the verified edit lists, by source (null: none)
        const std::map<std::string, std::vector<stepping::Segment>> *corrections = nullptr;
        Ms source1_audio_delay{0}; // Source 1's measured audio track against its pictures
        // put after a corrected track's name, and after the name of the original kept beside it
        std::string corrected_label, preserved_label;
        bool originals_made_ready = false; // (the app's own way: see keep_original)
        std::vector<SteppingIssue> *issues = nullptr;
    };

    AudioStep(Needs needs, std::vector<std::string> &skips, std::vector<std::string> &failures,
              std::vector<std::string> &conversions, std::vector<std::string> &cut_failures,
              std::vector<std::string> &warnings)
        : n_(std::move(needs)), skips_(skips), failures_(failures), conversions_(conversions),
          cut_failures_(cut_failures), warnings_(warnings) {}

    // The originals kept beside corrected tracks, to be put after the job's other tracks.
    std::vector<mux::PlanItem> kept_originals;

    // An original kept beside a corrected track keeps its codec and gets the same cut as any track, so
    // mkvmerge never cuts it itself.
    Result<audio::TrackOutcome> keep_original(mux::PlanItem &item) {
        // The Python job leaves the original to its codec's cut, and a codec the app does not cut (FLAC, which
        // is otherwise always made anew) to mkvmerge, which drops whole frames: the original then starts up to
        // a frame off. With the app's own way of correcting (n_.originals_made_ready) the original is made
        // ready as any track of the job is: a lossless one into FLAC with its delay in its samples, to the
        // sample; another cut in its codec.
        auto outcome = n_.originals_made_ready ? ordinary(item, "original kept beside the corrected track")
                                               : passthrough(item, "original kept beside the corrected track");
        if (outcome) outcome->preserved_original = true;
        return outcome;
    }

    // AudioProcessingStep._process
    Result<audio::TrackOutcome> process(mux::PlanItem &item) {
        const std::string label = label_of(item);
        const std::string codec_id = item.track.codec_id;
        if (n_.corrections && !item.is_corrected)
            if (const auto edl = n_.corrections->find(item.track.source); edl != n_.corrections->end())
                return stepping_route(item, edl->second);
        if (item.is_corrected) {
            const std::string detail = "already corrected (FLAC from a corrector)";
            if (item.convert_to_flac) skips_.push_back(label + ": " + detail);
            say(std::format("[AudioProcessing] {} ({}) -> corrected: {}", label, codec_id, detail));
            audio::TrackOutcome outcome;
            outcome.label = label;
            outcome.route = "corrected";
            outcome.codec_id = codec_id;
            outcome.detail = detail;
            return outcome;
        }
        return ordinary(item, "FLAC conversion not requested");
    }

    // A track that is not corrected: into FLAC with its delay in its samples when it is FLAC or asked to be,
    // else cut in its codec. kept_reason: what is said of a track that is not to be FLAC.
    Result<audio::TrackOutcome> ordinary(mux::PlanItem &item, const std::string &kept_reason) {
        const std::string label = label_of(item);
        const std::string codec_id = item.track.codec_id;
        const bool is_flac = py::upper_ascii(codec_id).contains("A_FLAC");
        if (!(item.convert_to_flac || is_flac)) return passthrough(item, kept_reason);

        const auto stream = probe(item.extracted_path);
        if (cancelled()) return stopped();
        const auto reason = audio::flac_skip_reason(codec_id, stream ? &*stream : nullptr);
        if (reason) {
            if (item.convert_to_flac) skips_.push_back(label + ": " + *reason);
            return passthrough(item, *reason);
        }

        const double delay_ms = exact_delay(item);
        if (cancelled()) return stopped();
        if (stream->sample_rate <= 0) return fail(Msg::JobStepFailed, "'sample_rate'");
        const audio::DelayBake bake = audio::bake_delay(audio::ms_to_ns(delay_ms), stream->sample_rate);
        const auto cap = end_cap(item, stream->sample_rate);
        if (!cap) return std::unexpected(cap.error());
        const auto plan = audio::plan_for_delay(bake, *cap);
        if (!plan) return std::unexpected(plan.error());

        if (is_flac && !item.convert_to_flac && bake.samples.value == 0 && !*cap)
            return untouched(item, "already FLAC, nothing to change");
        return to_flac(item, delay_ms, bake, *plan);
    }

  private:
    bool cancelled() const { return n_.cancel && n_.cancel->load(); }

    static std::string label_of(const mux::PlanItem &item) {
        return audio::track_label(item.track.source, item.track.id, item.is_preserved);
    }

    // A passthrough caveat: said, and kept for the final audit.
    void warn(const std::string &message) {
        log_msg(Msg::AudioRouteCaveat, LogLevel::Warning, "[WARNING] [AudioProcessing] {}", message);
        warnings_.push_back(message);
    }

    audio::TrackOutcome untouched(const mux::PlanItem &item, const std::string &reason) {
        say(std::format("[AudioProcessing] {} ({}) -> untouched: {}", label_of(item), item.track.codec_id, reason));
        audio::TrackOutcome outcome;
        outcome.label = label_of(item);
        outcome.route = "untouched";
        outcome.codec_id = item.track.codec_id;
        outcome.detail = reason;
        return outcome;
    }

    // ---- kept in its codec ----

    // AudioProcessingStep._passthrough: whole units cut at the start and (trim on) at the end
    Result<audio::TrackOutcome> passthrough(mux::PlanItem &item, const std::string &reason) {
        const std::string label = label_of(item);
        const std::string codec_id = item.track.codec_id;
        const std::string named = codec_id.empty() ? "this codec" : codec_id;
        if (py::upper_ascii(codec_id).contains("A_VORBIS")) {
            if (mkvmerge_delay(item).value < 0)
                warn(label + ": Vorbis is cut by mkvmerge; muxed with lacing, FFmpeg-based players place a cut "
                             "Vorbis track up to 9.33 ms early (measured)");
            return untouched(item, reason + "; Vorbis is cut by mkvmerge, its end is not trimmed");
        }
        const auto kind = audio::passthrough_kind(codec_id);
        if (!kind || !item.extracted_path) {
            const Ms sync = mkvmerge_delay(item);
            if (sync.value < 0)
                warn(std::format("{}: {} is not cut by the app; mkvmerge cuts it with --sync {:+d}", label, named,
                                 sync.value));
            return untouched(item, std::format("{}; the app does not cut {}", reason, named));
        }
        const std::string src = *item.extracted_path;

        const double delay_ms = exact_delay(item);
        if (cancelled()) return stopped();
        const Ms sync = mkvmerge_delay(item);
        std::optional<double> video_end_ms;
        if (n_.trim_to_video_end && item.track.source != "Source 1") {
            const auto end = video_end();
            if (!end) return std::unexpected(end.error());
            video_end_ms = *end;
        }
        bool dialnorm = n_.remove_dialnorm && *kind == audio::PassthroughKind::Ac3;
        if (dialnorm && py::upper_ascii(codec_id).contains("EAC3")) {
            // E-AC-3 with Atmos: never edited (receivers would play it as plain DD+)
            const auto stream = probe(src);
            if (cancelled()) return stopped();
            if (stream && py::lower_ascii(stream->profile).contains("atmos")) {
                dialnorm = false;
                item.keep_dialnorm = true;
            }
        }
        const fs::path source(src);
        const std::string dst = py::path_join(n_.temp, source.stem().string() + "_cut" + source.extension().string());

        std::optional<std::string> problem;
        auto cut = audio::cut_passthrough(*kind, src, audio::ms_to_ns(delay_ms),
                                          video_end_ms ? std::optional(audio::ms_to_ns(*video_end_ms)) : std::nullopt,
                                          dst, dialnorm);
        if (!cut) {
            problem = cut.error().text;
        } else if (cut->output) {
            // mkvmerge must read the cut file as it reads the one it was cut from
            const auto before = media::read_mkv_info(n_.mkvmerge, src, n_.log, n_.cancel);
            if (cancelled()) return stopped();
            const auto after = media::read_mkv_info(n_.mkvmerge, *cut->output, n_.log, n_.cancel);
            if (cancelled()) return stopped();
            problem = audio::cut_read_problem(before ? &*before : nullptr, after ? &*after : nullptr);
        }
        if (problem) {
            log_msg(Msg::AudioCutKept, LogLevel::Warning,
                    "[WARNING] [AudioProcessing] {} ({}): not cut by the app ({}). mkvmerge gets --sync {:+d} as "
                    "before.",
                    label, codec_id, *problem, sync.value);
            cut_failures_.push_back(label + ": " + *problem);
            std::error_code ignored;
            fs::remove(dst, ignored);
            audio::TrackOutcome outcome;
            outcome.label = label;
            outcome.route = "passthrough";
            outcome.codec_id = codec_id;
            outcome.ok = false;
            outcome.detail = "not cut, mkvmerge --sync as before";
            outcome.delay_raw_ms = delay_ms;
            outcome.mkvmerge_delay = sync;
            outcome.problems = {*problem};
            return outcome;
        }

        item.mux_sync = cut->sync;
        item.dialnorm_removed = dialnorm;
        if (*kind == audio::PassthroughKind::Opus)
            warn(label + ": Opus is muxed with lacing; FFmpeg decodes variable-size Opus packets in a lace slightly "
                         "differently from unlaced ones (measured, with or without a cut)");
        if (cut->output) {
            item.original_extracted_path = src;
            item.extracted_path = *cut->output;
        }
        say_cut(label, codec_id, reason, delay_ms, sync, *cut, video_end_ms);
        if (item.keep_dialnorm) say("  dialnorm: kept: E-AC-3 Atmos (receivers play it as plain DD+ after the edit)");

        audio::TrackOutcome outcome;
        outcome.label = label;
        outcome.route = "passthrough";
        outcome.codec_id = codec_id;
        outcome.detail = cut->output ? "cut in its codec" : "nothing to cut";
        outcome.delay_raw_ms = delay_ms;
        outcome.mkvmerge_delay = cut->sync;
        outcome.sample_rate = cut->rate;
        outcome.cut = std::move(*cut);
        return outcome;
    }

    // AudioProcessingStep._log_cut
    static void say_cut(const std::string &label, const std::string &codec_id, const std::string &reason,
                        double delay_ms, Ms mkvmerge_ms, const audio::PassthroughCut &cut,
                        const std::optional<double> &video_end_ms) {
        const char *units = audio::unit_name(cut.kind);
        const auto ms = [](Ns ns) { return static_cast<double>(ns.value) / 1e6; };
        say(std::format("[AudioProcessing] {} ({}) -> passthrough: kept in its codec ({}); the app cuts whole {} "
                        "({:.3f} ms each)",
                        label, codec_id, reason, units, ms(cut.longest_unit)));
        say(std::format("  delay:  raw {:+.6f} ms (mkvmerge alone would have used {:+d} ms)", delay_ms,
                        mkvmerge_ms.value));
        if (cut.dropped_start)
            say(std::format("  start:  dropped {} {}; the first kept one lands at {:+.6f} ms -> --sync {:+d}",
                            cut.dropped_start, units, ms(cut.first_kept), cut.sync.value));
        else
            say(std::format("  start:  nothing dropped -> --sync {:+d}", cut.sync.value));
        if (cut.end_overrun)
            say(std::format(
                "  end:    dropped {} {} after the video end ({:.3f} ms); the audio ends {:.3f} ms after it",
                cut.dropped_end, units, video_end_ms.value_or(0.0), ms(*cut.end_overrun)));
        if (cut.dialnorm_frames)
            say(std::format("  dialnorm: set to 31 (no attenuation) in {} frames by the app, the same edit as "
                            "mkvmerge's",
                            cut.dialnorm_frames));
        const int64_t kept = cut.units_total - cut.dropped_start - cut.dropped_end;
        if (!cut.output)
            say(std::format("  verify: nothing to cut; the extraction is muxed unchanged with --sync {:+d}",
                            cut.sync.value));
        else
            say(std::format("  verify: {} {} re-read from the cut file, identical to the source{}; mkvmerge gets "
                            "--sync {:+d}",
                            kept, units, cut.dialnorm_frames ? " apart from dialnorm and checksums" : "",
                            cut.sync.value));
    }

    // ---- into FLAC ----

    // AudioProcessingStep._to_flac
    Result<audio::TrackOutcome> to_flac(mux::PlanItem &item, double delay_ms, const audio::DelayBake &bake,
                                        const audio::EditPlan &plan) {
        const std::string label = label_of(item);
        const std::string codec_id = item.track.codec_id;
        const std::string src = *item.extracted_path;
        const std::string out = py::path_join(n_.temp, fs::path(src).stem().string() + "_processed.flac");
        const Ms sync = mkvmerge_delay(item);

        say(std::format("[AudioProcessing] {} ({}, {}) -> FLAC with the delay baked in", label, codec_id,
                        py::path_name(src)));
        const audio::FlacTools tools{n_.ffmpeg, n_.ffprobe, n_.log, n_.cancel};
        auto res = audio::finish(
            src, 0, plan, out,
            [&](const audio::ExpectedOutput &expected) {
                return audio::delay_tags(delay_ms, bake, plan, codec_id, expected.source_samples);
            },
            tools);
        if (cancelled()) return stopped();
        if (!res) return flac_failed(item, delay_ms, sync, {res.error().text}, "not processed");
        const audio::SourceFormat &fmt = res->format;
        int64_t trimmed_end = 0;
        for (const auto &[key, value] : res->tags)
            if (key == "VSG_SAMPLES_TRIMMED_END") trimmed_end = py::to_int(value).value_or(0);
        const double rate = static_cast<double>(fmt.sample_rate);

        say(std::format("  delay:  raw {:+.6f} ms (mkvmerge would have used {:+d} ms)", delay_ms, sync.value));
        const std::string start = bake.samples.value > 0
                                      ? std::format("added {} samples of digital silence", bake.silence_added().value)
                                  : bake.samples.value < 0 ? std::format("cut {} samples", bake.trimmed_start().value)
                                                           : std::string("no change");
        const int64_t moved = bake.samples.value < 0 ? -bake.samples.value : bake.samples.value;
        say(std::format("  start:  {} ({:.6f} ms), residual {:+.6f} ms", start,
                        static_cast<double>(moved * 1000) / rate, bake.residual_ns() / 1e6));
        if (plan.max_output_samples())
            say(std::format("  end:    trimmed {} samples ({:.3f} ms) at the video end", trimmed_end,
                            static_cast<double>(trimmed_end * 1000) / rate));
        say(format_line(*res));

        if (!res->ok())
            return flac_failed(item, delay_ms, sync,
                               res->check ? res->check->problems : std::vector<std::string>{"FLAC encode failed"},
                               "verification failed");
        say(std::format("  verify: {} samples identical to the source plan; STREAMINFO total + MD5 OK; mkvmerge gets "
                        "--sync 0",
                        res->expected.output_samples.value));

        // the FLAC takes the track's place; the file it was made from is kept for the final audit
        item.original_extracted_path = src;
        item.extracted_path = out;
        item.flac_converted = true;
        item.delay_baked = true;
        item.track.codec_id = "A_FLAC";
        conversions_.push_back(label);

        audio::TrackOutcome outcome;
        outcome.label = label;
        outcome.route = "flac";
        outcome.codec_id = codec_id;
        outcome.detail = "converted, delay baked";
        outcome.delay_raw_ms = delay_ms;
        outcome.mkvmerge_delay = sync;
        outcome.samples_trimmed_start = bake.trimmed_start().value;
        outcome.silence_samples_added = bake.silence_added().value;
        outcome.samples_trimmed_end = trimmed_end;
        outcome.residual_ns = bake.residual_ns();
        outcome.output_samples = res->expected.output_samples.value;
        outcome.sample_rate = fmt.sample_rate;
        outcome.channels = fmt.channels;
        outcome.channel_layout = fmt.channel_layout.value_or("");
        outcome.native_layout = res->native_layout();
        return outcome;
    }

    // _format_line: the FLAC's format, with a layout that is not FLAC's own and samples stored shorter said
    static std::string format_line(const audio::FinishResult &res) {
        const audio::SourceFormat &fmt = res.format;
        const std::string layout = fmt.channel_layout && !fmt.channel_layout->empty()
                                       ? *fmt.channel_layout
                                       : std::format("unnamed {}-channel (FLAC default)", fmt.channels);
        std::string line = std::format("  format: {} Hz, {}-bit, {}", fmt.sample_rate, fmt.out_bits(), layout);
        if (fmt.requantized())
            line += std::format(" (decoded {} audio stored as {}-bit)",
                                fmt.sample_fmt.empty() ? "floating-point" : fmt.sample_fmt, fmt.out_bits());
        if (!res.native_layout())
            line += " — NOT a FLAC-native layout: stored with a channel-mask tag; players that ignore it would "
                    "assume the default order";
        return line;
    }

    // AudioProcessingStep._flac_failed: the original track is kept in its codec, cut by the app (so mkvmerge never
    // cuts it), and why is said
    Result<audio::TrackOutcome> flac_failed(mux::PlanItem &item, double delay_ms, Ms sync,
                                            const std::vector<std::string> &problems, const std::string &what,
                                            const char *route = "flac") {
        const std::string label = label_of(item);
        const std::string all = joined(problems, "; ");
        log_msg(Msg::AudioFlacKept, LogLevel::Error, "[ERROR] [AudioProcessing] {}: {}. Keeping the original track.",
                label, all);
        failures_.push_back(label + ": " + all);
        auto kept = passthrough(item, what + ", original kept");
        if (!kept) return kept;
        audio::TrackOutcome outcome;
        outcome.label = label;
        outcome.route = route;
        outcome.codec_id = item.track.codec_id;
        outcome.ok = false;
        outcome.detail = what + ", original kept" + (kept->cut ? " and cut in its codec" : "");
        outcome.delay_raw_ms = delay_ms;
        outcome.mkvmerge_delay = kept->cut ? item.mux_sync : std::optional(sync);
        outcome.problems = problems;
        outcome.cut = std::move(kept->cut);
        return outcome;
    }

    // ---- a stepped source's track ----

    // AudioProcessingStep._stepping: a verified edit list made on this track in one finisher encode
    Result<audio::TrackOutcome> stepping_route(mux::PlanItem &item, const std::vector<stepping::Segment> &edl) {
        const std::string label = label_of(item);
        const std::string codec_id = item.track.codec_id;
        const std::string src = *item.extracted_path;
        // The edit list is on the time line of Source 1's audio; that audio sits at its container offset from
        // the pictures, and the pictures are moved by the whole-ms global shift.
        const double offset_ms = static_cast<double>(n_.source1_audio_delay.value + n_.delays.global_shift.value);
        const Ms mkvmerge_ms = n_.source1_audio_delay;
        const auto failed = [&](const std::vector<std::string> &problems, const std::string &what) {
            if (n_.issues)
                n_.issues->push_back({item.track.source, "correction_not_applied", "high",
                                      std::format("Stepping correction failed for {} ({}); the original track is "
                                                  "muxed with the first segment's delay",
                                                  label, joined(problems, "; "))});
            return flac_failed(item, offset_ms + edl.front().delay_raw, mkvmerge_ms, problems, what, "corrected");
        };

        say(std::format("[AudioProcessing] {} ({}, {}) -> corrected: stepping EDL ({} segments), one verified encode",
                        label, codec_id, py::path_name(src), edl.size()));
        const auto stream = probe(item.extracted_path);
        if (cancelled()) return stopped();
        if (!stream) return failed({"ffprobe could not read the extracted track"}, "not processed");
        if (stream->channels > audio::kFlacMaxChannels)
            return failed(
                {std::format("{} channels exceed FLAC's limit of {}", stream->channels, audio::kFlacMaxChannels)},
                "not processed");
        if (py::lower_ascii(stream->profile).contains("atmos") || py::upper_ascii(stream->profile).contains("DTS:X"))
            say(std::format("  note:   object audio ({}): only its {}-channel bed is kept (stepping edits decoded "
                            "audio)",
                            stream->profile, stream->channels));
        if (stream->sample_rate <= 0) return fail(Msg::JobStepFailed, "'sample_rate'");
        const int64_t rate = stream->sample_rate;

        std::vector<std::string> lines;
        const auto edits = stepping::edl_to_edits(edl, rate, offset_ms, lines);
        for (std::string &line : lines) say(std::move(line));
        if (!edits) return failed({edits.error().text}, "not processed");
        const auto cap = end_cap(item, rate);
        if (cancelled()) return stopped();
        if (!cap) return failed({cap.error().text}, "not processed");
        const auto plan = audio::EditPlan::make(edits->ops, *cap);
        if (!plan) return failed({plan.error().text}, "not processed");

        const std::string out = py::path_join(n_.temp, "corrected_" + fs::path(src).stem().string() + ".flac");
        const audio::FlacTools tools{n_.ffmpeg, n_.ffprobe, n_.log, n_.cancel};
        auto res = audio::finish(
            src, 0, *plan, out,
            [&](const audio::ExpectedOutput &expected) -> Result<audio::Tags> {
                return audio::edit_tags(edits->start_delay_ms, *plan, codec_id, expected.source_samples);
            },
            tools);
        if (cancelled()) return stopped();
        if (!res) return failed({res.error().text}, "not processed");
        const audio::SourceFormat &fmt = res->format;
        int64_t trimmed_end = 0;
        for (const auto &[key, value] : res->tags)
            if (key == "VSG_SAMPLES_TRIMMED_END") trimmed_end = py::to_int(value).value_or(0);

        say(std::format("  delay:  start {:+.6f} ms (mkvmerge used to get {:+d} ms for this track)",
                        edits->start_delay_ms, mkvmerge_ms.value));
        say(std::format("  edits:  {}", plan->to_string()));
        if (!edits->ignored_steps.empty()) {
            std::vector<std::string> steps;
            for (const stepping::IgnoredStep &step : edits->ignored_steps)
                steps.push_back(std::format("+{:.3f} ms @ {:.3f}s", step.step_ms, step.at_s));
            say("  note:   ignored step(s) <= 10 ms: " + joined(steps, ", "));
        }
        if (plan->max_output_samples())
            say(std::format("  end:    trimmed {} samples ({:.3f} ms) at the video end", trimmed_end,
                            static_cast<double>(trimmed_end * 1000) / static_cast<double>(rate)));
        say(format_line(*res));
        if (!res->ok())
            return failed(res->check ? res->check->problems : std::vector<std::string>{"FLAC encode failed"},
                          "verification failed");
        say(std::format("  verify: {} samples identical to the edited source; STREAMINFO total + MD5 OK; mkvmerge "
                        "gets --sync 0",
                        res->expected.output_samples.value));

        // swap_in_corrected_track: the original is kept as it was taken out (merged with its analysis delay), and
        // the row is now the corrected FLAC, with its whole delay in its samples
        const std::string own_name = item.track.name;
        const auto named = [&](const std::string &tag) {
            if (tag.empty()) return own_name;
            return own_name.empty() ? tag : std::format("{} ({})", own_name, tag);
        };
        mux::PlanItem original = item;
        original.is_preserved = true;
        original.is_default = false;
        original.track.name = named(n_.preserved_label);
        // A label set in the settings is written into the file. (The Python job writes a track's name only when
        // the row's "apply track name" is ticked, so a label never reached the file of someone who does not name
        // tracks. The app's own, with its own way of correcting.)
        if (n_.originals_made_ready && !n_.preserved_label.empty()) original.apply_track_name = true;
        kept_originals.push_back(std::move(original));
        item.extracted_path = out;
        item.is_corrected = true;
        item.delay_baked = true;
        item.container_delay_ms = 0;
        item.track.codec_id = "FLAC"; // (as the Python job writes it)
        item.track.name = named(n_.corrected_label);
        if (n_.originals_made_ready && !n_.corrected_label.empty()) item.apply_track_name = true;
        say(std::format("[SUCCESS] Stepping correction applied for {}", own_name.empty() ? "track" : own_name));

        audio::TrackOutcome outcome;
        outcome.label = label;
        outcome.route = "corrected";
        outcome.codec_id = codec_id;
        outcome.detail = "stepping corrected, delay baked";
        outcome.delay_raw_ms = edits->start_delay_ms;
        outcome.mkvmerge_delay = mkvmerge_ms;
        outcome.samples_trimmed_start = std::max<int64_t>(-edits->start_samples.value, 0);
        outcome.silence_samples_added = plan->silence_samples().value;
        outcome.samples_trimmed_end = trimmed_end;
        outcome.output_samples = res->expected.output_samples.value;
        outcome.sample_rate = rate;
        outcome.channels = fmt.channels;
        outcome.channel_layout = fmt.channel_layout.value_or("");
        outcome.native_layout = res->native_layout();
        return outcome;
    }

    // ---- the delays, and the video's end ----

    // AudioProcessingStep._baked_delay_ms
    double exact_delay(const mux::PlanItem &item) {
        double offset = 0;
        if (item.track.source == "Source 1") {
            if (!source1_read_) {
                source1_read_ = true;
                if (auto info = media::read_mkv_info(n_.mkvmerge, n_.source1, n_.log, n_.cancel))
                    source1_info_ = std::move(*info);
            }
            offset = audio::source1_audio_offset_ms(source1_info_, item.track.id);
        }
        return audio::exact_delay_ms(n_.delays, item.track.source, item.sync_to, offset);
    }

    Ms mkvmerge_delay(const mux::PlanItem &item) const {
        return audio::mkvmerge_delay(n_.delays, item.track.source, item.sync_to, item.container_delay_ms);
    }

    // AudioProcessingStep._end_cap: the output samples before the video's end, when the end is trimmed
    Result<std::optional<Samples>> end_cap(const mux::PlanItem &item, int64_t rate) {
        if (!n_.trim_to_video_end || item.track.source == "Source 1") return std::optional<Samples>();
        const auto end = video_end();
        if (!end) return std::unexpected(end.error());
        if (!*end) return std::optional<Samples>();
        const auto cap = audio::end_cap_samples(audio::ms_to_ns(**end), rate);
        if (!cap) return std::unexpected(cap.error());
        return std::optional(*cap);
    }

    // AudioProcessingStep._output_video_end_ms: looked up once in a job
    Result<std::optional<double>> video_end() {
        if (video_end_checked_) return video_end_ms_;
        video_end_checked_ = true;
        const subtitles::FrameTable *table = n_.source1_frames();
        if (cancelled()) return stopped();
        if (!table) {
            log_msg(Msg::AudioNoVideoEnd, LogLevel::Warning,
                    "[WARNING] [AudioProcessing] Could not read Source 1's real frame timestamps — no audio track is "
                    "trimmed to the video end (FLAC or cut in its codec).");
            return video_end_ms_;
        }
        const auto end =
            audio::output_video_end_ms(table->times_ms(), static_cast<double>(n_.delays.global_shift.value));
        if (!end) return std::unexpected(end.error());
        video_end_ms_ = *end;
        say(std::format("[AudioProcessing] Video end for trimming: {:.3f} ms ({} frames, from {}; container "
                        "timestamps are whole ms)",
                        *end, table->size(), table->origin()));
        return video_end_ms_;
    }

    // AudioProcessingStep._probe_stream: a file's first audio stream as ffprobe reads it. A raw TrueHD or DTS
    // stream needs a long look before its profile (Atmos, DTS:X, MA) is sure.
    std::optional<audio::StreamFacts> probe(const std::optional<std::string> &path) const {
        std::error_code ignored;
        if (!path || !fs::exists(*path, ignored)) return std::nullopt;
        const auto printed =
            media::run_tool({n_.ffprobe, "-v", "error", "-analyzeduration", "10M", "-probesize", "50M", "-print_format",
                             "json", "-show_streams", "-select_streams", "a:0", *path},
                            n_.log, n_.cancel);
        if (!printed || printed->empty()) return std::nullopt;
        return audio::first_stream_facts(*printed);
    }

    Needs n_;
    std::vector<std::string> &skips_, &failures_, &conversions_, &cut_failures_, &warnings_;
    bool source1_read_ = false;
    media::MkvInfo source1_info_;
    bool video_end_checked_ = false;
    std::optional<double> video_end_ms_;
};

} // namespace

const subtitles::FrameTable *Engine::job_frame_table(JobRun &run, const std::string &video) {
    if (const auto held = run.frame_tables.find(video); held != run.frame_tables.end())
        return held->second ? &*held->second : nullptr;
    const std::string name = py::path_name(video);
    say(std::format("[FrameGrid] Reading frame timestamps of {} (ffms2 index)...", name));
    std::optional<subtitles::FrameTable> table;
    // the index is kept in the job's work folder: read again by the later steps, gone with the job
    const std::string folder = py::path_join(run.temp, "ffindex");
    std::error_code ignored;
    fs::create_directories(folder, ignored);
    Error why{Msg::FrameIndexFailed, {}};
    if (const auto index_file = media::frame_index_path(video, folder); !index_file) {
        why = index_file.error();
    } else if (auto read = subtitles::read_frame_table(video, *index_file, &cancel_); !read) {
        why = read.error();
    } else {
        table = std::move(*read);
    }
    if (!table && !cancel_.load())
        log_line({LogLevel::Warning,
                  why.code,
                  {},
                  "[FrameGrid] WARNING: could not read real frame timestamps: " + why.text,
                  false});
    if (cancel_.load()) return nullptr; // (not kept: a job that was stopped reads nothing again)
    auto &slot = run.frame_tables[video] = std::move(table);
    if (!slot) return nullptr;
    say(std::format("[FrameGrid] {}: {}", name, slot->label()));
    return &*slot;
}

Engine::StepEnd Engine::audio_step(JobRun &run) {
    const auto failed = [](std::string why) {
        return StepEnd{Status::Failed, false, Msg::JobStepFailed, std::move(why)};
    };

    // ---- a source whose delay drifts: found, said, not corrected (_log_disconnected_drift) ----
    for (const char *kind : {"PAL", "Linear"})
        for (const StepOutcome::Drift &drift : run.analysis.drift)
            if (drift.kind == kind)
                log_msg(Msg::AudioDriftKept, LogLevel::Warning,
                        "[Drift] {} drift detected in {} ({:+.2f} ms/s); correction is disconnected (switch {}), so "
                        "its audio keeps the analysis delay and will drift. See docs/plans/drift-correction.md.",
                        drift.kind, drift.source, drift.rate,
                        settings_.get_bool("analysis.drift_correction_enabled") ? "on" : "off");
    // ---- a stepped source's edit list found and checked (correction_step.cpp), and its check
    // (StepValidator.validate_correction): a source whose subtitles alone were to be moved has one ----
    if (settings_.get_bool("analysis.stepping_enabled") && !run.analysis.stepping_plans.empty()) {
        say("--- Advanced Audio Correction ---");
        if (StepEnd end = correction_step(run); end.status != Status::Ok) return end;
        std::string missing;
        for (const StepOutcome::SteppingPlan &plan : run.analysis.stepping_plans)
            if (plan.subs_only && !run.stepping_edls.contains(plan.source))
                missing += std::format("\n  - Stepping correction (subs-only) failed for {}: No EDL stored for "
                                       "subtitle adjustment",
                                       plan.source);
        if (!missing.empty())
            return StepEnd{Status::Failed, true, Msg::JobStepFailed, "Audio correction validation failed:" + missing};
    }

    std::vector<size_t> audio;
    for (size_t at = 0; at < run.items.size(); ++at)
        if (run.items[at].track.type == mux::TrackType::Audio && !run.items[at].is_preserved) audio.push_back(at);

    if (!audio.empty()) {
        AudioStep::Needs needs;
        needs.ffmpeg = tool_path("ffmpeg", true);
        needs.ffprobe = tool_path("ffprobe", true);
        needs.mkvmerge = extract_tools().mkvmerge;
        needs.log = tool_log_options();
        needs.cancel = &cancel_;
        needs.trim_to_video_end = settings_.get_bool("mux.trim_audio_to_video_duration");
        needs.remove_dialnorm = settings_.get_bool("mux.apply_dialog_norm_gain");
        needs.source1 = run.job->sources.front().path;
        needs.temp = run.temp;
        needs.delays = {run.analysis.delays, run.analysis.raw_delays, run.analysis.global_shift,
                        run.analysis.raw_global_shift_ms};
        needs.source1_frames = [this, &run] { return job_frame_table(run, run.job->sources.front().path); };
        needs.corrections = &run.stepping_corrections;
        needs.source1_audio_delay = run.analysis.source1_audio_delay;
        needs.corrected_label = settings_.get_text("analysis.stepping_corrected_track_label");
        needs.preserved_label = settings_.get_text("analysis.stepping_preserved_track_label");
        needs.originals_made_ready = settings_.get_bool("analysis.stepping_seam_placement");
        needs.issues = &run.stepping_issues;
        AudioStep step(std::move(needs), run.flac_conversion_skips, run.flac_conversion_failures, run.flac_conversions,
                       run.passthrough_cut_failures, run.passthrough_warnings);

        std::string strict;
        for (const std::string &arg : audio::strict_decode_args()) strict += (strict.empty() ? "" : " ") + arg;
        say(std::format("[AudioProcessing] FLAC conversions decode strictly ({}): a damaged or lossy frame fails that "
                        "track and its original is kept.",
                        strict));
        for (const size_t at : audio) {
            auto outcome = step.process(run.items[at]);
            if (cancel_.load()) return StepEnd{Status::Cancelled, false, Msg::JobStopped, {}};
            if (!outcome) return failed(outcome.error().text);
            run.audio_results.push_back(std::move(*outcome));
        }
        // the originals kept beside corrected tracks: after the job's other tracks, each cut in its own codec
        for (mux::PlanItem &original : step.kept_originals) run.items.push_back(std::move(original));
        for (mux::PlanItem &item : run.items) {
            if (item.track.type != mux::TrackType::Audio || !item.is_preserved) continue;
            auto outcome = step.keep_original(item);
            if (cancel_.load()) return StepEnd{Status::Cancelled, false, Msg::JobStopped, {}};
            if (!outcome) return failed(outcome.error().text);
            run.audio_results.push_back(std::move(*outcome));
        }

        int64_t flac = 0, cut = 0, kept = 0, corrected = 0;
        for (const audio::TrackOutcome &result : run.audio_results) {
            flac += result.route == "flac" && result.ok;
            cut += result.route == "passthrough" && result.ok;
            kept += result.route == "untouched" || (result.route == "passthrough" && !result.ok);
            corrected += result.route == "corrected";
        }
        say(std::format("[AudioProcessing] Done: {} track(s) baked into FLAC, {} cut in their codec, {} untouched, {} "
                        "corrected.",
                        flac, cut, kept, corrected));
    }

    // ---- the check (StepValidator.validate_audio_processing): every audio track has one outcome; a track that
    // was to be FLAC is one, with its file and the file it was made from, or is listed as skipped or failed; a
    // delay in the samples means a FLAC ----
    std::vector<std::string> errors;
    std::error_code ec;
    size_t outcomes = 0;
    for (const audio::TrackOutcome &result : run.audio_results) outcomes += !result.preserved_original;
    for (const size_t at : audio) {
        const mux::PlanItem &item = run.items[at];
        const std::string label = audio::track_label(item.track.source, item.track.id, item.is_preserved);
        if (item.flac_converted) {
            if (!item.extracted_path || !fs::exists(*item.extracted_path, ec) ||
                py::lower_ascii(fs::path(*item.extracted_path).extension().string()) != ".flac")
                errors.push_back(std::format("{}: converted but FLAC file missing at {}", label,
                                             item.extracted_path.value_or("None")));
            if (!item.original_extracted_path || !fs::exists(*item.original_extracted_path, ec))
                errors.push_back(std::format("{}: converted but original extraction missing at {}", label,
                                             item.original_extracted_path.value_or("None")));
            if (item.track.codec_id != "A_FLAC")
                errors.push_back(
                    std::format("{}: converted but codec_id is '{}', expected 'A_FLAC'", label, item.track.codec_id));
        } else if (item.convert_to_flac && !item.is_corrected) {
            // (a track put right by stepping correction is a FLAC and answers the tick. The Python check does
            // not count it and ends the job: fixed here, the plan.)
            const auto listed = [&](const std::vector<std::string> &entries) {
                return std::any_of(entries.begin(), entries.end(),
                                   [&](const std::string &entry) { return entry.starts_with(label + ":"); });
            };
            if (!listed(run.flac_conversion_skips) && !listed(run.flac_conversion_failures))
                errors.push_back(label +
                                 ": flagged for FLAC conversion but neither converted nor recorded as skipped/failed");
        }
    }
    if (outcomes != audio.size())
        errors.push_back(std::format("{} audio tracks but {} audio processing outcomes", audio.size(), outcomes));
    for (const size_t at : audio) {
        const mux::PlanItem &item = run.items[at];
        const std::string label = audio::track_label(item.track.source, item.track.id, item.is_preserved);
        if (item.delay_baked && !(item.flac_converted || item.is_corrected))
            errors.push_back(label + ": delay baked but not a converted FLAC");
        if (!run.stepping_corrections.contains(item.track.source)) continue;
        // (of two outcomes with one label the later one counts)
        const audio::TrackOutcome *outcome = nullptr;
        for (const audio::TrackOutcome &result : run.audio_results)
            if (result.label == label) outcome = &result;
        if (!outcome || outcome->route != "corrected") {
            errors.push_back(label + ": stepping EDL ready but not applied");
        } else if (!outcome->ok) {
            if (!std::any_of(run.flac_conversion_failures.begin(), run.flac_conversion_failures.end(),
                             [&](const std::string &entry) { return entry.starts_with(label + ":"); }))
                errors.push_back(label + ": stepping correction failed without a report");
        } else if (!(item.delay_baked && item.extracted_path && fs::exists(*item.extracted_path, ec))) {
            errors.push_back(
                std::format("{}: stepping-corrected FLAC missing at {}", label, item.extracted_path.value_or("None")));
        }
    }
    if (!errors.empty()) {
        std::string all = "Audio processing validation failed:";
        for (const std::string &error : errors) all += "\n  - " + error;
        return StepEnd{Status::Failed, true, Msg::JobStepFailed, std::move(all)};
    }
    return {};
}

} // namespace vsg
