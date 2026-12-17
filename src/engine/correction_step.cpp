// Stepping correction in a job: for every stepped source the analysis
// noted (a source whose delay against Source 1 changes at a few places),
// the places are found in the source's own audio, made exact by the
// pictures, checked against Source 1, and the edit list made of them is
// left in the job's record:
//
//   stepping_edls         for the source's subtitles (the subtitle step)
//   stepping_corrections  for its audio, once a trial track made with the
//                         edit list matched Source 1 window by window (the
//                         audio step's "corrected" route)
//
// Nothing is changed here. A source whose places cannot be found, or whose
// trial track does not match, keeps the one delay the analysis gave it, and
// the job's result says so.
//
// A port of the Python app's
// vsg_core/orchestrator/steps/audio_correction_step.py (AudioCorrectionStep)
// and vsg_core/correction/stepping/run.py (run_stepping_correction), which
// the Python job runs at the start of its audio step. The rules are
// stepping/*.h's (the parts `vsg stepping ...` runs one by one); here is
// their order, and the log lines are the Python app's.
//
// Not the Python job's: it fetches the speech model when the machine has
// none. Here a model is fetched with `vsg models fetch speech`, and a job
// without it says so and goes on without asking the tracks.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>

#include "analysis/decode.h"
#include "analysis/tracks.h"
#include "base/log.h"
#include "base/pytext.h"
#include "engine/engine.h"
#include "engine/job_run.h"
#include "engine/stepping_sessions.h"
#include "media/frame_index.h"
#include "media/frames.h"
#include "media/mkv_info.h"
#include "media/run_tool.h"
#include "media/stream_tool.h"
#include "media/video_properties.h"
#include "mux/extract.h"
#include "stepping/boundary.h"
#include "stepping/data_io.h"
#include "stepping/decode.h"
#include "stepping/edl.h"
#include "stepping/frame_refine.h"
#include "stepping/place.h"
#include "stepping/scene.h"
#include "stepping/seam.h"
#include "stepping/sequence.h"
#include "stepping/speech.h"
#include "stepping/verify.h"

