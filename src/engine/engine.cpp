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
#include "engine/gpu_worker.h"
#include "media/probe.h"
#include "media/tools.h"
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
        const char *setting; // nullptr: ours, shipped next to the app
    };
    static const Wanted wanted[] = {{"mkvmerge", "tools.mkvmerge"},
                                    {"mkvextract", "tools.mkvextract"},
                                    {"mkvpropedit", "tools.mkvpropedit"},
                                    {"ffmpeg", nullptr},
                                    {"ffprobe", nullptr}};
    bool all = true;
    for (const Wanted &w : wanted) {
        if (cancel_.load()) break;
        media::ToolInfo tool =
            media::find_tool(w.name, w.setting ? settings_.get_text(w.setting) : std::string(), w.setting == nullptr);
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
