// Stepping correction's parts as commands, each on a stepped source's kept
// analysis (the file `correlate --stepping-data` writes, and a job keeps in
// its work folder). The rules are stepping/*.h's; here a file is read, a
// rule asked, and what it said sent on with its log lines.

#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>

#include "audio/edit_plan.h"
#include "engine/engine.h"
#include "media/frame_index.h"
#include "media/mkv_info.h"
#include "media/run_tool.h"
#include "media/stream_tool.h"
#include "stepping/boundary.h"
#include "stepping/data_io.h"
#include "stepping/decode.h"
#include "stepping/edits.h"
#include "stepping/edl.h"
#include "stepping/scene.h"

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

    out.points = stepping::refine_boundaries(out.zones, *pcm, out.sample_rate, settings, inputs, lines);
    say(lines);
    if (cancel_.load()) return finish("stepping cuts", Status::Cancelled);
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
