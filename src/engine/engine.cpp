#include "engine/engine.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>

#include <json.hpp>

#include "analysis/decode.h"
#include "analysis/delay_selection.h"
#include "analysis/dense.h"
#include "analysis/diagnosis.h"
#include "analysis/filtering.h"
#include "analysis/frame_match.h"
#include "analysis/separation.h"
#include "analysis/sync_stability.h"
#include "analysis/videodiff.h"
#include "base/crash.h"
#include "base/folders.h"
#include "base/log.h"
#include "base/npmath.h"
#include "base/process.h"
#include "base/pytext.h"
#include "base/shared_block.h"
#include "engine/gpu_worker.h"
#include "engine/text.h"
#include "jobs/discover.h"
#include "media/frame_index.h"
#include "media/frames.h"
#include "media/hash.h"
#include "media/mkv_info.h"
#include "media/probe.h"
#include "media/run_tool.h"
#include "media/tools.h"
#include "media/video_properties.h"
#include "mux/extract.h"
#include "mux/options.h"
#include "mux/plan_json.h"
#include "ocr/track.h"
#include "stepping/data_io.h"
#include "subtitles/files.h"
#include "subtitles/frame_grid.h"
#include "subtitles/json_form.h"
#include "subtitles/pgs.h"
#include "subtitles/style_ops.h"
#include "subtitles/sync.h"
#include "subtitles/vobsub.h"

