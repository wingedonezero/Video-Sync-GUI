// vsg: the command line. A front end of the engine and nothing more: it turns
// arguments into one engine call and renders the engine's events, as text for
// a person or with --json as one JSON record per event for tests and scripts.

#include <cstdio>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include <json.hpp>

#include "engine/engine.h"
#include "engine/text.h"

namespace {

using vsg::Event;
using nlohmann::json;

const char *const kUsage = R"(usage: vsg [options] <command> [arguments]

commands:
  version              the program's version
  settings             every setting and its value in effect
  tools                the external programs the app runs: where, which version
  probe <file>         a media file's container and streams
  gpu-info             start the GPU worker and report what it finds
  mux-options <plan>   mkvmerge's arguments for a merge plan (a JSON file)

options:
  --json               one JSON record per event instead of text
  --config <file>      the settings file (default: vsg.toml next to the program)
  --set group.key=value
                       a setting for this run only; may be given more than once
  -v, --verbose        detail lines too
  -h, --help           this text
)";

json to_json(const vsg::EventLog &e) {
    return {{"event", "log"},
            {"level", vsg::level_name(e.line.level)},
            {"code", vsg::number(e.line.code)},
            {"source", e.line.source},
            {"text", e.line.text},
            {"heading", e.line.heading}};
}

json to_json(const vsg::EventProgress &e) { return {{"event", "progress"}, {"task", e.task}, {"done", e.done}}; }

json to_json(const vsg::EventSetting &e) {
    return {{"event", "setting"}, {"name", e.name},       {"kind", e.kind},       {"value", e.value},
            {"default", e.default_value}, {"choices", e.choices}, {"help", e.help}, {"changed", e.changed}};
}

json to_json(const vsg::EventTool &e) {
    return {{"event", "tool"},       {"name", e.tool.name},   {"path", e.tool.path},
            {"version", e.tool.version}, {"found", e.tool.found}, {"bundled", e.tool.bundled}};
}

json to_json(const vsg::EventFile &e) {
    json streams = json::array();
    for (const vsg::media::StreamInfo &s : e.file.streams) {
        json j = {{"index", s.index},       {"kind", vsg::media::kind_name(s.kind)},
                  {"codec", s.codec},       {"language", s.language},
                  {"title", s.title},       {"default", s.is_default},
                  {"forced", s.forced}};
        if (s.kind == vsg::media::StreamKind::Video) {
            j["width"] = s.width;
            j["height"] = s.height;
            // An exact fraction, never a decimal.
            j["frame_rate"] = {{"num", s.frame_rate.num()}, {"den", s.frame_rate.den()}};
        }
        if (s.kind == vsg::media::StreamKind::Audio) {
            j["channels"] = s.channels;
            j["sample_rate"] = s.sample_rate;
        }
        streams.push_back(std::move(j));
    }
    json out = {{"event", "file"}, {"path", e.file.path}, {"format", e.file.format}, {"streams", std::move(streams)}};
    out["duration_ns"] = e.file.duration ? json(e.file.duration->value) : json(nullptr);
    return out;
}

json to_json(const vsg::EventGpu &e) {
    return {{"event", "gpu"},
            {"torch_version", e.torch_version},
            {"available", e.available},
            {"device_count", e.device_count},
            {"visible_devices", e.visible_devices},
            {"self_check_error", e.self_check_error}};
}

json to_json(const vsg::EventMuxOptions &e) {
    json delays = json::array();
    for (const vsg::mux::TrackDelay &d : e.options.track_delays) {
        json j = {{"index", d.index},
                  {"source", d.source},
                  {"type", vsg::mux::track_type_name(d.type)},
                  {"track_id", d.track_id},
                  {"delay_ms", d.delay.value},
                  {"reason", d.reason},
                  {"stepping_adjusted", d.stepping_adjusted},
                  {"frame_adjusted", d.frame_adjusted}};
        j["raw_delay_available_ms"] = d.raw_delay_available_ms ? json(*d.raw_delay_available_ms) : json(nullptr);
        j["sync_key"] = d.sync_key ? json(*d.sync_key) : json(nullptr);
        delays.push_back(std::move(j));
    }
    return {{"event", "mux_options"},
            {"tokens", e.options.tokens},
            {"options_file", e.options_file},
            {"track_delays", std::move(delays)}};
}

json to_json(const vsg::EventResult &e) {
    return {{"event", "result"}, {"command", e.command}, {"status", vsg::status_name(e.status)}};
}

void print_event(const Event &event, bool as_json) {
    if (as_json) {
        std::cout << std::visit([](const auto &e) { return to_json(e); }, event).dump() << '\n' << std::flush;
        return;
    }
    std::string text = vsg::event_text(event);
    if (text.empty()) return;
    // Log lines go to standard error, what was asked for to standard output.
    (std::holds_alternative<vsg::EventLog>(event) ? std::cerr : std::cout) << text << '\n' << std::flush;
}

int usage_error(const std::string &what) {
    std::cerr << "vsg: " << what << "\n\n" << kUsage;
    return 2;
}

} // namespace

int main(int argc, char **argv) {
    vsg::EngineOptions options;
    bool as_json = false;
    std::vector<std::string> words;

    for (int i = 1; i < argc; i++) {
        std::string_view arg = argv[i];
        auto value = [&](const char *name) -> const char * {
            if (i + 1 >= argc) {
                std::cerr << "vsg: " << name << " needs a value\n";
                return nullptr;
            }
            return argv[++i];
        };
        if (arg == "--json") {
            as_json = true;
        } else if (arg == "-v" || arg == "--verbose") {
            options.verbose = true;
        } else if (arg == "-h" || arg == "--help") {
            std::cout << kUsage;
            return 0;
        } else if (arg == "--config") {
            const char *v = value("--config");
            if (!v) return 2;
            options.config_path = v;
        } else if (arg == "--set") {
            const char *v = value("--set");
            if (!v) return 2;
            options.sets.emplace_back(v);
        } else if (arg.starts_with("-") && arg.size() > 1) {
            return usage_error("unknown option " + std::string(arg));
        } else {
            words.emplace_back(arg);
        }
    }
    if (words.empty()) return usage_error("no command given");
    const std::string &command = words[0];

    if (command == "version") {
        if (as_json)
            std::cout << json{{"event", "version"}, {"version", VSG_VERSION}}.dump() << '\n';
        else
            std::cout << "vsg " << VSG_VERSION << '\n';
        return 0;
    }

    auto wants = [&](size_t count) { return words.size() == count + 1; };
    const bool takes_file = command == "probe" || command == "mux-options";
    const bool known = takes_file || command == "settings" || command == "tools" || command == "gpu-info";
    if (!known) return usage_error("unknown command " + command);
    if (takes_file ? !wants(1) : !wants(0))
        return usage_error(takes_file ? command + " takes one file" : command + " takes no arguments");

    vsg::Engine engine([&](const Event &event) { print_event(event, as_json); });
    if (engine.init(options) != vsg::Status::Ok) return 1;

    vsg::Status status = vsg::Status::Failed;
    if (command == "settings") status = engine.settings();
    if (command == "tools") status = engine.tools();
    if (command == "probe") status = engine.probe(words[1]);
    if (command == "gpu-info") status = engine.gpu_info();
    if (command == "mux-options") status = engine.mux_options(words[1]);
    return status == vsg::Status::Ok ? 0 : 1;
}
