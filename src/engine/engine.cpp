#include "engine/engine.h"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

#include <json.hpp>

#include "base/crash.h"
#include "base/log.h"
#include "base/process.h"
#include "analysis/decode.h"
#include "engine/gpu_worker.h"
#include "media/hash.h"
#include "media/probe.h"
#include "media/mkv_info.h"
#include "media/run_tool.h"
#include "media/tools.h"
#include "mux/extract.h"
#include "mux/options.h"
#include "mux/plan_json.h"

namespace vsg {

namespace {

std::string kind_text(SettingKind kind) {
    switch (kind) {
    case SettingKind::Bool: return "bool";
    case SettingKind::Int: return "int";
    case SettingKind::Choice: return "choice";
    case SettingKind::Text: return "text";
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

Engine::~Engine() { log_set_sink({}); }

void Engine::send(const Event &event) const {
    if (sink_) sink_(event);
}

Status Engine::finish(const std::string &command, Status status) {
    if (cancel_.load()) status = Status::Cancelled;
    send(EventResult{command, status});
    return status;
}

void Engine::cancel() { cancel_.store(true); }

// A command starts with no cancel pending: a cancel is for the command running when it was asked.
void Engine::begin() { cancel_.store(false); }

Status Engine::init(const EngineOptions &options) {
    show_detail_ = options.verbose;
    std::string path = options.config_path.empty() ? program_dir() + "/vsg.toml" : options.config_path;

    // The app log lives beside the settings file, so a test or a second
    // install with its own settings file gets its own log.
    std::error_code ec;
    std::filesystem::path log_dir = std::filesystem::absolute(path, ec).parent_path() / "logs";
    std::filesystem::create_directories(log_dir, ec);
    if (auto r = log_open_app_file((log_dir / "vsg.log").string()); !r) log_error(r.error());
    install_crash_handler();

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
    return Status::Ok;
}

Status Engine::store_setting(const std::string &name, const std::string &value) {
    if (auto r = settings_.store(name, value); !r) {
        log_error(r.error());
        return Status::Failed;
    }
    return Status::Ok;
}

Status Engine::settings() {
    begin();
    auto defs = Settings::defs();
    for (size_t i = 0; i < defs.size(); i++) {
        const SettingDef &d = defs[i];
        if (d.kept) continue;
        EventSetting e;
        e.name = std::string(d.group) + "." + std::string(d.key);
        e.kind = kind_text(d.kind);
        e.value = settings_.value(i);
        e.default_value = std::string(d.def);
        for (std::string_view c : d.choices) e.choices.emplace_back(c);
        e.help = std::string(d.help);
        e.changed = e.value != e.default_value;
        send(e);
    }
    return finish("settings", Status::Ok);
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
        log_msg(Msg::AudioValueInvalid, LogLevel::Error, "not a delay and a sample rate: {} ms at {} Hz", delay_ms, rate);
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
        log_msg(Msg::AudioFamilyUnknown, LogLevel::Error, "no such codec family: {} (ac3, truehd, dts, aac, mpa)", family_name);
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
                "no such kind of audio cut: {} (ac3, truehd, dts, aac, mpa, pcm, opus, or a codec id like A_EAC3)", kind_text);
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

Status Engine::audio_finish(const std::string &src, double delay_ms, const std::string &out, std::optional<Ns> video_end) {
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
    const std::vector<std::string> problems = event.result.check ? event.result.check->problems : std::vector<std::string>{"FLAC encode failed"};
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
    auto decoded = analysis::decode_audio(path, stream_index, analysis::kDefaultSampleRate, false, tool_path("ffmpeg", true), &cancel_);
    if (!decoded) {
        log_error(decoded.error());
        return finish("decode", Status::Failed);
    }
    for (analysis::Note &note : decoded->log) log_line({note.level, note.code, {}, std::move(note.text), false});
    media::Sha256 sum;
    sum.update({reinterpret_cast<const uint8_t *>(decoded->samples.data()), decoded->samples.size() * sizeof(float)});
    send(EventDecoded{path, stream_index, analysis::kDefaultSampleRate, Samples(static_cast<int64_t>(decoded->samples.size())),
                      sum.hex()});
    return finish("decode", Status::Ok);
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