namespace vsg {

namespace {

std::string kind_text(SettingKind kind) {
    switch (kind) {
    case SettingKind::Bool: return "bool";
    case SettingKind::Int: return "int";
    case SettingKind::Choice: return "choice";
    case SettingKind::Text: return "text";
    case SettingKind::Number: return "number";
    }
    return "text";
}

} // namespace

Engine::Engine(EventSink sink) : sink_(std::move(sink)) {
    log_set_sink([this](const LogLine &line) {
        if (line.level == LogLevel::Detail && !show_detail_) return;
        send(EventLog{line});
    });
}

Engine::~Engine() {
    // a program that stays open: its last line tells an orderly end from a crash
    if (session_) log_app("=== {} ended ===", program_);
    log_set_sink({});
}

void Engine::send(const Event &event) const {
    if (results_to_file_ && !std::holds_alternative<EventLog>(event) && !std::holds_alternative<EventProgress>(event)) {
        if (const std::string text = event_text(event); !text.empty()) log_job_line(text);
    }
    if (sink_) sink_(event);
}

Status Engine::finish(const std::string &command, Status status) {
    if (cancel_.load()) status = Status::Cancelled;
    send(EventResult{command, status});
    // the app log keeps one line of every command; what it did step by step is not its business
    log_in_command(false);
    log_app("{}: {}", command, status_name(status));
    return status;
}

Status Engine::finish_quiet(const std::string &command, Status status) {
    if (status != Status::Ok || cancel_.load()) return finish(command, status);
    send(EventResult{command, status});
    log_in_command(false);
    return status;
}

void Engine::cancel() {
    cancel_.store(true);
}

// A command starts with no cancel pending: a cancel is for the command running when it was asked.
void Engine::begin() {
    cancel_.store(false);
    log_in_command(true);
}

Folders Engine::where() const {
    return resolve_folders(settings_, program_dir(), settings_.path());
}

bool Engine::make_folders(const Folders &folders) {
    bool all = true;
    for (const Folder &folder : folders.all()) {
        if (!folder.made) continue;
        std::error_code ec;
        std::filesystem::create_directories(folder.path, ec);
        if (ec) {
            log_msg(Msg::FolderNotMade, LogLevel::Warning, "The {} folder could not be made: {}: {}", folder.name,
                    folder.path, ec.message());
            all = false;
        }
    }
    return all;
}

Status Engine::folders(bool make) {
    begin();
    const Folders found = where();
    const bool made = !make || make_folders(found);
    EventFolders event;
    event.settings_file = settings_.path();
    for (Folder &folder : found.all()) {
        std::error_code ec;
        const bool exists = std::filesystem::is_directory(folder.path, ec);
        event.folders.push_back({std::move(folder), exists});
    }
    send(event);
    return finish("folders", made ? Status::Ok : Status::Failed);
}

Status Engine::init(const EngineOptions &options) {
    verbose_ = options.verbose;
    show_detail_ = options.verbose;
    program_ = options.program;
    session_ = options.session;
    std::error_code ec;
    std::string path = options.config_path;
    bool moved = false;
    if (path.empty()) {
        path = default_settings_file(program_dir());
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        // Before there was a .config folder the settings file was next to
        // the programs: such a file is taken along, once.
        const std::string before = program_dir() + "/vsg.toml";
        if (!std::filesystem::exists(path, ec) && std::filesystem::exists(before, ec)) {
            std::filesystem::rename(before, path, ec);
            moved = !ec;
        }
    }

    // The app log lives beside the settings file, so a test or a second
    // set-up with its own settings file gets its own log. A program that
    // stays open starts a file of its own; one that runs a command adds to
    // the one file of its name.
    std::filesystem::path log_dir = std::filesystem::absolute(path, ec).parent_path() / "logs";
    std::filesystem::create_directories(log_dir, ec);
    if (options.session) {
        if (auto r = log_open_session_file(log_dir.string(), options.program); !r) log_error(r.error());
    } else {
        if (auto r = log_open_app_file((log_dir / (options.program + ".log")).string()); !r) log_error(r.error());
    }
    install_crash_handler();
    log_app("=== {} {} started{}{} ===", options.program, VSG_VERSION, options.command_line.empty() ? "" : ": ",
            options.command_line);
    log_app_ready();
    if (options.session || moved)
        log_app("settings file: {}{}", path, moved ? " (moved here from beside the programs)" : "");

    if (auto r = settings_.load(path); !r) {
        log_error(r.error());
        return Status::Failed;
    }
    for (const std::string &assignment : options.sets) {
        if (auto r = settings_.set(assignment); !r) {
            log_error(r.error());
            return Status::Failed;
        }
    }
    show_detail_ = options.verbose || settings_.get_text("log.level") == "detail";

    const Folders found = where();
    if (options.session) make_folders(found); // as the Python app does when it opens
    // a program that stays open says once where it keeps things (the command line: `vsg folders`)
    for (const Folder &folder : found.all()) {
        if (!options.session) break;
        const bool there = std::filesystem::is_directory(folder.path, ec);
        log_app("folder {}: {}{}", folder.name, folder.path, there ? "" : " (not there)");
    }
    if (!options.log_path.empty()) {
        if (auto r = log_open_job_files(options.log_path, ""); !r) {
            log_error(r.error());
            return Status::Failed;
        }
        results_to_file_ = true;
    }
    return Status::Ok;
}

Status Engine::store_setting(const std::string &name, const std::string &value) {
    if (auto r = settings_.store(name, value); !r) {
        log_error(r.error());
        return Status::Failed;
    }
    return Status::Ok;
}

namespace {

EventSetting setting_event(const Settings &settings, size_t i) {
    const SettingDef &d = Settings::defs()[i];
    EventSetting e;
    e.name = std::string(d.group) + "." + std::string(d.key);
    e.kind = kind_text(d.kind);
    e.value = settings.value(i);
    e.default_value = std::string(d.def);
    for (std::string_view c : d.choices) e.choices.emplace_back(c);
    if (d.kind == SettingKind::Int && d.min != d.max) {
        e.least = std::to_string(d.min);
        e.most = std::to_string(d.max);
    }
    if (d.kind == SettingKind::Number && d.low != d.high) {
        e.least = py::repr_float(d.low);
        e.most = py::repr_float(d.high);
    }
    e.help = std::string(d.help);
    e.changed = e.value != e.default_value;
    return e;
}

} // namespace

Status Engine::settings() {
    begin();
    const auto defs = Settings::defs();
    for (size_t i = 0; i < defs.size(); i++)
        if (!defs[i].kept) send(setting_event(settings_, i));
    return finish("settings", Status::Ok);
}

Status Engine::set_settings(const std::vector<std::pair<std::string, std::string>> &changes) {
    begin();
    const auto defs = Settings::defs();
    // (all of them, then the file written once: its .bak is the file from before this save)
    std::vector<std::pair<std::string, Error>> refused;
    const Result<void> written = settings_.store_all(changes, refused);
    bool all = refused.empty() && written.has_value();
    for (const auto &[name, error] : refused) log_error(error);
    if (!written) log_error(written.error());
    for (const auto &[name, value] : changes) {
        if (!written || std::ranges::any_of(refused, [&](const auto &one) { return one.first == name; })) continue;
        for (size_t i = 0; i < defs.size(); i++)
            if (std::string(defs[i].group) + "." + std::string(defs[i].key) == name) send(setting_event(settings_, i));
    }
    // (which lines are shown: from now on, not from the next start)
    show_detail_ = verbose_ || settings_.get_text("log.level") == "detail";
    return finish("set", all ? Status::Ok : Status::Failed);
}

Status Engine::tools() {
    begin();
    struct Wanted {
        const char *name;
        const char *setting;
        bool bundled; // ours, shipped next to the app
    };
    static const Wanted wanted[] = {{"mkvmerge", "tools.mkvmerge", false},
                                    {"mkvextract", "tools.mkvextract", false},
                                    {"mkvpropedit", "tools.mkvpropedit", false},
                                    {"ffmpeg", "tools.ffmpeg", true},
                                    {"ffprobe", "tools.ffprobe", true}};
    bool all = true;
    for (const Wanted &w : wanted) {
        if (cancel_.load()) break;
        media::ToolInfo tool = media::find_tool(w.name, settings_.get_text(w.setting), w.bundled);
        all = all && tool.found && !tool.version.empty();
        send(EventTool{std::move(tool)});
    }
    return finish("tools", all ? Status::Ok : Status::Failed);
}

Status Engine::probe(const std::string &path) {
    begin();
    auto file = media::probe_file(path);
    if (!file) {
        log_error(file.error());
        return finish("probe", Status::Failed);
    }
    send(EventFile{std::move(*file)});
    return finish("probe", Status::Ok);
}

Status Engine::checksum(const std::string &path) {
    begin();
    auto tracks = media::track_contents(path);
    if (!tracks) {
        log_error(tracks.error());
        return finish("checksum", Status::Failed);
    }
    send(EventTrackContent{path, std::move(*tracks)});
    return finish("checksum", Status::Ok);
}

Status Engine::mux_options(const std::string &plan_path) {
    begin();
    std::ifstream file(plan_path, std::ios::binary);
    if (!file) {
        log_msg(Msg::MuxPlanUnreadable, LogLevel::Error, "cannot read {}: {}", plan_path, std::strerror(errno));
        return finish("mux-options", Status::Failed);
    }
    const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    auto plan = mux::read_plan_json(text);
    if (!plan) {
        log_error(plan.error());
        return finish("mux-options", Status::Failed);
    }
    mux::MuxSettings mux_settings;
    mux_settings.apply_dialog_norm_gain = settings_.get_bool("mux.apply_dialog_norm_gain");
    mux_settings.disable_track_statistics_tags = settings_.get_bool("mux.disable_track_statistics_tags");
    mux_settings.disable_header_compression = settings_.get_bool("mux.disable_header_compression");
    auto options = mux::build_mkvmerge_options(*plan, mux_settings);
    if (!options) {
        log_error(options.error());
        return finish("mux-options", Status::Failed);
    }
    EventMuxOptions event;
    event.options_file = mux::options_file_text(options->tokens);
    event.options = std::move(*options);
    send(event);
    return finish("mux-options", Status::Ok);
}

Status Engine::audio_delay(double delay_ms, int64_t rate, std::optional<Ns> video_end) {
    begin();
    // 9e12 ms is the most whole nanoseconds can hold (about 285 years).
    if (!(delay_ms > -9e12 && delay_ms < 9e12) || rate <= 0 || rate > 1'000'000'000) {
        log_msg(Msg::AudioValueInvalid, LogLevel::Error, "not a delay and a sample rate: {} ms at {} Hz", delay_ms,
                rate);
        return finish("audio-delay", Status::Failed);
    }
    EventAudioDelay event;
    event.delay_ms = delay_ms;
    event.bake = audio::bake_delay(audio::ms_to_ns(delay_ms), rate);
    event.video_end = video_end;
    if (video_end) {
        auto cap = audio::end_cap_samples(*video_end, rate);
        if (!cap) {
            log_error(cap.error());
            return finish("audio-delay", Status::Failed);
        }
        event.max_output_samples = *cap;
    }
    auto plan = audio::plan_for_delay(event.bake, event.max_output_samples);
    if (!plan) {
        log_error(plan.error());
        return finish("audio-delay", Status::Failed);
    }
    event.plan = plan->to_string();
    send(event);
    return finish("audio-delay", Status::Ok);
}

Status Engine::audio_frames(const std::string &family_name, const std::string &path) {
    begin();
    const auto family = audio::family_from_name(family_name);
    if (!family) {
        log_msg(Msg::AudioFamilyUnknown, LogLevel::Error, "no such codec family: {} (ac3, truehd, dts, aac, mpa)",
                family_name);
        return finish("audio-frames", Status::Failed);
    }
    auto map = audio::parse_frame_file(*family, path);
    if (!map) {
        log_error(map.error());
        return finish("audio-frames", Status::Failed);
    }
    EventAudioFrames event;
    event.path = path;
    event.family = family_name;
    event.rate = map->rate;
    event.units = static_cast<int64_t>(map->units());
    for (size_t i = 0; i < map->units(); i++) {
        event.entry_units += map->entry[i];
        event.samples += map->samples[i];
    }
    event.end = map->end();
    event.file_size = map->file_size;
    event.problems = std::move(map->problems);
    send(event);
    return finish("audio-frames", Status::Ok);
}

Status Engine::audio_opus(const std::string &path) {
    begin();
    const auto stream = audio::read_ogg_opus(path);
    if (!stream) {
        log_error(stream.error());
        return finish("audio-opus", Status::Failed);
    }
    EventAudioOpus event;
    event.path = path;
    event.serial = stream->serial;
    event.packets = static_cast<int64_t>(stream->packets.size());
    event.pre_skip = stream->pre_skip();
    event.final_granule = stream->final_granule();
    event.samples = Samples(0);
    for (const audio::OpusPacket &packet : stream->packets) {
        const auto samples = audio::opus_packet_samples(packet);
        if (!samples) {
            event.samples.reset();
            break;
        }
        *event.samples += *samples;
    }
    send(event);
    return finish("audio-opus", Status::Ok);
}

Status Engine::audio_cut(const std::string &kind_text, double delay_ms, const std::string &src, const std::string &dst,
                         std::optional<Ns> video_end, bool remove_dialnorm) {
    begin();
    auto kind = audio::kind_from_name(kind_text);
    if (!kind) kind = audio::passthrough_kind(kind_text);
    if (!kind) {
        log_msg(Msg::AudioFamilyUnknown, LogLevel::Error,
                "no such kind of audio cut: {} (ac3, truehd, dts, aac, mpa, pcm, opus, or a codec id like A_EAC3)",
                kind_text);
        return finish("audio-cut", Status::Failed);
    }
    if (!(delay_ms > -9e12 && delay_ms < 9e12)) {
        log_msg(Msg::AudioValueInvalid, LogLevel::Error, "not a delay: {} ms", delay_ms);
        return finish("audio-cut", Status::Failed);
    }
    EventAudioCut event;
    event.source = src;
    event.delay = audio::ms_to_ns(delay_ms);
    event.video_end = video_end;
    auto cut = audio::cut_passthrough(*kind, src, event.delay, video_end, dst, remove_dialnorm);
    if (!cut) {
        log_error(cut.error());
        return finish("audio-cut", Status::Failed);
    }
    event.cut = std::move(*cut);
    send(event);
    return finish("audio-cut", Status::Ok);
}

Status Engine::audio_finish(const std::string &src, double delay_ms, const std::string &out,
                            std::optional<Ns> video_end) {
    begin();
    auto failed = [&](const Error &error) {
        log_error(error);
        return finish("audio-finish", Status::Failed);
    };
    if (!(delay_ms > -9e12 && delay_ms < 9e12)) {
        log_msg(Msg::AudioValueInvalid, LogLevel::Error, "not a delay: {} ms", delay_ms);
        return finish("audio-finish", Status::Failed);
    }
    const audio::FlacTools tools{tool_path("ffmpeg", true), tool_path("ffprobe", true), tool_log_options(), &cancel_};
    // The plan is in the source's own samples, so its rate is read first.
    const auto format = audio::probe_source_format(src, 0, tools);
    if (!format) return failed(format.error());
    if (format->sample_rate <= 0) {
        log_msg(Msg::AudioFinishFailed, LogLevel::Error, "{} has no sample rate", src);
        return finish("audio-finish", Status::Failed);
    }
    EventAudioFinish event;
    event.source = src;
    event.delay = audio::ms_to_ns(delay_ms);
    event.video_end = video_end;
    event.bake = audio::bake_delay(event.delay, format->sample_rate);
    std::optional<Samples> cap;
    if (video_end) {
        const auto end_cap = audio::end_cap_samples(*video_end, format->sample_rate);
        if (!end_cap) return failed(end_cap.error());
        cap = *end_cap;
    }
    const auto plan = audio::plan_for_delay(event.bake, cap);
    if (!plan) return failed(plan.error());
    event.plan = plan->to_string();
    auto result = audio::finish(
        src, 0, *plan, out,
        [&](const audio::ExpectedOutput &expected) {
            return audio::delay_tags(delay_ms, event.bake, *plan, format->codec_name, expected.source_samples);
        },
        tools);
    if (!result) return failed(result.error());
    event.result = std::move(*result);
    const bool ok = event.result.ok();
    const std::vector<std::string> problems =
        event.result.check ? event.result.check->problems : std::vector<std::string>{"FLAC encode failed"};
    send(event);
    if (!ok) {
        std::string all;
        for (const std::string &problem : problems) all += (all.empty() ? "" : "; ") + problem;
        log_msg(Msg::AudioFinishFailed, LogLevel::Error, "{}: {}. The original track is kept.", src, all);
    }
    return finish("audio-finish", ok ? Status::Ok : Status::Failed);
}

Status Engine::decode(const std::string &path, int64_t stream_index) {
    begin();
    // (with the resampler the analysis setting names, as a correlation decodes)
    auto decoded = analysis::decode_audio(path, stream_index, analysis::kDefaultSampleRate,
                                          settings_.get_bool("analysis.use_soxr"), tool_path("ffmpeg", true), &cancel_);
    if (!decoded) {
        log_error(decoded.error());
        return finish("decode", Status::Failed);
    }
    for (analysis::Note &note : decoded->log) log_line({note.level, note.code, {}, std::move(note.text), false});
    media::Sha256 sum;
    sum.update({reinterpret_cast<const uint8_t *>(decoded->samples.data()), decoded->samples.size() * sizeof(float)});
    send(EventDecoded{path, stream_index, analysis::kDefaultSampleRate,
                      Samples(static_cast<int64_t>(decoded->samples.size())), sum.hex()});
    return finish("decode", Status::Ok);
}

// One track through the GPU worker's separate task: the audio in one shared
// block, the answer written by the worker into another.
Result<std::vector<float>> Engine::separate_track(std::span<const float> pcm, int64_t rate, const std::string &target,
                                                  const std::string &folder, const std::string &weights) {
    const auto say = [](std::string text) { log_line({LogLevel::Info, Msg::None, {}, std::move(text), false}); };
    const int64_t samples = static_cast<int64_t>(pcm.size());
    say(std::format("[SOURCE SEPARATION] Model directory: {}", folder));
    const analysis::SeparationTimeout limit =
        analysis::separation_timeout(samples, rate, settings_.get_int("analysis.source_separation_timeout"));
    for (const analysis::Note &note : limit.log) log_line({note.level, note.code, {}, note.text, false});
    if (pcm.empty()) return fail(Msg::SeparationFailed, "there is no audio to separate");

    auto in_block = SharedBlock::create(pcm.size_bytes(), "vsg-separate-in");
    if (!in_block) return std::unexpected(in_block.error());
    std::memcpy(in_block->bytes().data(), pcm.data(), pcm.size_bytes());
    auto out_block = SharedBlock::create(pcm.size_bytes(), "vsg-separate-out");
    if (!out_block) return std::unexpected(out_block.error());

    nlohmann::json windows = nlohmann::json::array();
    const std::vector<analysis::SeparationWindow> plan = analysis::plan_separation(
        samples, analysis::kSeparationWindowSeconds * rate, analysis::kSeparationContextSeconds * rate);
    for (const analysis::SeparationWindow &w : plan)
        windows.push_back({{"start", w.start}, {"end", w.end}, {"from", w.from}, {"to", w.to}});
    if (plan.size() > 1)
        log_line({LogLevel::Detail,
                  Msg::None,
                  {},
                  std::format("[SOURCE SEPARATION] In {} windows of {} s, each with {} s of the audio around it",
                              plan.size(), analysis::kSeparationWindowSeconds, analysis::kSeparationContextSeconds),
                  false});
    const std::string request =
        nlohmann::json{{"weights", weights},          {"input", {{"path", in_block->path()}, {"samples", samples}}},
                       {"output", out_block->path()}, {"target", target},
                       {"windows", windows},          {"memory_share", settings_.get_number("gpu.memory_share")}}
            .dump();
    auto request_block = SharedBlock::create(request.size(), "vsg-separate-request");
    if (!request_block) return std::unexpected(request_block.error());
    std::memcpy(request_block->bytes().data(), request.data(), request.size());

    bool valid = false;
    std::string failure;
    GpuWorkerCallbacks callbacks;
    callbacks.on_progress = [&](double done) { send(EventProgress{"separate", done}); };
    callbacks.on_result = [&](const std::string &text) {
        const nlohmann::json result = nlohmann::json::parse(text, nullptr, false);
        if (!result.is_object() || !result.contains("failed")) return;
        valid = true;
        const nlohmann::json &failed = result["failed"];
        if (failed.is_null()) return;
        if (!failed.is_object()) {
            valid = false;
            return;
        }
        // (the Python app's separation fails in the same cases, with the library's words)
        const std::string reason = failed.value("reason", ""), stem = failed.value("stem", "");
        const std::string where = std::format("window {} of {}", failed.value("window", int64_t{0}) + 1, plan.size());
        if (reason == "silent_input")
            failure = std::format("{} is silent: there is nothing to separate", where);
        else if (reason == "flat_input")
            failure = std::format("{} holds no sound, only one level", where);
        else if (reason == "silent_stem")
            failure = std::format("the model found no {} in {}", stem, where);
        else if (reason == "not_finite")
            failure = std::format("the model's {} for {} are not numbers", stem, where);
        else
            failure = std::format("{} could not be separated ({})", where, reason);
    };

    // The worker is stopped when the command is cancelled or its time is up.
    std::atomic<bool> stop{false}, timed_out{false};
    Result<void> ran;
    {
        std::mutex guard;
        std::condition_variable wake;
        bool done = false;
        std::jthread watch([&] {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(limit.seconds);
            std::unique_lock lock(guard);
            while (!done) {
                if (cancel_.load()) {
                    stop.store(true);
                } else if (std::chrono::steady_clock::now() >= deadline) {
                    timed_out.store(true);
                    stop.store(true);
                }
                if (stop.load()) break;
                wake.wait_for(lock, std::chrono::milliseconds(100));
            }
        });
        ran = run_gpu_worker({"separate", request_block->path()}, static_cast<int>(settings_.get_int("gpu.device")),
                             stop, callbacks);
        {
            const std::lock_guard lock(guard);
            done = true;
        }
        wake.notify_all();
    }
    if (timed_out.load())
        return fail(
            Msg::SeparationTimedOut,
            std::format("the separation was stopped after {} s (analysis.source_separation_timeout)", limit.seconds));
    if (!ran) return std::unexpected(ran.error());
    if (!valid) return fail(Msg::AnalysisWorkerResultInvalid, "the GPU worker's result is not what was asked for");
    if (!failure.empty()) return fail(Msg::SeparationFailed, failure);

    std::vector<float> separated(pcm.size());
    std::memcpy(separated.data(), out_block->bytes().data(), pcm.size_bytes());
    say(std::format("[SOURCE SEPARATION] Separation complete. Output length: {} samples", samples));
    return separated;
}

// apply_source_separation in the Python app: both tracks, or neither.
// Separated audio cannot be compared with audio as it was.
bool Engine::separate_pair(std::vector<float> &ref, std::vector<float> &tgt, int64_t rate, const std::string &target,
                           const std::string &model_name, const std::string &role, std::vector<float> *kept) {
    const auto say = [](std::string text) { log_line({LogLevel::Info, Msg::None, {}, std::move(text), false}); };
    say(std::format("[SOURCE SEPARATION] Mode: {}", target));
    say(std::format("[SOURCE SEPARATION] Model: {}", model_name));
    say(std::format("[SOURCE SEPARATION] Applying to Source 1 vs {} comparison", role));
    std::string folder = settings_.get_text("analysis.source_separation_model_dir");
    if (folder.empty()) folder = where().separation_models;
    const auto gave_up = [&](const Error &error, const char *which) {
        log_line({LogLevel::Warning, error.code, {}, error.text, false});
        say(std::format("[SOURCE SEPARATION] {} separation failed, using original audio for both", which));
        return false;
    };

    const auto model = analysis::find_separation_model(folder, model_name);
    Result<std::vector<float>> ref_out = std::vector<float>();
    if (kept && !kept->empty()) {
        // Source 1 is the same for every source of a job: separated once
        say("[SOURCE SEPARATION] Reusing separated Source 1 audio from this job");
        if (!model) return gave_up(model.error(), "Target");
        ref_out = *kept;
    } else {
        say("[SOURCE SEPARATION] Processing reference audio (Source 1)...");
        if (!model) return gave_up(model.error(), "Reference");
        ref_out = separate_track(ref, rate, target, folder, model->weights);
        if (!ref_out) return gave_up(ref_out.error(), "Reference");
    }
    say(std::format("[SOURCE SEPARATION] Processing target audio ({})...", role));
    auto tgt_out = separate_track(tgt, rate, target, folder, model->weights);
    if (!tgt_out) return gave_up(tgt_out.error(), "Target");
    say("[SOURCE SEPARATION] Both sources processed successfully");
    if (kept && kept->empty()) *kept = *ref_out;
    ref = std::move(*ref_out);
    tgt = std::move(*tgt_out);
    return true;
}

Status Engine::correlate(const std::string &ref_path, int64_t ref_stream, const std::string &tgt_path,
                         int64_t tgt_stream, const std::string &role, bool separate, const std::string &stepping_data) {
    begin();
    if (settings_.get_text("analysis.correlation_method") == "VideoDiff") {
        log_msg(Msg::UsageError, LogLevel::Error,
                "The method set is VideoDiff, which measures two videos: use the videodiff command");
        return finish("correlate", Status::Failed);
    }
    PairWork work;
    work.ref_path = ref_path;
    work.ref_stream = ref_stream;
    work.tgt_path = tgt_path;
    work.tgt_stream = tgt_stream;
    work.role = role;
    work.separate = separate;
    std::optional<EventCorrelation> event;
    Error error;
    const Status status = correlate_pair(work, event, error);
    if (status == Status::Failed) log_error(error);
    if (status != Status::Ok || !event) return finish("correlate", status);
    if (!stepping_data.empty()) {
        // (AnalysisStep: "Save dense data for stepping correction")
        if (event->diagnosis.kind != analysis::DiagnosisKind::Stepping || event->methods.empty()) {
            log_text(LogLevel::Info, "[Stepping] The delays do not come in steps: {} is not written", stepping_data);
        } else if (auto written = stepping::write_stepping_data(stepping_data, role, tgt_stream,
                                                                event->methods.front().results, event->diagnosis);
                   !written) {
            log_error(written.error());
            send(*event);
            return finish("correlate", Status::Failed);
        } else {
            log_text(LogLevel::Info, "[Stepping] Dense analysis data saved to {}", stepping_data);
        }
    }
    send(*event);
    return finish("correlate", event->delay ? Status::Ok : Status::Failed);
}

Status Engine::correlate_pair(const PairWork &work, std::optional<EventCorrelation> &out, Error &error) {
    const std::string &ref_path = work.ref_path, &tgt_path = work.tgt_path, &role = work.role;
    const int64_t ref_stream = work.ref_stream, tgt_stream = work.tgt_stream;
    const bool separate = work.separate;
    const auto failed = [&error](const Error &why) {
        error = why;
        return Status::Failed;
    };
    const auto say = [](std::string text) { log_line({LogLevel::Info, Msg::None, {}, std::move(text), false}); };
    const auto log_notes = [](std::vector<analysis::Note> &notes) {
        for (analysis::Note &note : notes) log_line({note.level, note.code, {}, std::move(note.text), false});
    };
    const int64_t rate = analysis::kDefaultSampleRate;

    // Both streams as the correlation gets them, then the filter the settings name.
    const bool use_soxr = settings_.get_bool("analysis.use_soxr");
    if (work.step_lines)
        say(std::format("[DECODE DEBUG] Decoding ref: -map 0:a:{} from {}", ref_stream, py::path_name(ref_path)));
    auto ref = analysis::decode_audio(ref_path, ref_stream, rate, use_soxr, tool_path("ffmpeg", true), &cancel_);
    if (!ref) return failed(ref.error());
    log_notes(ref->log);
    if (work.step_lines)
        say(std::format("[DECODE DEBUG] Decoding tgt: -map 0:a:{} from {}", tgt_stream, py::path_name(tgt_path)));
    auto tgt = analysis::decode_audio(tgt_path, tgt_stream, rate, use_soxr, tool_path("ffmpeg", true), &cancel_);
    if (!tgt) return failed(tgt.error());
    log_notes(tgt->log);
    if (work.step_lines) {
        // what was decoded, as numpy describes an array of 32-bit floats
        const auto stats = [&say](const char *name, const std::vector<float> &pcm) {
            if (pcm.empty()) return; // (numpy has no least or greatest of nothing: the Python app stops there)
            const auto [low, high] = std::minmax_element(pcm.begin(), pcm.end());
            say(std::format("[DECODE DEBUG] {}: shape=({},), min={:.6f}, max={:.6f}, std={:.6f}", name, pcm.size(),
                            static_cast<double>(*low), static_cast<double>(*high),
                            static_cast<double>(np::std(std::span<const float>(pcm)))));
        };
        if (ref->samples.empty() || tgt->samples.empty())
            return failed(Error{Msg::AnalysisWorkerResultInvalid,
                                "zero-size array to reduction operation minimum which has no identity"});
        stats("ref_pcm", ref->samples);
        stats("tgt_pcm", tgt->samples);
    }

    // Source separation, for a pair that asks for it when a mode is set. The
    // method and the delay mode for separated pairs are then used whether or
    // not the separation itself worked, as in the Python app.
    std::optional<EventCorrelation::Separation> separation;
    const std::string separation_mode = settings_.get_text("analysis.source_separation_mode");
    const std::string separation_target = separate ? analysis::separation_target(separation_mode) : std::string();
    const bool source_separated = !separation_target.empty() && !work.qa_min_match;
    if (source_separated) {
        separation = EventCorrelation::Separation{separation_mode,
                                                  settings_.get_text("analysis.source_separation_model"), false};
        separation->applied = separate_pair(ref->samples, tgt->samples, rate, separation_target, separation->model,
                                            role, work.separated_ref);
        if (cancel_.load()) return Status::Cancelled;
    }

    analysis::FilterSettings filter;
    filter.filtering_method = settings_.get_text("analysis.filtering_method");
    filter.filter_bandpass_lowcut_hz = settings_.get_number("analysis.filter_bandpass_lowcut_hz");
    filter.filter_bandpass_highcut_hz = settings_.get_number("analysis.filter_bandpass_highcut_hz");
    filter.filter_bandpass_order = settings_.get_int("analysis.filter_bandpass_order");
    filter.audio_bandlimit_hz = settings_.get_int("analysis.audio_bandlimit_hz");
    filter.filter_lowpass_taps = settings_.get_int("analysis.filter_lowpass_taps");
    std::vector<analysis::Note> filter_log = analysis::apply_filtering(ref->samples, tgt->samples, rate, filter);
    // (the line that names the filter is the analysis step's; a trial track's check filters without it)
    if (work.qa_min_match)
        std::erase_if(filter_log, [](const analysis::Note &note) { return note.text.starts_with("Applying "); });
    log_notes(filter_log);
    // (the measurement always runs in the worker, a process of its own; a job says so, as the Python app's does)
    if (work.step_lines) say("[Correlation] Running dense correlation in subprocess (GPU isolation)...");

    // The audio goes into shared memory, where the worker reads it without a
    // copy; each block is gone when this command ends.
    const auto share = [](std::vector<float> &samples, const char *label) -> Result<SharedBlock> {
        auto block = SharedBlock::create(samples.size() * sizeof(float), label);
        if (!block) return block;
        if (!samples.empty()) std::memcpy(block->bytes().data(), samples.data(), samples.size() * sizeof(float));
        std::vector<float>().swap(samples); // the decoded copy is no longer needed
        return block;
    };
    auto ref_block = share(ref->samples, "vsg-correlate-ref");
    if (!ref_block) return failed(ref_block.error());
    auto tgt_block = share(tgt->samples, "vsg-correlate-tgt");
    if (!tgt_block) return failed(tgt_block.error());
    const std::span<const float> ref_pcm(reinterpret_cast<const float *>(ref_block->bytes().data()),
                                         ref_block->size() / sizeof(float));
    const std::span<const float> tgt_pcm(reinterpret_cast<const float *>(tgt_block->bytes().data()),
                                         tgt_block->size() / sizeof(float));

    analysis::CorrelationSettings settings;
    settings.dense_window_s = settings_.get_number("analysis.dense_window_s");
    settings.dense_hop_s = settings_.get_number("analysis.dense_hop_s");
    settings.dense_silence_threshold_db = settings_.get_number("analysis.dense_silence_threshold_db");
    settings.correlation_method = settings_.get_text("analysis.correlation_method");
    settings.correlation_method_source_separated = settings_.get_text("analysis.correlation_method_source_separated");
    settings.audio_peak_fit = settings_.get_bool("analysis.audio_peak_fit");
    settings.dense_outlier_threshold_ms = settings_.get_number("analysis.dense_outlier_threshold_ms");
    settings.detection_dbscan_epsilon_ms = settings_.get_number("analysis.detection_dbscan_epsilon_ms");
    settings.detection_dbscan_min_samples_pct = settings_.get_number("analysis.detection_dbscan_min_samples_pct");
    for (int m = 0; m < analysis::kMethodCount; m++)
        settings.multi_corr[m] = settings_.get_bool(std::string("analysis.multi_corr_") +
                                                    analysis::method_id(static_cast<analysis::Method>(m)));
    const double min_match = work.qa_min_match ? *work.qa_min_match : settings_.get_number("analysis.min_match_pct");

    const auto started = std::chrono::steady_clock::now();
    const auto seconds = [started] {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    };
    auto plan = work.qa_min_match
                    ? analysis::plan_job(ref_pcm, tgt_pcm, rate, settings, false, false, 5.0, 95.0)
                    : analysis::plan_job(ref_pcm, tgt_pcm, rate, settings, source_separated,
                                         settings_.get_bool("analysis.multi_correlation_enabled") && !work.merging,
                                         settings_.get_number("analysis.scan_start_percentage"),
                                         settings_.get_number("analysis.scan_end_percentage"));
    if (!plan) return failed(plan.error());
    log_notes(plan->log);
    if (cancel_.load()) return Status::Cancelled;

    // The worker measures every window that is not silent, with every method.
    const size_t active = plan->active.starts.size();
    std::vector<analysis::MethodValues> values(plan->methods.size());
    std::string device;
    if (active > 0) {
        nlohmann::json methods = nlohmann::json::array();
        for (analysis::Method method : plan->methods) methods.push_back(analysis::method_id(method));
        const std::string request = nlohmann::json{{"rate", rate},
                                                   {"window", plan->windows.window_samples},
                                                   {"ref", {{"path", ref_block->path()}, {"samples", ref_pcm.size()}}},
                                                   {"tgt", {{"path", tgt_block->path()}, {"samples", tgt_pcm.size()}}},
                                                   {"starts", plan->active.starts},
                                                   {"methods", methods},
                                                   {"scc_peak_fit", plan->scc_peak_fit},
                                                   {"memory_share", settings_.get_number("gpu.memory_share")}}
                                        .dump();
        auto request_block = SharedBlock::create(request.size(), "vsg-correlate-request");
        if (!request_block) return failed(request_block.error());
        std::memcpy(request_block->bytes().data(), request.data(), request.size());

        bool valid = false;
        const double worker_started = seconds();
        double last_report = worker_started;
        GpuWorkerCallbacks callbacks;
        callbacks.on_progress = [&](double done) {
            send(EventProgress{"correlate", done});
            // As the Python app: a line every 5 s of a long run. Here it
            // counts the windows the worker has to do, the silent ones
            // having been set aside before it started.
            if (const double now = seconds(); now - last_report > 5.0) {
                last_report = now;
                const analysis::Note line =
                    analysis::dense_progress_line(static_cast<int64_t>(done * static_cast<double>(active)),
                                                  static_cast<int64_t>(active), now - worker_started);
                log_line({line.level, line.code, {}, line.text, false});
            }
        };
        callbacks.on_result = [&](const std::string &text) {
            const nlohmann::json result = nlohmann::json::parse(text, nullptr, false);
            if (!result.is_object() || !result.contains("runs") || result["runs"].size() != values.size()) return;
            device = result.value("device", "");
            // (a value that is not a number arrives as null)
            const auto numbers = [active](const nlohmann::json &list, std::vector<double> &into) {
                if (!list.is_array() || list.size() != active) return false;
                for (const nlohmann::json &v : list) {
                    if (!v.is_number() && !v.is_null()) return false;
                    into.push_back(v.is_null() ? std::nan("") : v.get<double>());
                }
                return true;
            };
            for (size_t m = 0; m < values.size(); m++)
                if (!numbers(result["runs"][m].value("delay_ms", nlohmann::json()), values[m].delay_ms) ||
                    !numbers(result["runs"][m].value("confidence", nlohmann::json()), values[m].confidence))
                    return;
            valid = true;
        };
        auto ran = run_gpu_worker({"correlate", request_block->path()},
                                  static_cast<int>(settings_.get_int("gpu.device")), cancel_, callbacks);
        if (cancel_.load()) return Status::Cancelled;
        if (!ran) return failed(ran.error());
        if (!valid)
            return failed(Error{Msg::AnalysisWorkerResultInvalid, "the GPU worker's result is not what was asked for"});
    }

    analysis::JobResult job = analysis::finish_job(*plan, values, min_match, seconds());
    log_notes(job.log);
    if (work.qa_min_match) {
        EventCorrelation windows;
        windows.ref_path = ref_path;
        windows.tgt_path = tgt_path;
        windows.ref_stream = ref_stream;
        windows.tgt_stream = tgt_stream;
        windows.windows = plan->windows;
        windows.silent_windows = plan->active.silent;
        windows.device = device;
        for (size_t m = 0; m < plan->methods.size(); m++)
            windows.methods.push_back({analysis::method_name(plan->methods[m]), std::move(job.by_method[m])});
        out = std::move(windows);
        return Status::Ok;
    }

    // What the results show: one delay, a steady drift, or steps. The drift
    // test wants the first file's video frame rate (film sped up to 25
    // frames a second is its own case) and the second file's audio codec.
    EventCorrelation event;
    if (const auto probed = media::probe_file(ref_path)) {
        for (const media::StreamInfo &stream : probed->streams) {
            if (stream.kind != media::StreamKind::Video) continue;
            if (stream.frame_rate.den() != 0)
                event.ref_framerate =
                    static_cast<double>(stream.frame_rate.num()) / static_cast<double>(stream.frame_rate.den());
            break;
        }
    }
    event.tgt_codec_id = "unknown";
    if (const auto info = media::read_mkv_info(tool_path("mkvmerge", false), tgt_path, tool_log_options(), &cancel_)) {
        int64_t audio = 0;
        for (const media::MkvTrack &track : info->tracks) {
            if (track.type != "audio") continue;
            if (audio++ == tgt_stream && track.has_codec_id) event.tgt_codec_id = track.codec_id;
        }
    }
    analysis::DiagnosisSettings diagnosis_settings;
    diagnosis_settings.detection_dbscan_epsilon_ms = settings.detection_dbscan_epsilon_ms;
    diagnosis_settings.detection_dbscan_min_samples_pct = settings.detection_dbscan_min_samples_pct;
    diagnosis_settings.dense_window_s = settings.dense_window_s;
    diagnosis_settings.drift_detection_r2_threshold = settings_.get_number("analysis.drift_detection_r2_threshold");
    diagnosis_settings.drift_detection_r2_threshold_lossless =
        settings_.get_number("analysis.drift_detection_r2_threshold_lossless");
    diagnosis_settings.drift_detection_slope_threshold_lossy =
        settings_.get_number("analysis.drift_detection_slope_threshold_lossy");
    diagnosis_settings.drift_detection_slope_threshold_lossless =
        settings_.get_number("analysis.drift_detection_slope_threshold_lossless");
    diagnosis_settings.stepping_correction_mode = settings_.get_text("analysis.stepping_correction_mode");
    diagnosis_settings.stepping_quality_mode = settings_.get_text("analysis.stepping_quality_mode");
    diagnosis_settings.stepping_min_cluster_percentage =
        settings_.get_number("analysis.stepping_min_cluster_percentage");
    diagnosis_settings.stepping_min_cluster_duration_s =
        settings_.get_number("analysis.stepping_min_cluster_duration_s");
    diagnosis_settings.stepping_min_match_quality_pct = settings_.get_number("analysis.stepping_min_match_quality_pct");
    diagnosis_settings.stepping_min_total_clusters = settings_.get_int("analysis.stepping_min_total_clusters");
    diagnosis_settings.stepping_filtered_fallback = settings_.get_text("analysis.stepping_filtered_fallback");
    diagnosis_settings.stepping_diagnostics_verbose = settings_.get_bool("analysis.stepping_diagnostics_verbose");
    event.diagnosis =
        analysis::diagnose_audio_issue(job.by_method[0], diagnosis_settings, event.ref_framerate, event.tgt_codec_id);
    log_notes(event.diagnosis.log);
    event.diagnosis.log.clear();
    std::optional<std::pair<Ms, double>> given_delay;
    if (work.after_diagnosis) given_delay = work.after_diagnosis(event.diagnosis, job.by_method[0]);

    // One delay from the first method's windows.
    analysis::DelaySettings delay_settings;
    delay_settings.min_accepted_pct = settings_.get_number("analysis.min_accepted_pct");
    delay_settings.first_stable_early_pct = settings_.get_number("analysis.first_stable_early_pct");
    delay_settings.early_cluster_early_pct = settings_.get_number("analysis.early_cluster_early_pct");
    delay_settings.early_cluster_min_presence_pct = settings_.get_number("analysis.early_cluster_min_presence_pct");
    event.delay_mode = settings_.get_text(source_separated ? "analysis.delay_selection_mode_source_separated"
                                                           : "analysis.delay_selection_mode");
    event.separation = separation;
    analysis::Selected selected;
    if (given_delay) {
        analysis::DelayCalculation first_part;
        first_part.rounded = given_delay->first;
        first_part.raw_ms = given_delay->second;
        first_part.selection_method = event.delay_mode;
        first_part.total_windows = static_cast<int64_t>(job.by_method[0].size());
        for (const analysis::WindowResult &r : job.by_method[0]) first_part.accepted_windows += r.accepted ? 1 : 0;
        selected.delay = first_part;
    } else {
        selected = analysis::calculate_delay(job.by_method[0], delay_settings, event.delay_mode, role);
        log_notes(selected.log);
    }

    // How steady the delays are (group by group for a stepped track).
    if (selected.delay) {
        analysis::StabilitySettings stability_settings;
        stability_settings.sync_stability_enabled = settings_.get_bool("analysis.sync_stability_enabled");
        stability_settings.sync_stability_variance_threshold =
            settings_.get_number("analysis.sync_stability_variance_threshold");
        stability_settings.sync_stability_min_windows = settings_.get_int("analysis.sync_stability_min_windows");
        stability_settings.sync_stability_outlier_mode = settings_.get_text("analysis.sync_stability_outlier_mode");
        stability_settings.sync_stability_outlier_threshold =
            settings_.get_number("analysis.sync_stability_outlier_threshold");
        const bool stepped = event.diagnosis.kind == analysis::DiagnosisKind::Stepping;
        analysis::StabilityResult stability = analysis::analyze_sync_stability(
            job.by_method[0], role, stability_settings,
            stepped ? std::span<const analysis::ClusterDiagnostic>(event.diagnosis.cluster_details)
                    : std::span<const analysis::ClusterDiagnostic>());
        log_notes(stability.log);
        event.stability = std::move(stability.stability);
    }

    event.ref_path = ref_path;
    event.tgt_path = tgt_path;
    event.ref_stream = ref_stream;
    event.tgt_stream = tgt_stream;
    event.ref_samples = Samples(static_cast<int64_t>(ref_pcm.size()));
    event.tgt_samples = Samples(static_cast<int64_t>(tgt_pcm.size()));
    event.windows = plan->windows;
    event.silent_windows = plan->active.silent;
    event.device = device;
    for (size_t m = 0; m < plan->methods.size(); m++)
        event.methods.push_back({analysis::method_name(plan->methods[m]), std::move(job.by_method[m])});
    event.delay = selected.delay;
    out = std::move(event);
    return Status::Ok;
}

Status Engine::subtitles(const std::string &path, const std::string &out, const std::string &rounding) {
    SubtitleWork work;
    work.rounding = rounding;
    return subtitles(path, out, work);
}

Status Engine::subtitles(const std::string &path, const std::string &out, const SubtitleWork &work) {
    const std::string &rounding = work.rounding;
    begin();
    auto data = subtitles::read_file(path);
    if (!data) {
        log_error(data.error());
        return finish("subtitles", Status::Failed);
    }
    EventSubtitles event;
    event.path = path;
    event.format = data->source_format;
    event.encoding = data->source_encoding;
    event.encoding_found = data->source_found_by;
    event.detector = data->source_detector;
    event.has_mark = data->source_had_mark;
    event.replaced = data->source_replaced;
    // A file that is neither marked nor UTF-8 was judged, and a judgement can be wrong: say so.
    if (event.encoding_found == "detector")
        log_msg(Msg::SubtitleEncodingGuessed, LogLevel::Info, "{} is not UTF-8: read as {} (the detector's answer)",
                path, event.encoding);
    if (event.encoding_found == "fallback")
        log_msg(Msg::SubtitleEncodingGuessed, LogLevel::Warning,
                "{} is not UTF-8 and the detector {}: read as windows-1252", path,
                event.detector.empty() ? std::string("could not tell what it is")
                                       : "says " + event.detector + ", which the app has no table for");
    if (event.replaced > 0)
        log_msg(Msg::SubtitleBytesReplaced, LogLevel::Warning,
                "{}: {} places are not {} text and were replaced by U+FFFD", path, event.replaced, event.encoding);
    if (work.delay_ms) {
        std::vector<std::string> lines;
        const subtitles::OperationResult moved = subtitles::time_based_sync(*data, *work.delay_ms, true, lines);
        for (const std::string &line : lines) log_text(LogLevel::Info, "{}", line);
        event.delay_ms = work.delay_ms;
        event.lines_moved = moved.events_affected;
    }
    // The style operations, in the order a job applies them: the rescale, then the size multiplier.
    const auto note = [&](const subtitles::OperationResult &done, const std::vector<std::string> &lines) {
        for (const std::string &line : lines) log_text(LogLevel::Info, "{}", line);
        event.operations.push_back({done.operation, done.success ? done.summary : done.error.value_or(""),
                                    done.events_affected, done.styles_affected});
    };
    if (work.rescale_to) {
        std::vector<std::string> lines;
        const auto ratio = [](const std::pair<int64_t, int64_t> &r) { return subtitles::Ratio{r.first, r.second}; };
        const auto done = subtitles::apply_rescale(
            *data, *work.rescale_to, lines, work.source_dar ? std::optional(ratio(*work.source_dar)) : std::nullopt,
            ratio(work.target_sar), work.source_size);
        if (!done) {
            log_error(done.error());
            return finish("subtitles", Status::Failed);
        }
        note(*done, lines);
    }
    if (work.size_multiplier) {
        std::vector<std::string> lines;
        const subtitles::OperationResult done = subtitles::apply_size_multiplier(*data, *work.size_multiplier, lines);
        note(done, lines);
        if (!done.success) {
            log_msg(Msg::SubtitleValueInvalid, LogLevel::Error, "{}",
                    done.error.value_or("the size multiplier cannot be applied"));
            return finish("subtitles", Status::Failed);
        }
    }
    // The frame times of the video the lines are shown on, for writing.
    std::optional<subtitles::FrameTable> grid;
    if (!work.frames_of.empty() && !out.empty()) {
        const auto failed = [&](const Error &error) {
            log_error(error);
            return finish("subtitles", error.code == Msg::FrameIndexCancelled ? Status::Cancelled : Status::Failed);
        };
        const auto index_file = media::frame_index_path(work.frames_of, work.index_folder);
        if (!index_file) return failed(index_file.error());
        log_text(LogLevel::Info, "[FrameGrid] Reading frame timestamps of {} (ffms2 index)...",
                 py::path_name(work.frames_of));
        auto table = subtitles::read_frame_table(work.frames_of, *index_file, &cancel_);
        if (!table) return failed(table.error());
        log_text(LogLevel::Info, "[FrameGrid] {}: {}", py::path_name(work.frames_of), table->label());
        event.frame_grid = table->label();
        grid = std::move(*table);
    }
    for (const subtitles::Event &line : data->events) (line.is_comment ? event.comment_lines : event.dialogue_lines)++;
    event.sections = data->section_order;
    for (const subtitles::Style &style : data->styles) event.styles.push_back(style.name);
    event.style_counts = data->style_counts();
    std::tie(event.first_ms, event.last_ms) = data->timing_range();
    event.warnings = data->validate();
    if (!out.empty()) {
        if (const auto done = subtitles::write_file(*data, out, rounding, grid ? &*grid : nullptr, &event.surgical);
            !done) {
            log_error(done.error());
            return finish("subtitles", Status::Failed);
        }
        std::error_code ignored;
        event.written = out;
        event.rounding = rounding.empty() ? "floor" : rounding;
        event.written_bytes = static_cast<int64_t>(std::filesystem::file_size(out, ignored));
    }
    send(event);
    return finish("subtitles", Status::Ok);
}

Status Engine::videodiff(const std::string &ref_path, const std::string &tgt_path) {
    begin();
    std::optional<EventVideoDiff> event;
    Error error;
    const Status status = videodiff_pair(ref_path, tgt_path, event, error);
    if (status == Status::Failed) log_error(error);
    if (status == Status::Ok && event) send(*event);
    return finish("videodiff", status);
}

Status Engine::videodiff_pair(const std::string &ref_path, const std::string &tgt_path,
                              std::optional<EventVideoDiff> &out, Error &error) {
    const auto log_notes = [](std::vector<analysis::Note> &notes) {
        for (analysis::Note &note : notes) log_line({note.level, note.code, {}, std::move(note.text), false});
        notes.clear();
    };
    analysis::VideoDiffSettings settings;
    settings.videodiff_sample_fps = settings_.get_number("analysis.videodiff_sample_fps");
    settings.videodiff_match_threshold = settings_.get_int("analysis.videodiff_match_threshold");
    settings.videodiff_min_matches = settings_.get_int("analysis.videodiff_min_matches");
    settings.videodiff_inlier_threshold_ms = settings_.get_number("analysis.videodiff_inlier_threshold_ms");
    std::vector<analysis::Note> log = analysis::videodiff_intro(settings);
    log_notes(log);

    // A video's own frame rate, for reading every frame (as the Python app finds it, quirks included).
    const auto native_fps = [this](const std::string &path) {
        return analysis::probe_fps(path, tool_path("ffprobe", true), tool_log_options(), &cancel_);
    };
    EventVideoDiff event;
    event.ref_path = ref_path;
    event.tgt_path = tgt_path;
    const bool every_frame = settings.videodiff_sample_fps <= 0;
    const std::string ffmpeg = tool_path("ffmpeg", true);
    const auto log_note = [](const analysis::Note &note) { log_line({note.level, note.code, {}, note.text, false}); };
    // each video in turn: its rate, then its frames
    const auto read = [&](const std::string &path, double &fps) {
        fps = every_frame ? native_fps(path) : settings.videodiff_sample_fps;
        log_note(analysis::extracting_note(path, settings.videodiff_sample_fps, fps));
        analysis::FrameHashes frames =
            analysis::extract_frame_hashes(path, settings.videodiff_sample_fps, fps, ffmpeg, &cancel_);
        log_notes(frames.log);
        return frames;
    };
    const analysis::FrameHashes ref = read(ref_path, event.ref_fps);
    if (cancel_.load()) return Status::Cancelled;
    const analysis::FrameHashes tgt = read(tgt_path, event.tgt_fps);
    if (cancel_.load()) return Status::Cancelled;

    const auto analyzed = analysis::analyze_frames(ref, tgt, settings, ref_path, tgt_path, log);
    log_notes(log);
    if (!analyzed) {
        error = analyzed.error();
        return Status::Failed;
    }
    event.result = *analyzed;
    out = std::move(event);
    return Status::Ok;
}

media::ToolLogOptions Engine::tool_log_options() const {
    media::ToolLogOptions options;
    options.compact = settings_.get_bool("log.compact");
    options.tail_lines = static_cast<int>(settings_.get_int("log.tail_lines"));
    options.error_tail = static_cast<int>(settings_.get_int("log.error_tail"));
    options.progress_step = static_cast<int>(settings_.get_int("log.progress_step"));
    return options;
}

std::string Engine::tool_path(const std::string &name, bool bundled) const {
    const std::string &configured = settings_.get_text("tools." + name);
    if (!configured.empty()) return configured;
    if (bundled) {
        std::string beside = program_dir() + "/" + name;
        std::error_code ec;
        if (std::filesystem::exists(beside, ec)) return beside;
    }
    return name;
}

std::string Engine::mediainfo_path() const {
    const std::string &configured = settings_.get_text("tools.mediainfo");
    return find_program(configured.empty() ? "mediainfo" : configured);
}

Status Engine::video_properties(const std::string &path, const std::string &other) {
    begin();
    const std::string ffprobe = tool_path("ffprobe", true), mediainfo = mediainfo_path();
    bool read = true;
    const auto detect = [&](const std::string &video) {
        media::VideoProperties props =
            media::detect_video_properties(video, ffprobe, mediainfo, tool_log_options(), &cancel_);
        // (the Python app goes on with its stand-in values; the command says when nothing was read)
        if (props.detection_source == "fallback") read = false;
        send(EventVideoProperties{video, props, media::frame_clock_rate(props)});
        return props;
    };
    const media::VideoProperties first = detect(path);
    if (!other.empty() && !cancel_) {
        const media::VideoProperties second = detect(other);
        std::vector<std::string> lines;
        media::VideoComparison result = media::compare_video_properties(first, second, lines);
        for (const std::string &line : lines) log_text(LogLevel::Info, "{}", line);
        send(EventVideoComparison{path, other, std::move(result)});
    }
    if (cancel_) return finish("video-props", Status::Cancelled);
    return finish("video-props", read ? Status::Ok : Status::Failed);
}

Status Engine::frame_table(const std::string &path, const std::string &index_folder) {
    begin();
    const auto failed = [&](const Error &error) {
        log_error(error);
        return finish("frame-table", error.code == Msg::FrameIndexCancelled ? Status::Cancelled : Status::Failed);
    };
    const auto index_file = media::frame_index_path(path, index_folder);
    if (!index_file) return failed(index_file.error());
    const std::string name = py::path_name(path);
    log_text(LogLevel::Info, "[FrameGrid] Reading frame timestamps of {} (ffms2 index)...", name);
    const auto index = media::read_frame_index(path, *index_file, &cancel_);
    if (!index) return failed(index.error());
    const auto table = subtitles::frame_table_of(*index);
    if (!table) return failed(table.error());
    log_text(LogLevel::Info, "[FrameGrid] {}: {}", name, table->label());

    // The constant-rate formula the video may be given, to see whether it gives the real times.
    const media::VideoProperties props = media::detect_video_properties(path, tool_path("ffprobe", true),
                                                                        mediainfo_path(), tool_log_options(), &cancel_);
    if (cancel_) return finish("frame-table", Status::Cancelled);
    EventFrameTable event;
    event.path = path;
    event.index_file = *index_file;
    event.built = index->built;
    event.rebuilt = index->rebuilt;
    event.frames = table->size();
    event.label = table->label();
    event.nominal_frame_ms = table->nominal_frame_ms();
    event.last_ms = table->times_ms().back();
    const subtitles::TimelineCheck timeline = subtitles::check_timeline(*table);
    event.first_ms = timeline.first_frame_ms;
    event.regular_max_ms = timeline.regular_max_ms;
    event.gaps = timeline.gaps;
    event.clock = media::frame_clock_rate(props);
    const std::optional<subtitles::FrameClock> clock =
        event.clock ? std::optional(subtitles::FrameClock(event.clock->first, event.clock->second)) : std::nullopt;
    event.notes = subtitles::timeline_notes(*table, clock ? &*clock : nullptr);
    for (const subtitles::FrameGridNote &note : event.notes)
        log_text(note.warning ? LogLevel::Warning : LogLevel::Info, "[FrameGrid] {}{}", note.warning ? "⚠ " : "",
                 note.message);
    send(event);
    return finish("frame-table", Status::Ok);
}

Result<ocr::TrackOutcome> Engine::ocr_track(const Ocr &work, bool no_files, OcrRun &run) {
    const auto progress = [&](const std::string &message, double done) {
        log_text(LogLevel::Info, "[OCR] {} ({}%)", message, static_cast<int>(done * 100));
        send(EventProgress{"ocr", done});
    };

    // which file is read: the index of a DVD track (given itself or by its .sub), or a Blu-ray track
    const std::string name = py::path_name(work.input);
    const std::string ending = py::lower_ascii(std::filesystem::path(work.input).extension().string());
    std::string input = work.input;
    if (ending == ".sub") {
        input = py::path_with_suffix(work.input, ".idx");
        if (::access(input.c_str(), R_OK) != 0)
            return std::unexpected(Error{Msg::OcrTrackFailed, "[OCR] ERROR: IDX file not found: " + input});
    } else if (ending != ".idx" && ending != ".sup") {
        return std::unexpected(Error{Msg::OcrTrackFailed, "[OCR] Skipping " + name + ": Unsupported format."});
    }
    const std::string folder = std::filesystem::path(work.input).parent_path().string();
    const std::string logs_folder = !work.logs_folder.empty() ? work.logs_folder : folder.empty() ? "." : folder;
    const std::string engine_name = "paddleocr-vl-native";
    log_text(LogLevel::Info, "[OCR] Starting OCR on {}...", name);
    log_text(LogLevel::Info, "[OCR] Language: {}, Mode: Unified (SubtitleData)", work.language);
    progress("Starting OCR pipeline", 0.0);
    progress("Using OCR engine: " + engine_name, 0.02);
    progress("Parsing subtitle file", 0.05);
    const subtitles::ImageParse parsed =
        ending == ".sup" ? subtitles::parse_pgs(input) : subtitles::parse_vobsub(input);
    for (const std::string &warning : parsed.warnings) log_text(LogLevel::Detail, "[OCR] {}", warning);
    if (!parsed.success()) { // an error, or a track without a subtitle: the Python app words both this way
        std::string all;
        for (const std::string &error : parsed.errors) all += (all.empty() ? "" : "; ") + error;
        return std::unexpected(Error{Msg::OcrTrackFailed, "[OCR] ERROR: Failed to parse: " + all});
    }

    // when the run began, as the report's and the debug folder's names carry it
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    ::localtime_r(&seconds, &local);
    char stamp[32], iso[32];
    std::strftime(stamp, sizeof stamp, "%Y%m%d_%H%M%S", &local);
    std::strftime(iso, sizeof iso, "%Y-%m-%dT%H:%M:%S", &local);
    const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count() % 1000000;

    ocr::TrackJob job;
    job.input_path = input;
    job.output_path = py::path_with_suffix(
        work.input, ".ass"); // the name the report carries, as in the Python app: the track's, ending .ass
    job.language = work.language;
    job.engine_name = engine_name;
    const Folders folders = where();
    job.config_dir = folders.ocr;
    job.logs_dir = logs_folder;
    job.debug_dir = work.debug_folder.empty() ? logs_folder : work.debug_folder;
    job.fonts_dir = folders.fonts;
    job.timestamp = stamp;
    job.started = micros ? std::format("{}.{:06d}", iso, micros) : std::string(iso);
    job.fixups.cleanup_enabled = settings_.get_bool("ocr.cleanup_enabled");
    job.fixups.use_spell_checker = settings_.get_bool("ocr.spell_checker");
    job.fixups.low_confidence_threshold = settings_.get_number("ocr.low_confidence_threshold");
    job.keep = {settings_.get_bool("ocr.pgs_keep_bot_colors"), settings_.get_bool("ocr.pgs_keep_top_colors"),
                settings_.get_bool("ocr.pgs_keep_pos_colors")};
    job.font_size_ratio = settings_.get_number("ocr.font_size_ratio");
    job.font_name = work.font_name ? *work.font_name : settings_.get_text("ocr.font_name");
    // (for the style editor nothing is written: no report, no debug folder)
    job.generate_report = !no_files && settings_.get_bool("ocr.generate_report");
    job.debug_output = !no_files && settings_.get_bool("ocr.debug_output");
    job.save_object_crops = settings_.get_bool("ocr.pgs_save_object_crops");

    // the model: the GPU worker kept running for the track, or saved answers in its place
    std::map<int64_t, ocr::TrackAnswer> saved;
    std::optional<SharedBlock> frames_block, request_block;
    std::unique_ptr<GpuSession> session;
    double load_seconds = 0;
    if (!work.answers_in.empty()) {
        auto loaded = ocr::load_answers(work.answers_in);
        if (!loaded) return std::unexpected(loaded.error());
        saved = std::move(*loaded);
        job.replay = &saved;
        log_text(LogLevel::Info, "[OCR] Reading from saved answers ({}): the model is not started",
                 py::path_name(work.answers_in));
    } else {
        std::string model_dir = settings_.get_text("ocr.model_dir");
        if (model_dir.empty()) model_dir = folders.ocr_model;
        const std::string model = model_dir + "/model.safetensors", tokenizer = model_dir + "/tokenizer.json";
        if (::access(model.c_str(), R_OK) != 0 || ::access(tokenizer.c_str(), R_OK) != 0)
            return std::unexpected(
                Error{Msg::OcrModelMissing,
                      "[OCR] ERROR: the OCR model (model.safetensors, tokenizer.json) was not found in: " + model_dir});
        progress("Loading model: " + engine_name, 0.10);
        size_t largest = 0;
        for (const subtitles::ImageSubtitle &subtitle : parsed.subtitles)
            largest = std::max(largest, static_cast<size_t>(subtitle.width) * static_cast<size_t>(subtitle.height) * 4);
        auto frames = SharedBlock::create(largest, "vsg-ocr-frames");
        if (!frames) return std::unexpected(frames.error());
        frames_block.emplace(std::move(*frames));
        const std::string request = nlohmann::json{{"model", model},
                                                   {"tokenizer", tokenizer},
                                                   {"frames", frames_block->path()},
                                                   {"frames_bytes", largest},
                                                   {"memory_share", settings_.get_number("gpu.memory_share")}}
                                        .dump();
        auto block = SharedBlock::create(request.size(), "vsg-ocr-request");
        if (!block) return std::unexpected(block.error());
        std::memcpy(block->bytes().data(), request.data(), request.size());
        request_block.emplace(std::move(*block));
        std::string ready;
        auto started = GpuSession::start({"ocr-session", request_block->path()},
                                         static_cast<int>(settings_.get_int("gpu.device")), cancel_, &ready);
        if (!started) return std::unexpected(started.error());
        session = std::move(*started);
        const nlohmann::json first = nlohmann::json::parse(ready, nullptr, /*allow_exceptions=*/false);
        if (first.is_object()) load_seconds = first.value("load_seconds", 0.0);
        progress(std::format("Model loaded in {:.1f}s", load_seconds), 0.15);
    }
    const auto ask = [&](const subtitles::RgbaImage &image, const char *task) -> Result<std::string> {
        if (!session) return fail(Msg::OcrTrackFailed, "the model was not started");
        if (image.pixels.size() > frames_block->size())
            return fail(Msg::OcrTrackFailed, "a picture is larger than the block made for the track's pictures");
        std::memcpy(frames_block->bytes().data(), image.pixels.data(), image.pixels.size());
        const Result<std::string> reply =
            session->ask(nlohmann::json{{"width", image.width}, {"height", image.height}, {"task", task}}.dump());
        if (!reply) return std::unexpected(reply.error());
        const nlohmann::json answer = nlohmann::json::parse(*reply, nullptr, /*allow_exceptions=*/false);
        if (!answer.is_object() || !answer.contains("text") || !answer["text"].is_string())
            return fail(Msg::OcrTrackFailed, "the GPU worker's answer holds no text");
        return answer["text"].get<std::string>();
    };
    const ocr::Recogniser recogniser{[&](const subtitles::RgbaImage &image) { return ask(image, "spotting"); },
                                     [&](const subtitles::RgbaImage &image) { return ask(image, "ocr"); }};
    ocr::TrackCallbacks callbacks;
    callbacks.progress = progress;
    callbacks.note = [](const ocr::Note &note) {
        if (note.code != Msg::None)
            log_msg(note.code, note.level, "{}", note.text);
        else
            log_text(note.level, "{}", note.text);
    };
    callbacks.cancelled = [&]() { return cancel_.load(); };

    Result<ocr::TrackOutcome> outcome = ocr::run_track(parsed, job, recogniser, callbacks);
    if (session) {
        const Result<void> ended = session->finish();
        if (outcome && !ended) return std::unexpected(ended.error());
    }
    if (!outcome) {
        if (outcome.error().code == Msg::OcrCancelled || cancel_.load())
            return std::unexpected(Error{Msg::OcrCancelled, "stopped"});
        return std::unexpected(Error{outcome.error().code, "[OCR] ERROR: " + outcome.error().text});
    }
    if (outcome->track.events.empty())
        return std::unexpected(Error{Msg::OcrTrackFailed, "[OCR] ERROR: OCR returned no subtitle data"});

    run.input = input;
    run.format = py::lower_ascii(parsed.format);
    run.load_seconds = load_seconds;
    run.replayed = job.replay != nullptr;
    return std::move(*outcome);
}

void Engine::ocr_said(const ocr::TrackOutcome &outcome, double took) {
    log_text(LogLevel::Info, "[OCR] Successfully processed {} subtitles in {:.1f}s", outcome.subtitle_count, took);
    if (outcome.report_path.empty()) return;
    log_text(LogLevel::Info, "[OCR] Average confidence: {:.1f}%", py::round_digits(outcome.average_confidence, 2));
    if (outcome.total_fixes > 0) log_text(LogLevel::Info, "[OCR] Fixes applied: {} total", outcome.total_fixes);
    if (outcome.unknown_words > 0) log_text(LogLevel::Info, "[OCR] Unknown words: {} unique", outcome.unknown_words);
    log_text(LogLevel::Info, "[OCR] Report saved: {}", py::path_name(outcome.report_path));
}

Status Engine::ocr(const Ocr &work) {
    begin();
    const auto failed = [&](const Error &error) {
        log_error(error);
        return finish("ocr", Status::Failed);
    };
    const auto began = std::chrono::steady_clock::now();
    OcrRun run;
    Result<ocr::TrackOutcome> outcome = ocr_track(work, false, run);
    if (!outcome) {
        if (outcome.error().code == Msg::OcrCancelled) return finish("ocr", Status::Cancelled);
        return failed(outcome.error());
    }

    if (!work.output.empty())
        if (const auto written = subtitles::write_file(outcome->track, work.output); !written)
            return failed(written.error());
    if (!work.json_out.empty())
        if (const auto written = subtitles::save_json(outcome->track, work.json_out); !written)
            return failed(written.error());
    if (!work.answers_out.empty())
        if (const auto written = ocr::save_answers(outcome->answers, work.answers_out); !written)
            return failed(written.error());

    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    ocr_said(*outcome, took);

    EventOcr event;
    event.input = run.input;
    event.format = run.format;
    event.output = work.output;
    event.json_out = work.json_out;
    event.report_path = outcome->report_path;
    event.debug_dir = outcome->debug_dir;
    event.subtitles = outcome->subtitle_count;
    event.results = outcome->result_count;
    event.events = static_cast<int64_t>(outcome->track.events.size());
    event.sized_lines = outcome->sized_lines;
    event.verification = outcome->verification_counts;
    event.grouping = outcome->grouping_counts;
    event.average_confidence = outcome->average_confidence;
    event.total_fixes = outcome->total_fixes;
    event.unknown_words = outcome->unknown_words;
    event.seconds = took;
    event.model_load_seconds = run.load_seconds;
    event.replayed = run.replayed;
    send(event);
    return finish("ocr", Status::Ok);
}

mux::ExtractTools Engine::extract_tools() const {
    return {tool_path("mkvmerge", false), tool_path("mkvextract", false), tool_path("ffmpeg", true)};
}

Status Engine::tracks(const std::string &path) {
    begin();
    auto info = media::read_mkv_info(tool_path("mkvmerge", false), path, tool_log_options(), &cancel_);
    if (!info) {
        // a JSON problem was logged where it was found; anything else is said here
        if (info.error().code != Msg::MkvInfoInvalid) log_error(info.error());
        return finish("tracks", Status::Failed);
    }
    send(EventTracks{path, std::move(*info)});
    return finish("tracks", Status::Ok);
}

Status Engine::track_list(const std::string &path, const std::string &role) {
    begin();
    const media::TrackListTools tools{tool_path("mkvmerge", false), tool_path("ffprobe", true)};
    send(EventTrackList{media::list_tracks(role, path, tools, tool_log_options(), &cancel_)});
    return finish("track-list", Status::Ok);
}

Status Engine::jobs(const std::vector<std::string> &paths) {
    begin();
    Result<jobs::Found> found = jobs::discover_jobs(paths);
    if (!found) {
        log_error(found.error());
        return finish("jobs", Status::Failed);
    }
    for (const Error &note : found->left_out) log_line({LogLevel::Warning, note.code, {}, note.text, false});
    jobs::sort_for_queue(found->jobs);
    send(EventJobs{found->batch, std::move(found->folder), std::move(found->jobs)});
    return finish("jobs", Status::Ok);
}

Status Engine::extract(const std::string &path, const std::string &out_dir, const std::string &role,
                       const std::optional<std::vector<int64_t>> &track_ids) {
    begin();
    auto extracted = mux::extract_tracks(path, out_dir, extract_tools(), role, track_ids, tool_log_options(), &cancel_);
    if (!extracted) {
        log_error(extracted.error());
        return finish("extract", Status::Failed);
    }
    send(EventExtracted{std::move(*extracted)});
    return finish("extract", Status::Ok);
}

Status Engine::attachments(const std::string &path, const std::string &out_dir, const std::string &role) {
    begin();
    auto files = mux::extract_attachments(path, out_dir, extract_tools(), role, tool_log_options(), &cancel_);
    if (!files) {
        log_error(files.error());
        return finish("attachments", Status::Failed);
    }
    send(EventAttachments{std::move(*files)});
    return finish("attachments", Status::Ok);
}

Engine::VideoMatch Engine::match_videos(const VideoVerify &work) {
    const int64_t batch_size = settings_.get_int("video_verified.batch_size");
    const int64_t hash_size = settings_.get_int("video_verified.hash_size");

    // One backend's whole pass over the two videos: the worker is started
    // when the matcher asks for the backend to be made ready, answers every
    // batch of every window, and is gone when the pass is over (which frees
    // the card), as the Python app's subprocess is.
    const auto run_pass = [&](const std::string &backend_name) -> analysis::FrameMatchResult {
        analysis::MatchInputs inputs;
        inputs.source_video = work.source;
        inputs.target_video = work.target;
        inputs.total_delay_ms = work.total_delay_ms;
        inputs.global_shift_ms = work.global_shift_ms;
        inputs.settings.video_verified_window_seconds = settings_.get_int("video_verified.window_seconds");
        inputs.settings.video_verified_slide_range_seconds = settings_.get_int("video_verified.slide_range_seconds");
        inputs.settings.video_verified_num_positions = settings_.get_int("video_verified.num_positions");
        inputs.settings.video_verified_batch_size = batch_size;
        inputs.debug_folder = work.report_folder;
        inputs.source_key = work.source_key;
        inputs.on_note = [](const analysis::Note &note) { log_line({note.level, note.code, {}, note.text, false}); };

        // the two videos, kept open for the pass
        std::optional<media::FrameReader> readers[2];
        const auto open = [&]() -> Result<analysis::MatchClips> {
            analysis::MatchClips clips;
            for (const int which : {0, 1}) {
                const std::string &video = which == 0 ? work.source : work.target;
                const auto index_file = media::frame_index_path(video, work.index_folder);
                if (!index_file) return std::unexpected(index_file.error());
                auto reader = media::FrameReader::open(video, *index_file, &cancel_);
                if (!reader) return std::unexpected(reader.error());
                readers[which].emplace(std::move(*reader));
                const media::FrameReader &opened = *readers[which];
                analysis::MatchClip &clip = which == 0 ? clips.source : clips.target;
                clip.frames = opened.frames();
                clip.fps = opened.fps();
                clip.width = opened.width();
                clip.height = opened.height();
                clip.start_pts_s = opened.frames() > 0 ? opened.time_s(0) : 0.0;
                clip.time_s = [&opened](int64_t n) -> std::optional<double> {
                    if (n < 0 || n >= opened.frames()) return std::nullopt;
                    return opened.time_s(n);
                };
            }
            return clips;
        };

        analysis::MatchBackend backend;
        backend.name = backend_name;
        backend.display_name = backend_name == "sscd_mixup" ? "SSCD disc_mixup" : "pHash (GPU)";
        const int64_t dim = backend_name == "sscd_mixup" ? 512 : hash_size * hash_size;
        std::optional<SharedBlock> frames_block, output_block, request_block;
        std::unique_ptr<GpuSession> session;

        backend.load = [&]() -> Result<void> {
            nlohmann::json request = {{"backend", backend_name},
                                      {"hash_size", hash_size},
                                      {"memory_share", settings_.get_number("gpu.memory_share")}};
            if (backend_name == "sscd_mixup") {
                std::string folder = settings_.get_text("video_verified.model_dir");
                if (folder.empty()) folder = where().frame_models;
                const std::string model = folder + "/sscd_disc_mixup.torchscript.pt";
                if (::access(model.c_str(), R_OK) != 0)
                    return fail(Msg::FrameMatchModelMissing,
                                std::format("SSCD disc_mixup weights not found at: {}", model));
                request["model"] = model;
            }
            // a batch of pictures of the larger of the two videos, and its descriptors
            size_t picture = 0;
            for (const auto &reader : readers)
                picture = std::max(picture, static_cast<size_t>(3) * static_cast<size_t>(reader->width()) *
                                                static_cast<size_t>(reader->height()));
            auto frames = SharedBlock::create(picture * static_cast<size_t>(batch_size), "vsg-describe-frames");
            if (!frames) return std::unexpected(frames.error());
            auto output =
                SharedBlock::create(static_cast<size_t>(batch_size * dim) * sizeof(float), "vsg-describe-output");
            if (!output) return std::unexpected(output.error());
            frames_block.emplace(std::move(*frames));
            output_block.emplace(std::move(*output));
            request["frames"] = frames_block->path();
            request["output"] = output_block->path();
            const std::string text = request.dump();
            auto block = SharedBlock::create(text.size(), "vsg-describe-request");
            if (!block) return std::unexpected(block.error());
            std::memcpy(block->bytes().data(), text.data(), text.size());
            request_block.emplace(std::move(*block));
            auto started = GpuSession::start({"describe-session", request_block->path()},
                                             static_cast<int>(settings_.get_int("gpu.device")), cancel_);
            if (!started) return std::unexpected(started.error());
            session = std::move(*started);
            return {};
        };

        // A window's frames, put through in batches as the Python backends
        // form them: batch_size at a time in order, the rest at the end. (An
        // SSCD descriptor's last bits depend on its picture's place in its
        // batch, so the grouping is part of the answer.)
        backend.describe = [&](bool target, std::span<const int64_t> frames) -> Result<analysis::FrameDescriptors> {
            media::FrameReader &reader = *readers[target ? 1 : 0];
            const size_t picture =
                static_cast<size_t>(3) * static_cast<size_t>(reader.width()) * static_cast<size_t>(reader.height());
            analysis::FrameDescriptors out;
            out.dim = dim;
            out.values.reserve(frames.size() * static_cast<size_t>(dim));
            media::RgbFrame rgb;
            int64_t held = 0;
            for (size_t i = 0; i < frames.size(); i++) {
                if (cancel_) return fail(Msg::GpuWorkerFailed, "cancelled");
                const auto read = reader.read_rgb(frames[i], rgb);
                if (!read) return std::unexpected(read.error());
                std::memcpy(frames_block->bytes().data() + static_cast<size_t>(held) * picture, rgb.planes.data(),
                            picture);
                held++;
                if (held == batch_size || i + 1 == frames.size()) {
                    const auto reply = session->ask(
                        nlohmann::json{{"count", held}, {"width", reader.width()}, {"height", reader.height()}}.dump());
                    if (!reply) return std::unexpected(reply.error());
                    const auto *rows = reinterpret_cast<const float *>(output_block->bytes().data());
                    out.values.insert(out.values.end(), rows, rows + held * dim);
                    held = 0;
                }
            }
            return out;
        };
        backend.cleanup = [&] {
            if (!session) return;
            if (const auto ended = session->finish(); !ended && !cancel_) log_error(ended.error());
            session.reset();
        };

        analysis::FrameMatchResult match = analysis::match_frames(inputs, backend, open);
        backend.cleanup(); // (a pass that fell back before its places never reached the matcher's own call)
        return match;
    };

    const std::string primary_name = settings_.get_text("video_verified.backend");
    const std::string cross_name = settings_.get_text("video_verified.cross_check_backend");
    VideoMatch found;
    found.match = run_pass(primary_name);
    if (cancel_) return found;

    std::vector<analysis::Note> notes;
    const auto tell = [&notes] {
        for (const analysis::Note &note : notes) log_line({note.level, note.code, {}, note.text, false});
        notes.clear();
    };
    const bool second = analysis::wants_cross_check(found.match, primary_name, cross_name, notes);
    tell();
    if (second) {
        found.cross_match = run_pass(cross_name);
        if (cancel_) return found;
        found.cross_check =
            analysis::cross_check(found.match, *found.cross_match, primary_name, cross_name,
                                  settings_.get_int("video_verified.cross_check_tolerance_frames"), notes);
        tell();
    }
    return found;
}

Status Engine::video_verify(const VideoVerify &work) {
    begin();
    VideoMatch found = match_videos(work);
    if (cancel_) return finish("video-verify", Status::Cancelled);
    EventFrameMatch event;
    event.source = work.source;
    event.target = work.target;
    event.total_delay_ms = work.total_delay_ms;
    event.global_shift_ms = work.global_shift_ms;
    event.match = std::move(found.match);
    event.cross_match = std::move(found.cross_match);
    event.cross_check = std::move(found.cross_check);
    const bool matched = event.match.matched();
    send(event);
    return finish("video-verify", matched ? Status::Ok : Status::Failed);
}

Status Engine::tool_run(const std::vector<std::string> &argv) {
    begin();
    auto output = media::run_tool(argv, tool_log_options(), &cancel_);
    if (!output) return finish("tool-run", Status::Failed);
    send(EventToolOutput{std::move(*output)});
    return finish("tool-run", Status::Ok);
}

Status Engine::gpu_info() {
    begin();
    GpuWorkerCallbacks callbacks;
    callbacks.on_progress = [this](double done) { send(EventProgress{"gpu-info", done}); };
    callbacks.on_result = [this](const std::string &text) {
        nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
        EventGpu e;
        e.torch_version = j.value("torch_version", "");
        e.available = j.value("available", false);
        e.device_count = j.value("device_count", 0);
        e.visible_devices = j.value("visible_devices", "");
        e.self_check_error = j.value("self_check_error", 0.0);
        send(e);
    };
    auto r = run_gpu_worker({"info"}, static_cast<int>(settings_.get_int("gpu.device")), cancel_, callbacks);
    if (!r) {
        log_error(r.error());
        return finish("gpu-info", Status::Failed);
    }
    return finish("gpu-info", Status::Ok);
}

} // namespace vsg
