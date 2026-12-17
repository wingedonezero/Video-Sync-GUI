// The picture map as a command (`vsg picture-map`): the order its pieces run in.
//
//   1 what both videos are (size, fields) and every frame's time; how Source 1
//     stores its frames (top field first, repeats)
//   2 both videos read through once: each picture made small and its change
//     from the one before measured (the GPU worker's compare task, "stats")
//   3 where the two roughly lie against each other, by parts ("rough")
//   4 how the other picture lies on Source 1's, measured on stills
//   5 both read through again: every stored frame of Source 1, each half,
//     against 21 frames of the other ("compare")
//   6 the crossing off (analysis/picture_map.h), and the map written
//
// The second reading follows the research version step for step (which of the
// other video's pictures are at hand when a batch is compared), so that its
// numbers are the same: see picture_map.h for the version this is held to.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <iterator>

#include <json.hpp>

#include "analysis/picture_lay.h"
#include "analysis/picture_map.h"
#include "analysis/picture_map_file.h"
#include "base/log.h"
#include "base/pytext.h"
#include "base/shared_block.h"
#include "engine/engine.h"
#include "engine/gpu_worker.h"
#include "media/gray_pipe.h"
#include "media/stream_tool.h"
#include "subtitles/files.h"
#include "subtitles/picture_map_move.h"

