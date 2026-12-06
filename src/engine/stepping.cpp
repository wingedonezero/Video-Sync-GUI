// Stepping correction's parts as commands, each on a stepped source's kept
// analysis (the file `correlate --stepping-data` writes, and a job keeps in
// its work folder). The rules are stepping/*.h's; here a file is read, a
// rule asked, and what it said sent on with its log lines.

#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>

#include "analysis/decode.h"
#include "audio/edit_plan.h"
#include "base/pytext.h"
#include "engine/engine.h"
#include "engine/stepping_sessions.h"
#include "media/frame_index.h"
#include "media/frames.h"
#include "media/mkv_info.h"
#include "media/run_tool.h"
#include "media/stream_tool.h"
#include "media/video_properties.h"
#include "stepping/boundary.h"
#include "stepping/data_io.h"
#include "stepping/decode.h"
#include "stepping/edits.h"
#include "stepping/edl.h"
#include "stepping/frame_refine.h"
#include "stepping/scene.h"
#include "stepping/seam.h"
#include "stepping/sequence.h"
#include "stepping/speech.h"
#include "stepping/verify.h"

namespace vsg {

Status Engine::stepping_zones(const std::string &data_file, const std::vector<int64_t> &valid,
                              const std::string &chapters_of) {
    begin();
    const auto data = stepping::load_stepping_data(data_file);
    if (!data) {
        log_error(data.error());
        return finish("stepping zones", Status::Failed);
    }
    EventSteppingZones out;
    out.data_file = data_file;
    out.source_key = data->source_key;
    out.track_id = data->track_id;
    out.windows = static_cast<int64_t>(data->windows.size());
    out.clusters = static_cast<int64_t>(data->clusters.size());
    out.noise_points = static_cast<int64_t>(data->noise_points.size());

    // The groups: those named, each of which the file must have; or every group of the file.
    if (valid.empty()) {
        for (const analysis::ClusterDiagnostic &c : data->clusters) out.valid_clusters.push_back(c.cluster_id);
    } else {
        for (const int64_t id : valid) {
            bool found = false;
            for (const analysis::ClusterDiagnostic &c : data->clusters) found = found || c.cluster_id == id;
            if (!found) {
                log_msg(Msg::SteppingRequestInvalid, LogLevel::Error, "The stepping data has no group {}", id);
                return finish("stepping zones", Status::Failed);
            }
        }
        out.valid_clusters = valid;
    }

    std::vector<std::string> lines;
    if (!chapters_of.empty()) {
        // (run.py's _extract_chapter_times)
        const auto said =
            media::run_tool({tool_path("ffprobe", true), "-v", "error", "-show_chapters", "-of", "json", chapters_of},
                            tool_log_options(), &cancel_);
        if (!said) {
            log_error(said.error());
            return finish("stepping zones", cancel_.load() ? Status::Cancelled : Status::Failed);
        }
        out.chapter_times = stepping::chapter_times_of(*said, lines);
    }
    out.zones = stepping::find_transition_zones(
        *data, out.valid_clusters, out.chapter_times.has_value(),
        out.chapter_times ? std::span<const double>(*out.chapter_times) : std::span<const double>(), lines);
    for (const std::string &line : lines) log_text(LogLevel::Info, "{}", line);
    send(std::move(out));
    return finish("stepping zones", Status::Ok);
}

Status Engine::stepping_cuts(const std::string &data_file, const std::string &media_file,
                             const std::vector<int64_t> &valid, std::optional<int64_t> track,
                             const std::string &cuts_file, const std::string &ref_video) {
    begin();
    const auto failed = [&](const Error &error) {
        log_error(error);
        return finish("stepping cuts", cancel_.load() ? Status::Cancelled : Status::Failed);
    };
    const auto say = [&](std::vector<std::string> &lines) {
        for (const std::string &line : lines) log_text(LogLevel::Info, "{}", line);
        lines.clear();
    };
    const auto data = stepping::load_stepping_data(data_file);
    if (!data) return failed(data.error());
    std::vector<int64_t> groups = valid;
    if (groups.empty())
        for (const analysis::ClusterDiagnostic &c : data->clusters) groups.push_back(c.cluster_id);
    for (const int64_t id : groups) {
        bool found = false;
        for (const analysis::ClusterDiagnostic &c : data->clusters) found = found || c.cluster_id == id;
        if (!found)
            return failed(Error{Msg::SteppingRequestInvalid, std::format("The stepping data has no group {}", id)});
    }

    EventSteppingCuts out;
    out.data_file = data_file;
    out.media_file = media_file;
    out.track = track.value_or(data->track_id);
    const std::string ffprobe = tool_path("ffprobe", true), ffmpeg = tool_path("ffmpeg", true);
    std::vector<std::string> lines;

    // the stretches, as the job makes them: the source's own chapter marks let a small group be given back
    const auto chapters = media::run_tool({ffprobe, "-v", "error", "-show_chapters", "-of", "json", media_file},
                                          tool_log_options(), &cancel_);
    if (!chapters) return failed(chapters.error());
    const std::vector<double> chapter_times = stepping::chapter_times_of(*chapters, lines);
    out.zones = stepping::find_transition_zones(*data, groups, true, chapter_times, lines);
    say(lines);
    if (out.zones.empty()) {
        log_text(LogLevel::Info, "[SteppingCorrection] No transitions found. Audio delay appears uniform.");
        send(std::move(out));
        return finish("stepping cuts", Status::Ok);
    }

    // the track at its own sample rate, one channel
    const auto probed = media::run_tool(stepping::audio_properties_command(ffprobe, media_file, out.track),
                                        tool_log_options(), &cancel_);
    if (!probed) return failed(probed.error());
    const auto properties = stepping::audio_properties_of(*probed);
    if (!properties) return failed(properties.error());
    out.sample_rate = properties->sample_rate;
    auto pcm = stepping::decode_to_memory(media_file, out.track, out.sample_rate, 1, ffmpeg, lines, &cancel_);
    say(lines);
    if (!pcm) return failed(pcm.error());
    out.samples = Samples(static_cast<int64_t>(pcm->size()));

    stepping::RefineSettings settings;
    stepping::RefineInputs inputs;
    // the source's own video, when it is of a kind the scene detection reads; its frame index is kept in the
    // work folder
    inputs.has_video_path = true;
    std::optional<stepping::SceneSource> scenes;
    if (const auto said =
            media::run_tool(stepping::video_probe_command(ffprobe, media_file), tool_log_options(), &cancel_);
        said && stepping::can_detect_scenes(*said)) {
        std::error_code made;
        std::filesystem::create_directories(index_folder(), made);
        if (const auto index_file = media::frame_index_path(media_file, index_folder())) {
            scenes.emplace(media_file, *index_file, &cancel_);
            inputs.video_usable = true;
            inputs.detect_scenes = [&](double scan_start_s, double scan_end_s, std::vector<std::string> &into) {
                return scenes->detect(scan_start_s, scan_end_s, into);
            };
        }
    }
    // every audio track of the file is looked at where a cut falls
    if (const auto info = media::read_mkv_info(tool_path("mkvmerge", false), media_file, tool_log_options(), &cancel_))
        inputs.track_streams = stepping::audio_track_map(info->tracks);
    for (const auto &[label, index] : inputs.track_streams) out.tracks.push_back(label);
    inputs.decode_window = [&](int64_t stream_index, double start_s, double duration_s,
                               int64_t sample_rate) -> std::optional<std::vector<float>> {
        std::vector<uint8_t> bytes;
        const auto ran = media::run_tool_bytes(
            stepping::window_decode_command(ffmpeg, media_file, stream_index, start_s, duration_s, sample_rate),
            [&](std::span<const uint8_t> piece) { bytes.insert(bytes.end(), piece.begin(), piece.end()); }, &cancel_);
        if (!ran) return std::nullopt;
        std::vector<float> samples(bytes.size() / sizeof(float));
        if (!samples.empty()) std::memcpy(samples.data(), bytes.data(), samples.size() * sizeof(float));
        return samples;
    };
    if (!ref_video.empty()) {
        settings.stepping_snap_to_video_frames = true;
        inputs.ref_video_packets = [&]() -> std::string {
            const auto said =
                media::run_tool(stepping::keyframe_probe_command(ffprobe, ref_video), tool_log_options(), &cancel_);
            return said ? *said : std::string();
        };
    }

    // The speech model, when it is on the machine: every track asked whether anyone speaks where a cut falls.
    // (The Python job fetches the model when it is not there; here a model is fetched with `models fetch`.)
    std::unique_ptr<SpeechSession> speech;
    const std::string speech_model = where().speech_model + "/silero_vad.jit";
    if (!std::filesystem::exists(speech_model)) {
        log_msg(Msg::SteppingSpeechModelMissing, LogLevel::Warning,
                "The speech model is not there ({}): the tracks are not asked whether anyone speaks at a cut. It is "
                "fetched with: vsg models fetch speech",
                speech_model);
    } else if (!inputs.track_streams.empty()) {
        auto started = SpeechSession::start(speech_model, static_cast<int>(settings_.get_int("gpu.device")), cancel_);
        if (!started) {
            log_msg(
                Msg::SteppingSpeechModelMissing, LogLevel::Warning,
                "The speech model could not be started ({}): the tracks are not asked whether anyone speaks at a cut",
                started.error().text);
        } else {
            speech = std::move(*started);
            inputs.speech_window = [&](int64_t stream_index, double edit_time_s) -> std::optional<std::vector<float>> {
                std::vector<uint8_t> bytes;
                const auto ran = media::run_tool_bytes(
                    stepping::speech_decode_command(ffmpeg, media_file, stream_index, edit_time_s),
                    [&](std::span<const uint8_t> piece) { bytes.insert(bytes.end(), piece.begin(), piece.end()); },
                    &cancel_);
                // (bytes that do not make whole samples: numpy refuses them, and the track is one that did not decode)
                if (!ran || bytes.size() % sizeof(float) != 0) return std::nullopt;
                std::vector<float> samples(bytes.size() / sizeof(float));
                if (!samples.empty()) std::memcpy(samples.data(), bytes.data(), bytes.size());
                return samples;
            };
            inputs.speech_probabilities = [&](std::span<const float> pcm_16k) {
                return speech->probabilities(pcm_16k);
            };
        }
    }

    auto points = stepping::refine_boundaries(out.zones, *pcm, out.sample_rate, settings, inputs, lines);
    say(lines);
    if (speech)
        if (const auto ended = speech->finish(); !ended && !cancel_.load()) log_error(ended.error());
    if (cancel_.load()) return finish("stepping cuts", Status::Cancelled);
    if (!points) return failed(points.error());
    out.points = std::move(*points);
    if (!cuts_file.empty()) {
        std::ofstream written(cuts_file, std::ios::binary | std::ios::trunc);
        written << stepping::cuts_text(out.points);
        written.close();
        if (!written)
            return failed(
                Error{Msg::SteppingCutsNotWritten, std::format("The cuts could not be written: {}", cuts_file)});
        out.cuts_file = cuts_file;
    }
    send(std::move(out));
    return finish("stepping cuts", Status::Ok);
}

Status Engine::stepping_refine(const std::string &cuts_file, const std::string &src1_video,
                               const std::string &src2_video, const std::string &cuts_out) {
    begin();
    const auto failed = [&](const Error &error) {
        log_error(error);
        return finish("stepping refine", cancel_.load() ? Status::Cancelled : Status::Failed);
    };
    std::ifstream in(cuts_file, std::ios::binary);
    if (!in) return failed(Error{Msg::SteppingRequestInvalid, std::format("The cuts cannot be opened: {}", cuts_file)});
    auto points = stepping::parse_splice_points(std::string{std::istreambuf_iterator<char>(in), {}});
    if (!points) return failed(points.error());

    EventSteppingRefine out;
    out.cuts_file = cuts_file;
    out.src1_video = src1_video;
    out.src2_video = src2_video;

    // what the two videos are (run.py's _get_or_detect_video_props)
    stepping::FrameRefineInputs inputs;
    inputs.has_src1_video = inputs.has_src2_video = true;
    const std::string ffprobe = tool_path("ffprobe", true);
    const auto facts_of = [&](const std::string &video) {
        const media::VideoProperties props =
            media::detect_video_properties(video, ffprobe, mediainfo_path(), tool_log_options(), &cancel_);
        return stepping::VideoFacts{props.codec_name.value_or(""), props.content_type, props.fps};
    };
    inputs.src1 = facts_of(src1_video);
    inputs.src2 = facts_of(src2_video);

    // both videos open, and the worker's pHash ready, only when the pass runs
    std::optional<media::FrameReader> readers[2];
    std::unique_ptr<PictureSession> pictures;
    inputs.open = [&]() -> Result<stepping::RefineClips> {
        std::error_code made;
        std::filesystem::create_directories(index_folder(), made);
        size_t largest = 0;
        for (const int which : {0, 1}) {
            const std::string &video = which == 0 ? src1_video : src2_video;
            const auto index_file = media::frame_index_path(video, index_folder());
            if (!index_file) return std::unexpected(index_file.error());
            auto reader = media::FrameReader::open(video, *index_file, &cancel_);
            if (!reader) return std::unexpected(reader.error());
            readers[which].emplace(std::move(*reader));
            largest = std::max(largest, static_cast<size_t>(3) * static_cast<size_t>(readers[which]->width()) *
                                            static_cast<size_t>(readers[which]->height()));
        }
        auto started = PictureSession::start(largest, settings_.get_number("gpu.memory_share"),
                                             static_cast<int>(settings_.get_int("gpu.device")), cancel_);
        if (!started) return std::unexpected(started.error());
        pictures = std::move(*started);
        stepping::RefineClips clips;
        clips.src1_frames = readers[0]->frames();
        clips.src2_frames = readers[1]->frames();
        clips.describe = [&](bool of_src2, std::span<const int64_t> frames) {
            return pictures->describe(*readers[of_src2 ? 1 : 0], frames);
        };
        return clips;
    };

    std::vector<std::string> lines;
    out.points = stepping::refine_splice_points(std::move(*points), inputs, lines);
    for (const std::string &line : lines) log_text(LogLevel::Info, "{}", line);
    if (pictures)
        if (const auto ended = pictures->finish(); !ended && !cancel_.load()) log_error(ended.error());
    if (cancel_.load()) return finish("stepping refine", Status::Cancelled);
    if (!cuts_out.empty()) {
        std::ofstream written(cuts_out, std::ios::binary | std::ios::trunc);
        written << stepping::cuts_text(out.points);
        written.close();
        if (!written)
            return failed(
                Error{Msg::SteppingCutsNotWritten, std::format("The cuts could not be written: {}", cuts_out)});
        out.written = cuts_out;
    }
    send(std::move(out));
    return finish("stepping refine", Status::Ok);
}

std::optional<EventSteppingSeams> Engine::audio_seams(const std::string &data_file, const std::string &src1_file,
                                                      int64_t ref_stream, const std::string &src2_file,
                                                      std::optional<int64_t> tgt_stream,
                                                      const std::vector<int64_t> &valid) {
    const auto data = stepping::load_stepping_data(data_file);
    if (!data) {
        log_error(data.error());
        return std::nullopt;
    }
    std::vector<int64_t> groups = valid;
    if (groups.empty())
        for (const analysis::ClusterDiagnostic &c : data->clusters) groups.push_back(c.cluster_id);
    EventSteppingSeams out;
    out.data_file = data_file;
    out.src1_file = src1_file;
    out.src2_file = src2_file;
    out.track = tgt_stream.value_or(data->track_id);
    const std::string ffprobe = tool_path("ffprobe", true), ffmpeg = tool_path("ffmpeg", true);
    std::vector<std::string> lines;
    const auto say = [&] {
        for (const std::string &line : lines) log_text(LogLevel::Info, "{}", line);
        lines.clear();
    };
    // the stretches, as the job makes them (the source's own chapter marks let a small group be given back)
    const auto chapters = media::run_tool({ffprobe, "-v", "error", "-show_chapters", "-of", "json", src2_file},
                                          tool_log_options(), &cancel_);
    if (!chapters) {
        log_error(chapters.error());
        return std::nullopt;
    }
    const std::vector<double> chapter_times = stepping::chapter_times_of(*chapters, lines);
    out.zones = stepping::find_transition_zones(*data, groups, true, chapter_times, lines);
    say();
    if (!out.zones.empty()) {
        // both tracks as the analysis decodes them: one channel, 48 kHz, from each file's start
        const bool soxr = settings_.get_bool("analysis.use_soxr");
        const auto ref =
            analysis::decode_audio(src1_file, ref_stream, analysis::kDefaultSampleRate, soxr, ffmpeg, &cancel_);
        if (!ref) {
            log_error(ref.error());
            return std::nullopt;
        }
        const auto src =
            analysis::decode_audio(src2_file, out.track, analysis::kDefaultSampleRate, soxr, ffmpeg, &cancel_);
        if (!src) {
            log_error(src.error());
            return std::nullopt;
        }
        out.seams = stepping::find_seams(ref->samples, src->samples, analysis::kDefaultSampleRate, out.zones, lines);
        say();
    }
    return out;
}

Status Engine::stepping_place(const std::string &data_file, const std::string &src1_file, int64_t ref_stream,
                              const std::string &src2_file, std::optional<int64_t> tgt_stream,
                              const std::vector<int64_t> &valid, const std::string &cuts_out,
                              const std::optional<std::vector<int64_t>> &only) {
    begin();
    const auto ended = [&](Status status) {
        return finish("stepping place", cancel_.load() ? Status::Cancelled : status);
    };
    auto found = audio_seams(data_file, src1_file, ref_stream, src2_file, tgt_stream, valid);
    if (!found) return ended(Status::Failed);
    EventSteppingPlace out;
    out.data_file = data_file;
    out.src1_file = src1_file;
    out.src2_file = src2_file;
    out.seams = std::move(found->seams);
    // the tracks that get the edit (every audio track of the file when none are named), as the seams' track
    // was decoded
    const std::string ffmpeg = tool_path("ffmpeg", true);
    const bool soxr = settings_.get_bool("analysis.use_soxr");
    stepping::TrackStreams streams;
    if (const auto info = media::read_mkv_info(tool_path("mkvmerge", false), src2_file, tool_log_options(), &cancel_))
        streams = stepping::audio_track_map(info->tracks);
    if (streams.empty()) streams.emplace_back(std::format("track {}", found->track), found->track);
    if (only) {
        stepping::TrackStreams named;
        for (const int64_t wanted : *only) {
            const auto at =
                std::find_if(streams.begin(), streams.end(), [&](const auto &s) { return s.second == wanted; });
            if (at == streams.end()) {
                log_error(
                    Error{Msg::SteppingRequestInvalid, std::format("The source file has no audio stream {}", wanted)});
                return ended(Status::Failed);
            }
            named.push_back(*at);
        }
        streams = std::move(named);
    }
    std::vector<std::vector<float>> audio;
    for (const auto &[label, index] : streams) {
        auto decoded = analysis::decode_audio(src2_file, index, analysis::kDefaultSampleRate, soxr, ffmpeg, &cancel_);
        if (!decoded) {
            log_error(decoded.error());
            return ended(Status::Failed);
        }
        audio.push_back(std::move(decoded->samples));
        out.tracks.push_back(label);
    }
    std::vector<stepping::PlaceTrack> tracks;
    for (size_t k = 0; k < audio.size(); k++) tracks.push_back({out.tracks[k], audio[k]});
    std::vector<std::string> lines;
    out.placements = stepping::place_edits(out.seams, tracks, analysis::kDefaultSampleRate, lines);
    for (const std::string &line : lines) log_text(LogLevel::Info, "{}", line);
    if (cancel_.load()) return ended(Status::Cancelled);
    const bool all = std::all_of(out.placements.begin(), out.placements.end(),
                                 [](const stepping::Placement &p) { return p.placed; });
    if (!cuts_out.empty() && all && !out.placements.empty()) {
        std::vector<stepping::SplicePoint> points;
        for (const stepping::Placement &p : out.placements) {
            const stepping::Seam &seam = out.seams[static_cast<size_t>(p.index - 1)];
            stepping::SplicePoint point;
            point.src2_time_s = p.src_time_s;
            point.ref_time_s = p.src_time_s + seam.delay_before_ms / 1000;
            point.delay_before_ms = seam.delay_before_ms;
            point.delay_after_ms = seam.delay_after_ms;
            point.correction_ms = p.correction_ms;
            stepping::SilenceZone zone;
            zone.start_s = p.quiet_from_s;
            zone.end_s = p.quiet_to_s;
            zone.center_s = (p.quiet_from_s + p.quiet_to_s) / 2;
            zone.duration_ms = (p.quiet_to_s - p.quiet_from_s) * 1000;
            zone.avg_db = -70.0;
            zone.source = "seam";
            point.silence_zone = zone;
            points.push_back(std::move(point));
        }
        std::ofstream written(cuts_out, std::ios::binary | std::ios::trunc);
        written << stepping::cuts_text(points);
        written.close();
        if (!written) {
            log_error(Error{Msg::SteppingCutsNotWritten, std::format("The cuts could not be written: {}", cuts_out)});
            return ended(Status::Failed);
        }
        out.written = cuts_out;
    }
    send(std::move(out));
    return ended(Status::Ok);
}

Status Engine::stepping_seams(const std::string &data_file, const std::string &src1_file, int64_t ref_stream,
                              const std::string &src2_file, std::optional<int64_t> tgt_stream,
                              const std::vector<int64_t> &valid) {
    begin();
    auto found = audio_seams(data_file, src1_file, ref_stream, src2_file, tgt_stream, valid);
    if (!found) return finish("stepping seams", cancel_.load() ? Status::Cancelled : Status::Failed);
    EventSteppingSeams &out = *found;
    const std::string ffprobe = tool_path("ffprobe", true);
    // ---- the pictures at each seam, when both videos can be matched frame for frame
    if (!out.seams.empty() && !cancel_.load()) {
        out.pictures.resize(out.seams.size());
        const auto matchable = [&](const std::string &file) {
            const auto said =
                media::run_tool(stepping::video_probe_command(ffprobe, file), tool_log_options(), &cancel_);
            return said && stepping::can_detect_scenes(*said);
        };
        std::string why;
        std::optional<stepping::PictureSource> one, two;
        if (!matchable(src1_file) || !matchable(src2_file)) {
            why = "a video that cannot be matched frame for frame";
        } else {
            std::error_code made;
            std::filesystem::create_directories(index_folder(), made);
            const auto index1 = media::frame_index_path(src1_file, index_folder());
            const auto index2 = media::frame_index_path(src2_file, index_folder());
            if (index1 && index2) {
                one.emplace(src1_file, *index1, &cancel_);
                two.emplace(src2_file, *index2, &cancel_);
            }
            if (!one || !two || !one->ok() || !two->ok()) why = "a video did not open";
        }
        for (size_t k = 0; k < out.seams.size(); k++) {
            const stepping::Seam &seam = out.seams[k];
            EventSteppingSeams::Pictures &p = out.pictures[k];
            if (!why.empty() || !seam.found) {
                p.reason = !why.empty() ? why : "the audio found no seam";
                continue;
            }
            // the source's frames from 8 s before the seam to 8 s after it, and Source 1's at the same moments
            const double from = seam.before_end_s - 8.0, to = seam.after_start_s + 8.0;
            const auto src_block = two->block(from, to);
            const auto ref_block = one->block(from + seam.delay_before_ms / 1000, to + seam.delay_after_ms / 1000);
            if (cancel_.load()) break;
            if (src_block.pictures.empty() || ref_block.pictures.empty()) {
                p.reason = "the frames could not be read";
                continue;
            }
            p.ref_first = ref_block.first;
            p.ref_frames = static_cast<int64_t>(ref_block.pictures.size());
            p.src_first = src_block.first;
            p.src_frames = static_cast<int64_t>(src_block.pictures.size());
            p.expected = std::llround((seam.delay_after_ms - seam.delay_before_ms) / 1000 * one->fps());
            // each side's own offset, on its frames well clear of the seam (the pictures' change can lie a little
            // off the audio's: 1.5 s either side are left out)
            const double fps = two->fps();
            const int64_t frames = static_cast<int64_t>(src_block.pictures.size());
            const int64_t side_a = std::llround((8.0 - 1.5) * fps);
            const int64_t side_b = frames - side_a;
            const stepping::SideOffset before =
                stepping::side_offset(ref_block.pictures, src_block.pictures, 0, side_a);
            const stepping::SideOffset after =
                stepping::side_offset(ref_block.pictures, src_block.pictures, side_b, frames);
            if (!before.clear || !after.clear) {
                p.reason = std::format("the pictures {} the seam do not move enough to count frames by",
                                       !before.clear && !after.clear ? "on both sides of"
                                       : !before.clear               ? "before"
                                                                     : "after");
                log_text(LogLevel::Info, "[Pictures] Transition {}: {}.", seam.index, p.reason);
                continue;
            }
            p.done = true;
            p.found = stepping::compare_sequences(ref_block.pictures, ref_block.first, src_block.pictures,
                                                  src_block.first, before.offset, after.offset);
            p.agrees = p.found.net() == -p.expected;
            log_text(LogLevel::Info,
                     "[Pictures] Transition {}: the source {} {} frame(s) by its pictures; the audio's step is {} "
                     "frame(s): {}",
                     seam.index, p.found.net() > 0 ? "has" : "lacks", std::abs(p.found.net()), std::abs(p.expected),
                     p.agrees ? "they agree" : "THEY DO NOT AGREE");
        }
    }
    if (cancel_.load()) return finish("stepping seams", Status::Cancelled);
    send(std::move(out));
    return finish("stepping seams", Status::Ok);
}

Status Engine::stepping_verify(const std::string &cuts_file, const std::string &src1_file, int64_t ref_stream,
                               const std::string &src2_file, int64_t tgt_stream) {
    begin();
    const auto failed = [&](const Error &error) {
        log_error(error);
        return finish("stepping verify", cancel_.load() ? Status::Cancelled : Status::Failed);
    };
    std::ifstream in(cuts_file, std::ios::binary);
    if (!in) return failed(Error{Msg::SteppingRequestInvalid, std::format("The cuts cannot be opened: {}", cuts_file)});
    const auto points = stepping::parse_splice_points(std::string{std::istreambuf_iterator<char>(in), {}});
    if (!points) return failed(points.error());

    EventSteppingVerify out;
    out.cuts_file = cuts_file;
    out.src1_file = src1_file;
    out.src2_file = src2_file;
    out.cuts = static_cast<int64_t>(points->size());
    const std::string ffprobe = tool_path("ffprobe", true), ffmpeg = tool_path("ffmpeg", true);
    std::vector<std::string> lines;
    const auto say = [&] {
        for (const std::string &line : lines) log_text(LogLevel::Info, "{}", line);
        lines.clear();
    };

    // the source's track at its own rate, as the place-finding has it
    const auto probed = media::run_tool(stepping::audio_properties_command(ffprobe, src2_file, tgt_stream),
                                        tool_log_options(), &cancel_);
    if (!probed) return failed(probed.error());
    const auto properties = stepping::audio_properties_of(*probed);
    if (!properties) return failed(properties.error());
    out.sample_rate = properties->sample_rate;
    auto src2 = stepping::decode_to_memory(src2_file, tgt_stream, out.sample_rate, 1, ffmpeg, lines, &cancel_);
    say();
    if (!src2) return failed(src2.error());

    // Source 1's as the analysis decodes it, the cuts checked, the result said
    stepping::SourceOneAudio source1;
    source1.file_name = py::path_name(src1_file);
    source1.sample_rate = analysis::kDefaultSampleRate;
    source1.decode = [&]() -> Result<std::vector<float>> {
        auto ref = analysis::decode_audio(src1_file, ref_stream, analysis::kDefaultSampleRate,
                                          settings_.get_bool("analysis.use_soxr"), ffmpeg, &cancel_);
        if (!ref) return std::unexpected(ref.error());
        return std::move(ref->samples);
    };
    stepping::VerificationRun run = stepping::run_splice_verification(source1, *src2, out.sample_rate, *points, lines);
    say();
    if (cancel_.load()) return finish("stepping verify", Status::Cancelled);
    out.checked = run.checked;
    out.issues = std::move(run.issues);
    out.notes = std::move(run.notes);
    send(std::move(out));
    return finish("stepping verify", Status::Ok);
}

Status Engine::stepping_trial(const std::string &data_file, const std::string &cuts_file, const std::string &src1_file,
                              int64_t ref_stream, const std::string &src2_file, std::optional<int64_t> tgt_stream,
                              double qa_threshold, double qa_min_accepted_pct, const std::string &keep) {
    begin();
    const auto failed = [&](const Error &error) {
        log_error(error);
        return finish("stepping trial", cancel_.load() ? Status::Cancelled : Status::Failed);
    };
    const auto data = stepping::load_stepping_data(data_file);
    if (!data) return failed(data.error());
    std::ifstream in(cuts_file, std::ios::binary);
    if (!in) return failed(Error{Msg::SteppingRequestInvalid, std::format("The cuts cannot be opened: {}", cuts_file)});
    const auto cuts = stepping::parse_cuts(std::string{std::istreambuf_iterator<char>(in), {}});
    if (!cuts) return failed(cuts.error());
    const auto anchor = stepping::anchor_of(*data);
    if (!anchor) return failed(Error{Msg::SteppingRequestInvalid, "The stepping data has no group to start from"});

    EventSteppingTrial out;
    out.data_file = data_file;
    out.cuts_file = cuts_file;
    out.src1_file = src1_file;
    out.src2_file = src2_file;
    out.qa_threshold = qa_threshold;
    out.qa_min_accepted_pct = qa_min_accepted_pct;
    const int64_t track = tgt_stream.value_or(data->track_id);
    const std::string ffprobe = tool_path("ffprobe", true), ffmpeg = tool_path("ffmpeg", true);
    std::vector<std::string> lines;
    const auto say = [&] {
        for (const std::string &line : lines) log_text(LogLevel::Info, "{}", line);
        lines.clear();
    };
    out.segments = stepping::build_segments(*anchor, *cuts, lines);
    say();

    const auto probed =
        media::run_tool(stepping::audio_properties_command(ffprobe, src2_file, track), tool_log_options(), &cancel_);
    if (!probed) return failed(probed.error());
    const auto properties = stepping::audio_properties_of(*probed);
    if (!properties) return failed(properties.error());
    out.sample_rate = properties->sample_rate;
    auto pcm = stepping::decode_to_memory(src2_file, track, out.sample_rate, 1, ffmpeg, lines, &cancel_);
    say();
    if (!pcm) return failed(pcm.error());

    // the trial track: the edits made, then a FLAC of it (audio_assembly.py's assemble_check_track)
    std::error_code ec;
    const std::string folder = py::path_join(where().temp, "stepping_qa");
    std::filesystem::create_directories(folder, ec);
    const std::string flac =
        keep.empty()
            ? py::path_join(folder, "qa_" + stepping::stepping_data_file_name(data->source_key, track) + ".flac")
            : keep;
    const std::string raw = flac + ".s32";
    const auto cleanup = [&] {
        std::filesystem::remove(raw, ec);
        if (keep.empty()) std::filesystem::remove(flac, ec);
    };
    const auto samples =
        stepping::assemble_check_samples(out.segments, *pcm, out.sample_rate, py::path_name(flac), lines);
    say();
    if (!samples) return failed(samples.error());
    out.samples = Samples(static_cast<int64_t>(samples->size()));
    std::vector<int32_t>().swap(*pcm);
    {
        std::ofstream written(raw, std::ios::binary | std::ios::trunc);
        written.write(reinterpret_cast<const char *>(samples->data()),
                      static_cast<std::streamsize>(samples->size() * sizeof(int32_t)));
        written.close();
        if (!written) {
            cleanup();
            return failed(
                Error{Msg::SteppingCutsNotWritten, std::format("The trial track could not be written: {}", raw)});
        }
    }
    const auto encoded = media::run_tool(stepping::qa_encode_command(ffmpeg, raw, flac, out.sample_rate, 1, "mono"),
                                         tool_log_options(), &cancel_);
    std::filesystem::remove(raw, ec);
    if (!encoded) {
        log_text(LogLevel::Info, "  [Assembly] ERROR: FLAC encode failed");
        cleanup();
        return failed(encoded.error());
    }
    log_text(LogLevel::Info, "  [Assembly] ✓ {}", py::path_name(flac));
    if (!keep.empty()) out.track = keep;

    // the trial track against Source 1, window by window (qa_check.py's verify_correction)
    log_text(LogLevel::Info, "  [QA] Running dense correlation on corrected audio...");
    PairWork work;
    work.ref_path = src1_file;
    work.ref_stream = ref_stream;
    work.tgt_path = flac;
    work.tgt_stream = 0;
    work.role = data->source_key;
    work.qa_min_match = qa_threshold;
    std::optional<EventCorrelation> correlated;
    Error error;
    const Status status = correlate_pair(work, correlated, error);
    cleanup();
    if (status == Status::Cancelled) return finish("stepping trial", Status::Cancelled);
    if (status != Status::Ok || !correlated || correlated->methods.empty()) {
        // (the Python check takes whatever goes wrong here for a failed check)
        log_text(LogLevel::Info, "  [QA] FAILED with exception: {}", error.text);
        out.outcome.reason = "exception";
        send(std::move(out));
        return finish("stepping trial", Status::Failed);
    }
    out.outcome = stepping::evaluate_qa(correlated->methods.front().results, 0, qa_min_accepted_pct, false, lines);
    say();
    const bool passed = out.outcome.passed;
    send(std::move(out));
    return finish("stepping trial", passed ? Status::Ok : Status::Failed);
}

Status Engine::stepping_edits(const std::string &data_file, const std::string &cuts_file, int64_t rate,
                              double start_offset_ms) {
    begin();
    const auto failed = [&](const Error &error) {
        log_error(error);
        return finish("stepping edits", Status::Failed);
    };
    if (rate <= 0)
        return failed(Error{Msg::SteppingRequestInvalid, std::format("A sample rate is above 0, not {}", rate)});
    const auto data = stepping::load_stepping_data(data_file);
    if (!data) return failed(data.error());
    std::ifstream in(cuts_file, std::ios::binary);
    if (!in) return failed(Error{Msg::SteppingRequestInvalid, std::format("The cuts cannot be opened: {}", cuts_file)});
    const auto cuts = stepping::parse_cuts(std::string{std::istreambuf_iterator<char>(in), {}});
    if (!cuts) return failed(cuts.error());
    const auto anchor = stepping::anchor_of(*data);
    if (!anchor) return failed(Error{Msg::SteppingRequestInvalid, "The stepping data has no group to start from"});

    EventSteppingEdits out;
    out.rate = rate;
    out.start_offset_ms = start_offset_ms;
    std::vector<std::string> lines;
    out.segments = stepping::build_segments(*anchor, *cuts, lines);
    auto edits = stepping::edl_to_edits(out.segments, rate, start_offset_ms, lines);
    for (const std::string &line : lines) log_text(LogLevel::Info, "{}", line);
    if (!edits) return failed(edits.error());
    out.edits = std::move(*edits);
    // (the finisher takes the edits as an edit plan, which has rules of its own)
    const auto plan = audio::EditPlan::make(out.edits.ops);
    if (!plan) return failed(plan.error());
    out.plan = plan->to_string();
    send(std::move(out));
    return finish("stepping edits", Status::Ok);
}

} // namespace vsg
