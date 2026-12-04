// Stepping correction's parts as commands, each on a stepped source's kept
// analysis (the file `correlate --stepping-data` writes, and a job keeps in
// its work folder). The rules are stepping/*.h's; here a file is read, a
// rule asked, and what it said sent on with its log lines.

#include <format>
#include <fstream>
#include <iterator>

#include "audio/edit_plan.h"
#include "engine/engine.h"
#include "media/run_tool.h"
#include "stepping/data_io.h"
#include "stepping/edits.h"
#include "stepping/edl.h"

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