namespace vsg {

namespace {

constexpr int kWidth = analysis::kLayWidth, kHeight = analysis::kLayHeight;
constexpr size_t kPicture = static_cast<size_t>(kWidth) * kHeight;
constexpr int64_t kStatsBatch = 200;   // pictures a "stats" piece
constexpr int64_t kCompareBatch = 100; // stored frames of Source 1 a "compare" piece
constexpr int64_t kOthersRead = 64;    // the other video's pictures are read this many at a time
constexpr int64_t kOthersHeld = 512;   // and no more than this many are at hand at once
constexpr int64_t kSmall = 1350;       // numbers of a small picture (30 x 45)

void say(std::string text) {
    log_line({LogLevel::Info, Msg::None, {}, std::move(text), false});
}

std::string rule() {
    std::string out;
    for (int i = 0; i < 70; i++) out += "\u2500";
    return out;
}

// a line under a row: what a stage found, as the analysis words it
void under(std::string text) {
    say("                   " + std::move(text));
}

} // namespace

void Engine::picture_map_open(const std::string &title) {
    say("");
    say(rule());
    say("  PICTURE MAP \u2014 " + title);
    say(rule());
}

void Engine::picture_map_row(std::string_view name, const std::string &value) {
    say(std::format("  {:<15}{}", std::string(name) + ":", value));
}

void Engine::picture_map_close() {
    say(rule());
}

Status Engine::picture_map(const std::string &source1, const std::string &other, const std::string &out_folder) {
    begin();
    EventPictureMap event;
    Error error;
    picture_map_open(std::format("{} onto {}", py::path_name(other), py::path_name(source1)));
    const Status status = picture_map_pair(source1, other, "Other video", out_folder, event, error);
    if (status == Status::Failed) log_error(error);
    picture_map_close();
    if (status == Status::Ok) send(event);
    return finish("picture-map", status);
}

Status Engine::picture_map_pair(const std::string &source1, const std::string &other, const std::string &other_name,
                                const std::string &out_folder, EventPictureMap &out, Error &error,
                                subtitles::PictureTimes *times_out) {
    const std::string ffmpeg = tool_path("ffmpeg", true), ffprobe = tool_path("ffprobe", true);
    const auto failed = [&](Error why) {
        error = std::move(why);
        return cancel_.load() ? Status::Cancelled : Status::Failed;
    };
    // a tool's whole text output (not logged line by line: it is one line a frame)
    const auto text_of_tool = [&](const std::vector<std::string> &command, const char *name) -> Result<std::string> {
        std::string text;
        const auto ran = media::stream_tool(
            command, name,
            [&](std::span<const uint8_t> bytes) {
                text.append(reinterpret_cast<const char *>(bytes.data()), bytes.size());
            },
            &cancel_, {}, LogLevel::Detail);
        if (!ran) return std::unexpected(ran.error());
        return text;
    };

    // ---- 1 the two videos
    const std::array<std::string, 2> paths{source1, other};
    std::array<media::PipeVideo, 2> video;
    std::array<std::vector<double>, 2> times;
    for (size_t which = 0; which < 2; which++) {
        const auto said = text_of_tool(media::pipe_video_command(ffprobe, paths[which]), "ffprobe");
        if (!said) return failed(said.error());
        const auto is = media::pipe_video(*said, paths[which]);
        if (!is) return failed(is.error());
        video[which] = *is;
        const auto listed = text_of_tool(media::picture_times_command(ffprobe, paths[which]), "ffprobe");
        if (!listed) return failed(listed.error());
        times[which] = media::picture_times(*listed);
        if (times[which].size() < 200)
            return failed(Error{Msg::PictureMapFailed,
                                std::format("{}: too few frames to map ({})", paths[which], times[which].size())});
        picture_map_row(which == 0 ? "Source 1" : other_name,
                        std::format("{} x {}{}, {} frames", video[which].width, video[which].height,
                                    video[which].fields ? ", stored as fields" : "", times[which].size()));
    }
    const auto n = static_cast<int64_t>(times[0].size()), m = static_cast<int64_t>(times[1].size());
    // how Source 1 stores its frames: read while the pictures are (it decodes the whole video)
    std::future<Result<std::string>> stored_text = std::async(
        std::launch::async, [&] { return text_of_tool(media::stored_frames_command(ffprobe, source1), "ffprobe"); });

    // ---- the worker
    const analysis::RoughPlan plan = analysis::rough_plan(times[0], times[1]);
    const size_t plan_bytes = plan.frames.size() * sizeof(int64_t) + plan.opposite.size() * sizeof(int32_t);
    auto frames_block =
        SharedBlock::create(std::max(static_cast<size_t>(kStatsBatch) * kPicture, plan_bytes), "vsg-compare-frames");
    auto others_block = SharedBlock::create(static_cast<size_t>(kOthersHeld) * kPicture, "vsg-compare-others");
    const size_t most_numbers = std::max({static_cast<size_t>(kStatsBatch * (kSmall + 1)), plan.opposite.size(),
                                          static_cast<size_t>(kCompareBatch * 21 * 2)});
    auto output_block = SharedBlock::create(most_numbers * sizeof(float), "vsg-compare-output");
    if (!frames_block) return failed(frames_block.error());
    if (!others_block) return failed(others_block.error());
    if (!output_block) return failed(output_block.error());
    const std::string request = nlohmann::json{{"width", kWidth},
                                               {"height", kHeight},
                                               {"frames", frames_block->path()},
                                               {"others", others_block->path()},
                                               {"output", output_block->path()},
                                               {"memory_share", settings_.get_number("gpu.memory_share")}}
                                    .dump();
    auto request_block = SharedBlock::create(request.size(), "vsg-compare-request");
    if (!request_block) return failed(request_block.error());
    std::memcpy(request_block->bytes().data(), request.data(), request.size());
    auto started = GpuSession::start({"compare-session", request_block->path()},
                                     static_cast<int>(settings_.get_int("gpu.device")), cancel_);
    if (!started) return failed(started.error());
    const std::unique_ptr<GpuSession> session = std::move(*started);
    const auto *numbers = reinterpret_cast<const float *>(output_block->bytes().data());

    picture_map_row("Reading 1", "both videos through");
    // ---- 2 both videos once: each picture's change from the one before (the small pictures stay in the worker)
    std::array<std::vector<float>, 2> change;
    for (size_t which = 0; which < 2; which++) {
        media::GrayPipe pipe(media::gray_pipe_command(ffmpeg, paths[which], video[which], kWidth, kHeight), kPicture,
                             &cancel_);
        const auto wanted = static_cast<int64_t>(times[which].size());
        int64_t done = 0;
        while (true) {
            const int64_t got = pipe.take(kStatsBatch, frames_block->bytes().data());
            if (got == 0) break;
            done += got;
            if (done > wanted) { // (more pictures than frame times: said below)
                pipe.stop();     // (the rest is not wanted: ffmpeg would wait for room to hand it over)
                break;
            }
            const auto reply = session->ask(nlohmann::json{{"op", "stats"}, {"stream", which}, {"count", got}}.dump());
            if (!reply) return failed(reply.error());
            for (int64_t i = 0; i < got; i++) change[which].push_back(numbers[i * (kSmall + 1) + kSmall]);
            send(EventProgress{"picture map: first reading",
                               (static_cast<double>(which) + static_cast<double>(done) / static_cast<double>(wanted)) /
                                   2.0});
        }
        if (cancel_.load()) return Status::Cancelled;
        if (const auto ended = pipe.finish(); !ended && done <= wanted) return failed(ended.error());
        if (done != wanted)
            return failed(Error{Msg::PictureMapFrames,
                                std::format("{} gave {} pictures and has {} frame times: which picture is which "
                                            "frame cannot be told, and no map is made",
                                            paths[which], done, wanted)});
    }

    // Source 1's frames as stored, each one's own time held against the list of times
    const Result<std::string> stored_said = stored_text.get();
    if (!stored_said) return failed(stored_said.error());
    const media::StoredFrames stored = media::stored_frames(*stored_said);
    if (static_cast<int64_t>(stored.times.size()) != n)
        return failed(Error{Msg::PictureMapFrames,
                            std::format("{}: {} frames decoded, {} frame times", source1, stored.times.size(), n)});
    for (int64_t f = 0; f < n; f++)
        if (std::abs(stored.times[static_cast<size_t>(f)] - times[0][static_cast<size_t>(f)]) > 0.0015)
            return failed(
                Error{Msg::PictureMapFrames,
                      std::format("{}: frame {} decodes with the time {:.3f} s and is listed at {:.3f} s", source1, f,
                                  stored.times[static_cast<size_t>(f)], times[0][static_cast<size_t>(f)])});

    // ---- 3 where the two roughly lie
    std::vector<std::string> notes;
    const auto say_notes = [&] {
        for (std::string &note : notes) under(std::move(note));
        notes.clear();
    };
    std::memcpy(frames_block->bytes().data(), plan.frames.data(), plan.frames.size() * sizeof(int64_t));
    std::memcpy(frames_block->bytes().data() + plan.frames.size() * sizeof(int64_t), plan.opposite.data(),
                plan.opposite.size() * sizeof(int32_t));
    if (const auto reply = session->ask(
            nlohmann::json{{"op", "rough"}, {"count", plan.frames.size()}, {"offsets", plan.offsets.size()}}.dump());
        !reply)
        return failed(reply.error());
    const std::vector<int64_t> base = analysis::rough_opposite(
        plan, std::vector<float>(numbers, numbers + plan.opposite.size()), times[0], times[1], notes);
    say_notes();

    // ---- 4 the laying, on stills
    const auto still = [&](size_t which, double time_s) -> std::vector<float> {
        std::vector<uint8_t> bytes;
        const auto ran = media::stream_tool(
            media::gray_still_command(ffmpeg, paths[which], video[which], kWidth, kHeight, time_s), "ffmpeg",
            [&](std::span<const uint8_t> piece) { bytes.insert(bytes.end(), piece.begin(), piece.end()); }, &cancel_,
            {}, LogLevel::Detail);
        if (!ran || bytes.size() < kPicture) return {};
        return {bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(kPicture)};
    };
    picture_map_row("Laying", "stills of both videos");
    std::vector<analysis::StillPair> pairs;
    for (const int64_t f : analysis::lay_stills(change[0], change[1], base)) {
        if (cancel_.load()) return Status::Cancelled;
        analysis::StillPair pair{still(0, times[0][static_cast<size_t>(f)]),
                                 still(1, times[1][static_cast<size_t>(base[static_cast<size_t>(f)])])};
        if (!pair.ours.empty() && !pair.theirs.empty()) pairs.push_back(std::move(pair));
    }
    const analysis::PictureLay lay = analysis::lay_pictures(pairs, notes);
    say_notes();
    if (const auto reply = session->ask(nlohmann::json{
            {"op", "lay"},
            {"m", {lay.scale_x, 0.0, lay.shift_x, 0.0, lay.scale_y, lay.shift_y}},
            {"gain", lay.gain},
            {"offset", lay.offset},
            {"whole", lay.whole}}.dump());
        !reply)
        return failed(reply.error());

    picture_map_row("Reading 2", "every stored frame against the other video's frames near it");
    // ---- 5 both videos again: every stored frame against the other video's frames near it
    analysis::PictureTable table;
    table.base = base;
    table.times = times[0];
    table.other_times = times[1];
    table.other_change = change[1];
    table.top_first = stored.top_first;
    table.repeat_first = stored.repeats;
    const int64_t reach = table.reach, span = 2 * reach + 1;
    table.differences.assign(static_cast<size_t>(n * span * 2), std::numeric_limits<float>::quiet_NaN());
    {
        media::GrayPipe ours(media::gray_pipe_command(ffmpeg, source1, video[0], kWidth, kHeight), kPicture, &cancel_);
        media::GrayPipe theirs(media::gray_pipe_command(ffmpeg, other, video[1], kWidth, kHeight), kPicture, &cancel_);
        std::vector<uint8_t> held; // the other video's pictures at hand: frames first .. first + count - 1
        int64_t first = 0, count = 0;
        std::vector<uint8_t> read(static_cast<size_t>(kOthersRead) * kPicture);
        int64_t read_ours = 0; // (a reading that ends short leaves rows of the table empty: it is not trusted)
        for (int64_t i = 0; i < n; i += kCompareBatch) {
            if (cancel_.load()) return Status::Cancelled;
            const int64_t got = ours.take(std::min(kCompareBatch, n - i), frames_block->bytes().data());
            if (got == 0) break;
            read_ours += got;
            const int64_t end = i + got;
            const int64_t need = std::min(base[static_cast<size_t>(end - 1)] + reach + 1, m);
            while (first + count < need) {
                const int64_t more = theirs.take(kOthersRead, read.data());
                if (more == 0) break;
                held.insert(held.end(), read.begin(),
                            read.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(more) * kPicture));
                count += more;
                // what lies before this batch's first frame's reach is let go of
                const int64_t gone =
                    std::min(std::max<int64_t>(0, base[static_cast<size_t>(i)] - reach - first), count);
                if (gone > 0) {
                    held.erase(held.begin(),
                               held.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(gone) * kPicture));
                    first += gone;
                    count -= gone;
                }
            }
            if (cancel_.load()) return Status::Cancelled;
            if (first + count < need)
                return failed(Error{Msg::PictureMapFailed,
                                    std::format("the other video gave only {} of its {} pictures in the second reading",
                                                first + count, m)});
            if (count == 0) continue;
            if (count > kOthersHeld)
                return failed(
                    Error{Msg::PictureMapFailed,
                          std::format("{} pictures of the other video are wanted at once near {:.1f} s, more than "
                                      "the {} that are held",
                                      count, times[0][static_cast<size_t>(i)], kOthersHeld)});
            std::memcpy(others_block->bytes().data(), held.data(), static_cast<size_t>(count) * kPicture);
            std::vector<int64_t> opposite;
            for (int64_t f = i; f < end; f++) opposite.push_back(base[static_cast<size_t>(f)] - first);
            const auto reply = session->ask(nlohmann::json{
                {"op", "compare"}, {"count", got}, {"others", count}, {"base", opposite}, {"reach", reach}}
                                                .dump());
            if (!reply) return failed(reply.error());
            std::memcpy(table.differences.data() + static_cast<size_t>(i * span * 2), numbers,
                        static_cast<size_t>(got * span * 2) * sizeof(float));
            send(EventProgress{"picture map: second reading", static_cast<double>(end) / static_cast<double>(n)});
        }
        if (cancel_.load()) return Status::Cancelled;
        if (read_ours < n)
            return failed(Error{
                Msg::PictureMapFailed,
                std::format("Source 1 gave only {} of its {} stored frames in the second reading", read_ours, n)});
        if (const auto ended = ours.finish(); !ended) return failed(ended.error());
        theirs.stop(); // (its pictures past the last one wanted are not read)
    }
    if (const auto ended = session->finish(); !ended) return failed(ended.error());
    if (cancel_.load()) return Status::Cancelled;

    // ---- 6 the crossing off
    const analysis::PictureMap map = analysis::map_pictures(table, analysis::PictureMapSettings{}, notes);
    say_notes();
    out.source1 = source1;
    out.other = other;
    out.stored_frames = n;
    out.halves = static_cast<int64_t>(map.halves.frame.size());
    out.other_frames = m;
    out.lay = lay;
    out.distance_ms = map.distance.seconds * 1000.0;
    out.distances_alike = map.distance.alike;
    out.distance_next_best_more = map.distance.next_best_more;
    out.held_to_distance = map.held_to_distance;
    out.strays_halves = map.strays_halves;
    out.clear_changes = static_cast<int64_t>(map.changes.frame.size());
    out.frames_with_two_halves = map.frames_with_two_halves;
    // The parts, read off every frame of the other video that has a half of its own: how far its time is from that
    // half's. A new part begins where that distance, evened out over three seconds, has moved by more than a
    // tenth of a second and stays there for three seconds (a release that has frames the other has not). Clear
    // changes alone miss a part that has none, as an opening under other credits.
    {
        std::vector<double> apart, when;
        const auto halves = static_cast<int64_t>(map.halves.time.size());
        for (int64_t k = 0; k < m; k++) {
            const int64_t h = map.first_half[static_cast<size_t>(k)];
            const int64_t next = k + 1 < m ? map.first_half[static_cast<size_t>(k + 1)] : halves;
            if (h >= halves || next <= h) continue; // no half of its own
            apart.push_back(times[1][static_cast<size_t>(k)] - map.halves.time[static_cast<size_t>(h)]);
            when.push_back(map.halves.time[static_cast<size_t>(h)]);
        }
        const auto middle = [&](size_t from, size_t to) {
            std::vector<double> some(apart.begin() + static_cast<std::ptrdiff_t>(from),
                                     apart.begin() + static_cast<std::ptrdiff_t>(to));
            if (some.empty()) return std::nan("");
            std::nth_element(some.begin(), some.begin() + static_cast<std::ptrdiff_t>(some.size() / 2), some.end());
            return some[some.size() / 2];
        };
        constexpr size_t kSpan = 90; // frames: about three seconds
        size_t from = 0;
        double now = apart.empty() ? std::nan("") : middle(0, std::min(kSpan, apart.size()));
        for (size_t k = kSpan; k + kSpan <= apart.size(); k++) {
            const double ahead = middle(k, k + kSpan);
            if (std::abs(ahead - now) <= 0.1) continue;
            // the first frame from which it is at the new distance
            size_t begins = k;
            while (begins < k + kSpan && std::abs(apart[begins] - ahead) > 0.05) begins++;
            out.parts.push_back({from == 0 ? 0.0 : when[from], middle(from, begins)});
            from = begins;
            now = ahead;
            k = begins + kSpan;
        }
        out.parts.push_back({from == 0 ? 0.0 : when[from], apart.empty() ? std::nan("") : middle(from, apart.size())});
    }
    picture_map_row("Found",
                    std::format("{} of {} frames with two halves or more ({:.1f}%); {} clear changes, "
                                "straying {:.2f} halves",
                                out.frames_with_two_halves, m,
                                100.0 * static_cast<double>(out.frames_with_two_halves) / static_cast<double>(m),
                                out.clear_changes, out.strays_halves));
    picture_map_row("Parts", std::to_string(out.parts.size()));
    for (const EventPictureMap::Part &part : out.parts)
        under(std::format("from {:.1f} s of Source 1: move {:+.3f} ms", part.from_s, -part.distance_s * 1000.0));

    if (times_out) {
        times_out->half_time_s = map.halves.time;
        times_out->half_frame = map.halves.frame;
        times_out->other_time_s = times[1];
        times_out->first_half = map.first_half;
        times_out->distance_ms = map.distance.seconds * 1000.0;
        times_out->knows_sharp = true;
        times_out->sharp_frames = map.sharp_frames;
    }
    if (!out_folder.empty()) {
        std::error_code made;
        std::filesystem::create_directories(out_folder, made);
        const std::string path = out_folder + "/picture_map.json";
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << analysis::picture_map_file(source1, other, lay, map, times[1]);
        file.close();
        if (!file) return failed(Error{Msg::PictureMapNotWritten, std::format("{} could not be written", path)});
        out.map_file = path;
        picture_map_row("Map file", path);
        // the table the map was made from, as it is (32-bit floats: stored frame, the 21 frames of the other
        // video round the one opposite, the two halves), so a result can be looked into without reading the
        // videos again
        std::ofstream table_file(out_folder + "/differences.f32", std::ios::binary | std::ios::trunc);
        table_file.write(reinterpret_cast<const char *>(table.differences.data()),
                         static_cast<std::streamsize>(table.differences.size() * sizeof(float)));
    }
    return Status::Ok;
}