namespace vsg {

namespace fs = std::filesystem;

namespace {

void say(std::string text) {
    log_line({LogLevel::Info, Msg::None, {}, std::move(text), false});
}

void say_all(std::vector<std::string> &lines) {
    for (std::string &line : lines) say(std::move(line));
    lines.clear();
}

// A decode's bytes as 32-bit floats; nothing when they do not make whole samples.
std::optional<std::vector<float>> floats_of(const std::vector<uint8_t> &bytes, bool whole_only) {
    if (whole_only && bytes.size() % sizeof(float) != 0) return std::nullopt;
    std::vector<float> samples(bytes.size() / sizeof(float));
    if (!samples.empty()) std::memcpy(samples.data(), bytes.data(), samples.size() * sizeof(float));
    return samples;
}

} // namespace

Engine::StepEnd Engine::correction_step(JobRun &run) {
    say("--- Segmented (Stepping) Audio Correction Phase ---");
    // (what the Python step raises ends the job)
    const auto fatal = [](const std::string &why) {
        log_line({LogLevel::Error, Msg::JobStepFailed, {}, "[FATAL] Audio correction failed: " + why, false});
        return StepEnd{Status::Failed, false, Msg::JobStepFailed, "Audio correction failed: " + why};
    };
    const StepEnd stopped{Status::Cancelled, false, Msg::JobStopped, {}};
    const auto not_applied = [&run](const std::string &source, const std::string &why) {
        run.stepping_issues.push_back(
            {source, "correction_not_applied", "high",
             std::format("Stepping detected in {} but not corrected ({}); its audio keeps the first segment's delay",
                         source, why)});
    };

    const std::string ffprobe = tool_path("ffprobe", true), ffmpeg = tool_path("ffmpeg", true);
    const std::string mkvmerge = extract_tools().mkvmerge;
    const std::string source1 = run.job->sources.front().path;
    const std::string index_folder = py::path_join(run.temp, "ffindex");
    const int device = static_cast<int>(settings_.get_int("gpu.device"));
    std::vector<std::string> lines;

    // a video as it was looked at, once in a job (run.py's _get_or_detect_video_props)
    const auto facts_of = [&](const std::string &name, const std::string &video) {
        const media::VideoProperties *props = nullptr;
        if (name == "Source 1") {
            if (!run.source1_properties)
                run.source1_properties =
                    media::detect_video_properties(video, ffprobe, mediainfo_path(), tool_log_options(), &cancel_);
            props = &*run.source1_properties;
        } else {
            if (!run.video_properties.contains(name))
                run.video_properties[name] =
                    media::detect_video_properties(video, ffprobe, mediainfo_path(), tool_log_options(), &cancel_);
            props = &run.video_properties[name];
        }
        return stepping::VideoFacts{props->codec_name.value_or(""), props->content_type, props->fps};
    };

    for (const StepOutcome::SteppingPlan &plan : run.analysis.stepping_plans) {
        const std::string &key = plan.source;
        const std::string track_key = std::format("{}_{}", key, plan.track_id);
        const auto source = std::find_if(run.job->sources.begin(), run.job->sources.end(),
                                         [&](const jobs::Source &one) { return one.name == key; });
        if (source == run.job->sources.end()) continue;
        const std::string &source_path = source->path;

        size_t targets = 0;
        for (const mux::PlanItem &item : run.items)
            targets += item.track.source == key && item.track.type == mux::TrackType::Audio && !item.is_preserved;
        if (targets == 0 && !plan.subs_only) {
            say(std::format("[SteppingCorrection] Skipping {}: no audio tracks to correct.", key));
            continue;
        }

        // ---- what the analysis kept ----
        if (plan.data_path.empty()) {
            say(std::format("[SteppingCorrection] ERROR: No dense data for {}. Cannot proceed.", track_key));
            continue;
        }
        say(std::format("[SteppingCorrection] Loading dense data from {}...", py::path_name(plan.data_path)));
        const auto data = stepping::load_stepping_data(plan.data_path);
        if (!data) return fatal(data.error().text);
        say(std::format("  {} windows, {} clusters", data->windows.size(), data->clusters.size()));

        // ---- the stretches in which the delay changes (the source's own chapter marks let a small group be
        // given back) ----
        const bool noise_recovery = settings_.get_bool("analysis.stepping_noise_recovery_enabled");
        std::vector<double> chapter_times;
        if (noise_recovery) {
            const auto said = media::run_tool({ffprobe, "-v", "error", "-show_chapters", "-of", "json", source_path},
                                              tool_log_options(), &cancel_);
            if (cancel_.load()) return stopped;
            if (said) chapter_times = stepping::chapter_times_of(*said, lines);
            say_all(lines);
        }
        const std::vector<stepping::TransitionZone> zones =
            stepping::find_transition_zones(*data, plan.valid_clusters, noise_recovery, chapter_times, lines);
        say_all(lines);
        if (zones.empty()) {
            say("[SteppingCorrection] No transitions found. Audio delay appears uniform.");
            continue;
        }

        // ---- the track the delays were measured on, as the extraction left it; taken out now when the output
        // has none of it (run.py's _find_analysis_track) ----
        std::string analysis_path;
        for (const mux::PlanItem &item : run.items)
            if (item.track.type == mux::TrackType::Audio && item.track.source == key &&
                item.track.id == plan.track_id && item.extracted_path)
                analysis_path = *item.extracted_path;
        if (analysis_path.empty()) {
            say(std::format("[SteppingCorrection] Analysis track {} not in layout — extracting internally...",
                            track_key));
            auto internal = mux::extract_tracks(source_path, run.temp, extract_tools(), key + "_internal",
                                                std::vector<int64_t>{plan.track_id}, tool_log_options(), &cancel_);
            if (cancel_.load()) return stopped;
            if (!internal) {
                log_line(
                    {LogLevel::Error,
                     internal.error().code,
                     {},
                     std::format("[ERROR] Internal extraction failed for {}: {}", track_key, internal.error().text),
                     false});
                continue;
            }
            if (internal->empty()) continue;
            analysis_path = internal->front().path;
        }
        const auto listed = media::read_mkv_info(mkvmerge, analysis_path, tool_log_options(), &cancel_);
        if (cancel_.load()) return stopped;
        const auto stream = listed ? analysis::audio_stream_for(*listed, "") : std::nullopt;
        if (!stream) {
            log_msg(Msg::SteppingAudioUnreadable, LogLevel::Error, "[ERROR] No audio stream in {}", analysis_path);
            continue;
        }
        const int64_t stream_index = static_cast<int64_t>(stream->first);
        const auto probed = media::run_tool(stepping::audio_properties_command(ffprobe, analysis_path, stream_index),
                                            tool_log_options(), &cancel_);
        if (cancel_.load()) return stopped;
        if (!probed) return fatal(probed.error().text);
        const auto properties = stepping::audio_properties_of(*probed);
        if (!properties) return fatal(properties.error().text);
        const int64_t rate = properties->sample_rate;
        auto pcm = stepping::decode_to_memory(analysis_path, stream_index, rate, 1, ffmpeg, lines, &cancel_);
        say_all(lines);
        if (cancel_.load()) return stopped;
        if (!pcm) continue;

        // ---- Source 1's audio as the analysis decodes it: the seams are found against it, and the cuts checked ----
        const std::string ref_lang = analysis::normalize_lang(settings_.get_text("analysis.lang_source1")).value_or("");
        const auto info1 = media::read_mkv_info(mkvmerge, source1, tool_log_options(), &cancel_);
        if (cancel_.load()) return stopped;
        // the track the analysis measured against (the one picked in the set-up, when one is), else as it chose
        std::optional<std::pair<size_t, int64_t>> ref_stream;
        if (info1 && run.analysis.source1_ref_index) {
            std::vector<int64_t> audio_ids;
            for (const media::MkvTrack &track : info1->tracks)
                if (track.type == "audio") audio_ids.push_back(track.id);
            const int64_t at = *run.analysis.source1_ref_index;
            if (at >= 0 && at < static_cast<int64_t>(audio_ids.size()))
                ref_stream = std::pair{static_cast<size_t>(at), audio_ids[static_cast<size_t>(at)]};
        } else if (info1) {
            ref_stream = analysis::audio_stream_for(*info1, ref_lang);
        }
        const bool by_seam = settings_.get_bool("analysis.stepping_seam_placement");
        std::vector<stepping::SplicePoint> points;
        std::optional<std::vector<float>> ref_audio; // (the seam's way decodes it here; the check then has it)
        if (by_seam) {
            // ---- the seam's way (the app's own): where the delay really changes, the pictures' count, and a
            // place in the seam that is quiet in every track to be corrected ----
            const bool soxr = settings_.get_bool("analysis.use_soxr");
            if (!ref_stream) {
                say("[SteppingCorrection] Source 1 has no audio stream to find the seams against.");
                not_applied(key, "Source 1 has no audio to find the seams against");
                continue;
            }
            auto ref = analysis::decode_audio(source1, static_cast<int64_t>(ref_stream->first),
                                              analysis::kDefaultSampleRate, soxr, ffmpeg, &cancel_);
            if (cancel_.load()) return stopped;
            if (!ref) return fatal(ref.error().text);
            auto measured = analysis::decode_audio(analysis_path, stream_index, analysis::kDefaultSampleRate, soxr,
                                                   ffmpeg, &cancel_);
            if (cancel_.load()) return stopped;
            if (!measured) return fatal(measured.error().text);
            const std::vector<stepping::Seam> seams =
                stepping::find_seams(ref->samples, measured->samples, analysis::kDefaultSampleRate, zones, lines);
            say_all(lines);
            if (std::any_of(seams.begin(), seams.end(), [](const stepping::Seam &s) { return !s.found; })) {
                say("[SteppingCorrection] A seam was not found in the audio — skipping correction.");
                not_applied(key, "the place where the delay changes was not found in the audio");
                continue;
            }
            // the pictures, where both videos can be matched frame for frame: they must count the audio's frames
            bool pictures_disagree = false;
            if (settings_.get_bool("analysis.stepping_frame_refinement_enabled")) {
                const auto matchable = [&](const std::string &file) {
                    const auto said =
                        media::run_tool(stepping::video_probe_command(ffprobe, file), tool_log_options(), &cancel_);
                    return said && stepping::can_detect_scenes(*said);
                };
                std::optional<stepping::PictureSource> one_video, two_video;
                if (matchable(source1) && matchable(source_path)) {
                    std::error_code made;
                    fs::create_directories(index_folder, made);
                    const auto index1 = media::frame_index_path(source1, index_folder);
                    const auto index2 = media::frame_index_path(source_path, index_folder);
                    if (index1 && index2) {
                        one_video.emplace(source1, *index1, &cancel_);
                        two_video.emplace(source_path, *index2, &cancel_);
                    }
                }
                if (cancel_.load()) return stopped;
                if (!one_video || !two_video || !one_video->ok() || !two_video->ok()) {
                    say("[Pictures] The two videos cannot be matched frame for frame: the seams are the audio's "
                        "alone.");
                } else {
                    for (const stepping::Seam &seam : seams) {
                        const double from = seam.before_end_s - 8.0, to = seam.after_start_s + 8.0;
                        const auto src_block = two_video->block(from, to);
                        const auto ref_block =
                            one_video->block(from + seam.delay_before_ms / 1000, to + seam.delay_after_ms / 1000);
                        if (cancel_.load()) return stopped;
                        if (src_block.pictures.empty() || ref_block.pictures.empty()) {
                            say(std::format("[Pictures] Transition {}: the frames could not be read.", seam.index));
                            continue;
                        }
                        const int64_t count = static_cast<int64_t>(src_block.pictures.size());
                        const int64_t side = std::llround((8.0 - 1.5) * two_video->fps());
                        const stepping::SideOffset before =
                            stepping::side_offset(ref_block.pictures, src_block.pictures, 0, side);
                        const stepping::SideOffset after =
                            stepping::side_offset(ref_block.pictures, src_block.pictures, count - side, count);
                        if (!before.clear || !after.clear) {
                            say(std::format("[Pictures] Transition {}: the pictures do not move enough to count frames "
                                            "by; the seam is the audio's alone.",
                                            seam.index));
                            continue;
                        }
                        const stepping::SequenceComparison found =
                            stepping::compare_sequences(ref_block.pictures, ref_block.first, src_block.pictures,
                                                        src_block.first, before.offset, after.offset);
                        const int64_t expected =
                            std::llround((seam.delay_after_ms - seam.delay_before_ms) / 1000 * one_video->fps());
                        const bool agrees = found.net() == -expected;
                        say(std::format("[Pictures] Transition {}: the source {} {} frame(s) by its pictures; the "
                                        "audio's step is {} frame(s): {}",
                                        seam.index, found.net() > 0 ? "has" : "lacks", std::abs(found.net()),
                                        std::abs(expected), agrees ? "they agree" : "THEY DO NOT AGREE"));
                        for (const stepping::SequenceDifference &d : found.differences)
                            say(std::format(
                                "[Pictures]   Source 1 has {} frame(s) of its own there, the source {}; the "
                                "same sequence goes on at Source 1's frame {} = the source's frame {}",
                                d.ref_alone, d.src_alone, d.ref_resumes, d.src_resumes));
                        pictures_disagree = pictures_disagree || !agrees;
                    }
                }
            }
            if (pictures_disagree) {
                say("[SteppingCorrection] The pictures do not count the frames the audio's step makes — skipping "
                    "correction.");
                not_applied(key, "the two videos' pictures and the audio do not agree on a step's size");
                continue;
            }
            // every audio track of the source that goes into the output must be quiet where an edit goes
            std::vector<std::vector<float>> held;
            std::vector<std::string> labels;
            for (const mux::PlanItem &item : run.items) {
                if (item.track.source != key || item.track.type != mux::TrackType::Audio || item.is_preserved ||
                    !item.extracted_path)
                    continue;
                auto decoded = analysis::decode_audio(*item.extracted_path, 0, analysis::kDefaultSampleRate, soxr,
                                                      ffmpeg, &cancel_);
                if (cancel_.load()) return stopped;
                if (!decoded) return fatal(decoded.error().text);
                held.push_back(std::move(decoded->samples));
                labels.push_back(
                    std::format("{} track {} ({}, {})", key, item.track.id, item.track.lang, item.track.codec_id));
            }
            std::vector<stepping::PlaceTrack> tracks;
            for (size_t k = 0; k < held.size(); k++) tracks.push_back({labels[k], held[k]});
            const std::vector<stepping::Placement> placed =
                stepping::place_edits(seams, tracks, analysis::kDefaultSampleRate, lines);
            say_all(lines);
            if (std::any_of(placed.begin(), placed.end(), [](const stepping::Placement &p) { return !p.placed; })) {
                say("[SteppingCorrection] An edit has no place that is quiet in every track to be corrected — "
                    "skipping correction.");
                not_applied(key, "an edit has no place that is quiet in every track to be corrected");
                continue;
            }
            points = stepping::splice_points_of(seams, placed);
            for (analysis::Note &note : ref->log) log_line({note.level, note.code, {}, std::move(note.text), false});
            ref_audio = std::move(ref->samples);
        } else {
            // ---- the place to cut in every stretch (boundary.h) ----
            stepping::RefineSettings refine;
            refine.stepping_scene_detection_enabled = settings_.get_bool("analysis.stepping_scene_detection_enabled");
            refine.stepping_silence_search_window_s = settings_.get_number("analysis.stepping_silence_search_window_s");
            refine.stepping_silence_threshold_db = settings_.get_number("analysis.stepping_silence_threshold_db");
            refine.stepping_silence_min_duration_ms = settings_.get_number("analysis.stepping_silence_min_duration_ms");
            refine.stepping_silero_vad_enabled = settings_.get_bool("analysis.stepping_silero_vad_enabled");
            refine.stepping_transient_detection_enabled =
                settings_.get_bool("analysis.stepping_transient_detection_enabled");
            refine.stepping_transient_threshold = settings_.get_number("analysis.stepping_transient_threshold");
            refine.stepping_snap_to_video_frames = settings_.get_bool("analysis.stepping_snap_to_video_frames");
            refine.stepping_video_snap_max_offset_s = settings_.get_number("analysis.stepping_video_snap_max_offset_s");

            stepping::RefineInputs inputs;
            // the source's own video, when it is of a kind the scene detection reads
            inputs.has_video_path = true;
            std::optional<stepping::SceneSource> scenes;
            if (refine.stepping_scene_detection_enabled) {
                const auto said =
                    media::run_tool(stepping::video_probe_command(ffprobe, source_path), tool_log_options(), &cancel_);
                if (cancel_.load()) return stopped;
                if (said && stepping::can_detect_scenes(*said)) {
                    std::error_code made;
                    fs::create_directories(index_folder, made);
                    if (const auto index_file = media::frame_index_path(source_path, index_folder)) {
                        scenes.emplace(source_path, *index_file, &cancel_);
                        inputs.video_usable = true;
                        inputs.detect_scenes = [&](double scan_start_s, double scan_end_s,
                                                   std::vector<std::string> &into) {
                            return scenes->detect(scan_start_s, scan_end_s, into);
                        };
                    }
                }
            }
            if (refine.stepping_snap_to_video_frames)
                inputs.ref_video_packets = [&]() -> std::string {
                    const auto said = media::run_tool(stepping::keyframe_probe_command(ffprobe, source1),
                                                      tool_log_options(), &cancel_);
                    return said ? *said : std::string();
                };
            // The speech model, and with it every audio track of the source looked at where a cut falls (the Python
            // job looks at the tracks only when it has the model).
            std::unique_ptr<SpeechSession> speech;
            if (refine.stepping_silero_vad_enabled) {
                const std::string model = where().speech_model + "/silero_vad.jit";
                if (!fs::exists(model)) {
                    log_msg(
                        Msg::SteppingSpeechModelMissing, LogLevel::Warning,
                        "[SteppingCorrection] The speech model is not there ({}): the source's audio tracks are not "
                        "looked at where a cut falls. It is fetched with: vsg models fetch speech",
                        model);
                } else if (auto started = SpeechSession::start(model, device, cancel_); !started) {
                    if (cancel_.load()) return stopped;
                    log_msg(
                        Msg::SteppingSpeechModelMissing, LogLevel::Warning,
                        "[SteppingCorrection] The speech model could not be started ({}): the source's audio tracks "
                        "are not looked at where a cut falls",
                        started.error().text);
                } else {
                    speech = std::move(*started);
                }
            }
            if (speech) {
                if (const auto info = media::read_mkv_info(mkvmerge, source_path, tool_log_options(), &cancel_))
                    inputs.track_streams = stepping::audio_track_map(info->tracks);
                if (cancel_.load()) return stopped;
                inputs.decode_window = [&](int64_t index, double start_s, double duration_s,
                                           int64_t sample_rate) -> std::optional<std::vector<float>> {
                    std::vector<uint8_t> bytes;
                    const auto ran = media::run_tool_bytes(
                        stepping::window_decode_command(ffmpeg, source_path, index, start_s, duration_s, sample_rate),
                        [&](std::span<const uint8_t> piece) { bytes.insert(bytes.end(), piece.begin(), piece.end()); },
                        &cancel_);
                    if (!ran) return std::nullopt;
                    return floats_of(bytes, false);
                };
                inputs.speech_window = [&](int64_t index, double edit_time_s) -> std::optional<std::vector<float>> {
                    std::vector<uint8_t> bytes;
                    const auto ran = media::run_tool_bytes(
                        stepping::speech_decode_command(ffmpeg, source_path, index, edit_time_s),
                        [&](std::span<const uint8_t> piece) { bytes.insert(bytes.end(), piece.begin(), piece.end()); },
                        &cancel_);
                    // (bytes that do not make whole samples: numpy refuses them, and the track is one that did not
                    // decode)
                    if (!ran) return std::nullopt;
                    return floats_of(bytes, true);
                };
                inputs.speech_probabilities = [&](std::span<const float> pcm_16k) {
                    return speech->probabilities(pcm_16k);
                };
            }
            auto found = stepping::refine_boundaries(zones, *pcm, rate, refine, inputs, lines);
            say_all(lines);
            if (speech)
                if (const auto ended = speech->finish(); !ended && !cancel_.load()) log_error(ended.error());
            if (cancel_.load()) return stopped;
            if (!found) return fatal(found.error().text);
            if (found->empty()) {
                say("[SteppingCorrection] Boundary refinement produced no splice points.");
                continue;
            }

            // ---- each place made exact by the two videos' pictures (frame_refine.h) ----
            stepping::FrameRefineInputs frames;
            frames.enabled = settings_.get_bool("analysis.stepping_frame_refinement_enabled");
            frames.has_src1_video = frames.has_src2_video = true;
            frames.src1 = facts_of("Source 1", source1);
            if (cancel_.load()) return stopped;
            frames.src2 = facts_of(key, source_path);
            if (cancel_.load()) return stopped;
            std::optional<media::FrameReader> readers[2];
            std::unique_ptr<PictureSession> pictures;
            frames.open = [&]() -> Result<stepping::RefineClips> {
                std::error_code made;
                fs::create_directories(index_folder, made);
                size_t largest = 0;
                for (const int which : {0, 1}) {
                    const std::string &video = which == 0 ? source1 : source_path;
                    const auto index_file = media::frame_index_path(video, index_folder);
                    if (!index_file) return std::unexpected(index_file.error());
                    auto reader = media::FrameReader::open(video, *index_file, &cancel_);
                    if (!reader) return std::unexpected(reader.error());
                    readers[which].emplace(std::move(*reader));
                    largest = std::max(largest, static_cast<size_t>(3) * static_cast<size_t>(readers[which]->width()) *
                                                    static_cast<size_t>(readers[which]->height()));
                }
                auto started =
                    PictureSession::start(largest, settings_.get_number("gpu.memory_share"), device, cancel_);
                if (!started) return std::unexpected(started.error());
                pictures = std::move(*started);
                stepping::RefineClips clips;
                clips.src1_frames = readers[0]->frames();
                clips.src2_frames = readers[1]->frames();
                clips.describe = [&](bool of_src2, std::span<const int64_t> wanted) {
                    return pictures->describe(*readers[of_src2 ? 1 : 0], wanted);
                };
                return clips;
            };
            points = stepping::refine_splice_points(std::move(*found), frames, lines);
            say_all(lines);
            if (pictures)
                if (const auto ended = pictures->finish(); !ended && !cancel_.load()) log_error(ended.error());
            readers[0].reset();
            readers[1].reset();
            if (cancel_.load()) return stopped;
        }

        // ---- each place against Source 1's audio (verify.h): what does not line up is a note for the job's
        // result, and stops nothing ----
        stepping::SourceOneAudio one;
        one.has_stream = ref_stream.has_value();
        one.file_name = py::path_name(source1);
        one.sample_rate = analysis::kDefaultSampleRate;
        one.decode = [&]() -> Result<std::vector<float>> {
            say_all(lines); // (what was said before the decode comes before the decode's own lines)
            if (ref_audio) return std::move(*ref_audio);
            auto ref =
                analysis::decode_audio(source1, static_cast<int64_t>(ref_stream->first), analysis::kDefaultSampleRate,
                                       settings_.get_bool("analysis.use_soxr"), ffmpeg, &cancel_);
            if (!ref) return std::unexpected(ref.error());
            for (analysis::Note &note : ref->log) log_line({note.level, note.code, {}, std::move(note.text), false});
            return std::move(ref->samples);
        };
        stepping::VerificationRun checked = stepping::run_splice_verification(one, *pcm, rate, points, lines);
        say_all(lines);
        if (cancel_.load()) return stopped;
        for (const stepping::QualityNote &note : checked.notes)
            run.stepping_issues.push_back({key, note.issue_type, note.severity, note.message});
        // (the seam's way: a cut that does not line up with Source 1 is not made)
        if (by_seam && !checked.issues.empty()) {
            say("[SteppingCorrection] A cut does not line up with Source 1 — skipping correction.");
            not_applied(key, "a cut does not line up with Source 1's audio");
            continue;
        }
        // a correction longer than the silence it is made in
        for (const stepping::SplicePoint &point : points) {
            const double overflow = point.boundary.zone_overflow_ms;
            if (!(overflow > 0)) continue;
            run.stepping_issues.push_back(
                {key, "silence_overflow", "medium",
                 point.silence_zone
                     ? std::format("Transition @ {:.3f}s: silence zone {:.0f}ms too small for {:.0f}ms correction — "
                                   "{:.0f}ms overflow into audio content",
                                   point.src2_time_s, point.silence_zone->duration_ms, std::fabs(point.correction_ms),
                                   overflow)
                     : std::format("Transition @ {:.3f}s: zone overflow", point.src2_time_s)});
        }

        // ---- the edit list: the first part's delay, then every place with the delay after it ----
        const auto anchor = stepping::anchor_of(*data);
        if (!anchor) return fatal("the stepping data has no group to start from");
        const std::vector<stepping::Cut> cuts = stepping::cuts_of(points);
        const std::vector<stepping::Segment> edl = stepping::build_segments(*anchor, cuts, lines);
        say_all(lines);
        if (edl.size() <= 1) {
            say("[SteppingCorrection] Only one segment — no stepping correction needed.");
            continue;
        }
        run.stepping_edls[key] = edl;
        if (plan.subs_only) {
            say(std::format("[SteppingCorrection] Subs-only mode — EDL with {} segments stored.", edl.size()));
            continue;
        }

        // ---- the trial track: the measured track with the edits made, one channel, a FLAC in the work folder
        // (audio_assembly.py's assemble_check_track) ----
        std::string named = key;
        std::replace(named.begin(), named.end(), ' ', '_');
        const std::string flac = py::path_join(run.temp, "qa_" + named + ".flac");
        const std::string raw = flac + ".s32";
        bool built = false;
        {
            const auto samples = stepping::assemble_check_samples(edl, *pcm, rate, py::path_name(flac), lines);
            say_all(lines);
            if (samples) {
                std::ofstream written(raw, std::ios::binary | std::ios::trunc);
                written.write(reinterpret_cast<const char *>(samples->data()),
                              static_cast<std::streamsize>(samples->size() * sizeof(int32_t)));
                written.close();
                if (written) {
                    const auto encoded = media::run_tool(
                        stepping::qa_encode_command(ffmpeg, raw, flac, rate, 1, "mono"), tool_log_options(), &cancel_);
                    built = encoded.has_value();
                }
                std::error_code gone;
                fs::remove(raw, gone);
                if (cancel_.load()) return stopped;
                say(built ? std::format("  [Assembly] ✓ {}", py::path_name(flac))
                          : std::string("  [Assembly] ERROR: FLAC encode failed"));
            }
        }
        std::vector<int32_t>().swap(*pcm);
        if (!built) {
            say("[SteppingCorrection] QA assembly failed.");
            not_applied(key, "the QA track could not be built");
            run.stepping_edls.erase(key);
            continue;
        }

        // ---- the trial track against Source 1, window by window (qa_check.py's verify_correction) ----
        say("  [QA] Running dense correlation on corrected audio...");
        stepping::QaOutcome outcome;
        if (!ref_stream) {
            say("  [QA] FAILED: Could not locate audio streams");
        } else {
            PairWork work;
            work.ref_path = source1;
            work.ref_stream = static_cast<int64_t>(ref_stream->first);
            work.tgt_path = flac;
            work.tgt_stream = 0;
            work.role = key;
            work.qa_min_match = settings_.get_number("analysis.stepping_qa_threshold");
            std::optional<EventCorrelation> correlated;
            Error error;
            const Status status = correlate_pair(work, correlated, error);
            if (status == Status::Cancelled) return stopped;
            if (status != Status::Ok || !correlated || correlated->methods.empty()) {
                // (the Python check takes whatever goes wrong here for a failed check)
                say(std::format("  [QA] FAILED with exception: {}", error.text));
            } else {
                outcome =
                    stepping::evaluate_qa(correlated->methods.front().results, 0,
                                          settings_.get_number("analysis.stepping_qa_min_accepted_pct"), false, lines);
                say_all(lines);
            }
        }
        if (!outcome.passed) {
            say("[SteppingCorrection] QA check FAILED — skipping correction.");
            not_applied(key, "the QA check failed");
            run.stepping_edls.erase(key);
            continue;
        }

        // ---- handed over: the audio step corrects every audio track of the source ----
        run.stepping_places[track_key] = points;
        run.stepping_corrections[key] = edl;
        say(std::format("[SteppingCorrection] QA passed — {} audio track(s) of {} will be corrected in Audio "
                        "Processing.",
                        targets, key));
    }

    // AudioCorrectionStep._validate_stepping_correction
    for (const StepOutcome::SteppingPlan &plan : run.analysis.stepping_plans) {
        if (plan.subs_only) continue;
        say(run.stepping_corrections.contains(plan.source)
                ? std::format("[Validation] Stepping EDL for {} verified; applied to its audio in Audio Processing.",
                              plan.source)
                : std::format("[Validation] No stepping correction for {}; its audio keeps the analysis delay.",
                              plan.source));
    }
    return {};
}

} // namespace vsg