Status Engine::picture_map_apply(const std::string &map_file, const std::string &subtitle,
                                 const std::string &out_path) {
    begin();
    const auto failed = [&](const Error &why) {
        log_error(why);
        return finish("picture-map-apply", Status::Failed);
    };
    std::ifstream in(map_file, std::ios::binary);
    if (!in) return failed(Error{Msg::FileUnreadable, map_file + " cannot be read"});
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const auto read = analysis::read_picture_map_file(text);
    if (!read) return failed(read.error());
    auto data = subtitles::read_file(subtitle);
    if (!data) return failed(data.error());
    const std::string ending = py::lower_for_compare(std::filesystem::path(out_path).extension().string());
    const int64_t unit_ms = ending == ".srt" ? 1 : 10;

    subtitles::PictureTimes times;
    times.half_time_s = read->half_time;
    times.half_frame = read->half_frame;
    times.other_time_s = read->other_time;
    times.first_half = read->first_half;
    times.distance_ms = read->distance_ms;
    times.knows_sharp = read->knows_sharp;
    times.sharp_frames = read->sharp_frames;
    const bool shift_first = settings_.get_bool("video_verified.picture_map_shift_first");
    if (shift_first && !times.knows_sharp)
        say("[PictureMap] this map was written before it noted the picture's sharp changes: every time is put by "
            "the map alone (make the map again for the shift first)");
    const subtitles::PictureMapMove moved = subtitles::move_by_picture_map(*data, times, unit_ms, shift_first);
    if (moved.other_changes != 0 || moved.read_back_wrong != 0)
        return failed(
            Error{Msg::PictureMapFailed,
                  std::format("the move is not clean ({} times not on their half, {} changes that are no time): "
                              "nothing is written",
                              moved.read_back_wrong, moved.other_changes)});
    // (no frame grid: the times are final, and the writer's rounding down leaves a whole unit as it is)
    if (const auto written = subtitles::write_file(*data, out_path); !written) return failed(written.error());

    EventPictureMapApply event;
    event.map_file = map_file;
    event.subtitle = subtitle;
    event.out = out_path;
    event.lines = moved.moved;
    event.not_placed = moved.not_placed;
    event.read_back_wrong = moved.read_back_wrong;
    event.other_changes = moved.other_changes;
    for (const subtitles::MovedLine &line : moved.lines) {
        const subtitles::Event &of = data->events[static_cast<size_t>(line.line)];
        if (line.start.placed && line.start.half_of_frame == 1) event.on_second_half++;
        if (line.flags.empty()) continue;
        std::string flags;
        for (const std::string &flag : line.flags) flags += (flags.empty() ? "" : "; ") + flag;
        event.flagged.push_back({line.line, line.start.from_ms, of.text.substr(0, 60), flags});
    }
    event.report_file = out_path + ".report.json";
    std::ofstream report(event.report_file, std::ios::binary | std::ios::trunc);
    report << subtitles::picture_map_report(moved, *data, times, unit_ms,
                                            {{"map", map_file}, {"subtitle", subtitle}, {"out", out_path}});
    report.close();
    std::ofstream(out_path + ".report.txt", std::ios::binary | std::ios::trunc) << subtitles::picture_map_report_text(
        moved, *data, times, unit_ms, py::path_name(subtitle),
        {{"map", map_file}, {"Source 1", read->source1}, {"the other video", read->other}});
    if (!report) return failed(Error{Msg::PictureMapNotWritten, event.report_file + " could not be written"});
    send(event);
    return finish("picture-map-apply", Status::Ok);
}

} // namespace vsg
