#include "base/settings.h"

#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

#include <tomlc17.h>

#include "base/log.h"

namespace vsg {

namespace {

// The settings the program has. Order here is the order in the file.
const std::vector<SettingDef> &table() {
    static const std::vector<SettingDef> defs = {
        {"log", "level", SettingKind::Choice, "info", 0, 0, {"info", "detail"},
         "Lines shown on the terminal and in the GUI's log: info, or detail for every line.\n"
         "The debug log of a job always holds every line.",
         false},
        {"log", "compact", SettingKind::Bool, "true", 0, 0, {},
         "Keep a tool's output out of the log: only its progress (thinned out, see progress_step)\n"
         "and, when it fails, its last lines. Off: every line a tool prints is logged.",
         false},
        {"log", "tail_lines", SettingKind::Int, "0", 0, 100000, {},
         "In compact mode, also log this many of a tool's last lines when it succeeds. 0: none.", false},
        {"log", "error_tail", SettingKind::Int, "20", 0, 100000, {},
         "In compact mode, log this many of a tool's last lines when it fails.", false},
        {"log", "progress_step", SettingKind::Int, "20", 1, 100, {},
         "In compact mode, log a tool's progress every this many percent.", false},
        {"tools", "mkvmerge", SettingKind::Text, "", 0, 0, {},
         "Path of the mkvmerge program. Empty: the one found on PATH.", false},
        {"tools", "mkvextract", SettingKind::Text, "", 0, 0, {},
         "Path of the mkvextract program. Empty: the one found on PATH.", false},
        {"tools", "mkvpropedit", SettingKind::Text, "", 0, 0, {},
         "Path of the mkvpropedit program. Empty: the one found on PATH.", false},
        {"tools", "ffmpeg", SettingKind::Text, "", 0, 0, {},
         "Path of the ffmpeg program. Empty: ours, next to the app; failing that, the one found on PATH.", false},
        {"tools", "ffprobe", SettingKind::Text, "", 0, 0, {},
         "Path of the ffprobe program. Empty: ours, next to the app; failing that, the one found on PATH.", false},
        {"mux", "apply_dialog_norm_gain", SettingKind::Bool, "false", 0, 0, {},
         "Have mkvmerge remove the dialog normalization gain of AC-3 and E-AC-3 tracks\n"
         "(not applied to a track the app already handled, or to E-AC-3 Atmos).",
         false},
        {"mux", "disable_track_statistics_tags", SettingKind::Bool, "false", 0, 0, {},
         "Do not let mkvmerge write track statistics tags.", false},
        {"mux", "disable_header_compression", SettingKind::Bool, "true", 0, 0, {},
         "Turn off mkvmerge's header compression for every track (players handle it badly).", false},
        {"gpu", "device", SettingKind::Int, "0", 0, 15, {},
         "The GPU the worker uses (it becomes HIP_VISIBLE_DEVICES unless that is already set).\n"
         "On a machine with a discrete card and an integrated one, 0 is the discrete card.",
         false},
        {"gui", "window_width", SettingKind::Int, "1100", 400, 16000, {}, "The main window's width.", true},
        {"gui", "window_height", SettingKind::Int, "700", 300, 16000, {}, "The main window's height.", true},
    };
    return defs;
}

std::string full_name(const SettingDef &d) { return std::string(d.group) + "." + std::string(d.key); }

int find(std::string_view name) {
    const auto &defs = table();
    for (size_t i = 0; i < defs.size(); i++)
        if (full_name(defs[i]) == name) return static_cast<int>(i);
    return -1;
}

std::string_view kind_name(SettingKind kind) {
    switch (kind) {
    case SettingKind::Bool: return "true or false";
    case SettingKind::Int: return "a whole number";
    case SettingKind::Choice: return "one of the choices";
    case SettingKind::Text: return "text";
    }
    return "";
}

// The value as the program keeps it, or why it is not valid.
Result<std::string> checked(const SettingDef &d, std::string_view raw) {
    switch (d.kind) {
    case SettingKind::Bool:
        if (raw == "true" || raw == "false") return std::string(raw);
        return fail(Msg::SettingBadValue, std::format("{}: '{}' is not true or false", full_name(d), raw));
    case SettingKind::Int: {
        int64_t v = 0;
        auto [end, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), v);
        if (ec != std::errc() || end != raw.data() + raw.size())
            return fail(Msg::SettingBadValue, std::format("{}: '{}' is not a whole number", full_name(d), raw));
        if (v < d.min || v > d.max)
            return fail(Msg::SettingBadValue,
                        std::format("{}: {} is outside {} to {}", full_name(d), v, d.min, d.max));
        return std::to_string(v);
    }
    case SettingKind::Choice:
        for (std::string_view c : d.choices)
            if (c == raw) return std::string(raw);
        return fail(Msg::SettingBadValue, std::format("{}: '{}' is not one of its choices", full_name(d), raw));
    case SettingKind::Text: return std::string(raw);
    }
    return std::string(raw);
}

std::string toml_string(std::string_view s) {
    std::string out = "\"";
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\t': out += "\\t"; break;
        case '\r': out += "\\r"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20)
                out += std::format("\\u{:04x}", static_cast<unsigned>(static_cast<unsigned char>(c)));
            else
                out += c;
        }
    }
    return out + "\"";
}

std::string toml_value(const SettingDef &d, const std::string &value) {
    return (d.kind == SettingKind::Bool || d.kind == SettingKind::Int) ? value : toml_string(value);
}

// A TOML value of the file as the text checked() takes; false when its type
// is not the setting's.
bool as_text(const SettingDef &d, const toml_datum_t &v, std::string &out) {
    switch (d.kind) {
    case SettingKind::Bool:
        if (v.type != TOML_BOOLEAN) return false;
        out = v.u.boolean ? "true" : "false";
        return true;
    case SettingKind::Int:
        if (v.type != TOML_INT64) return false;
        out = std::to_string(v.u.int64);
        return true;
    case SettingKind::Choice:
    case SettingKind::Text:
        if (v.type != TOML_STRING) return false;
        out.assign(v.u.str.ptr, static_cast<size_t>(v.u.str.len));
        return true;
    }
    return false;
}

Result<std::string> read_file(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return fail(Msg::SettingsFileUnreadable, std::format("cannot read {}: {}", path, std::strerror(errno)));
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

Result<void> write_text(const std::string &path, const std::string &text) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
    f.flush();
    if (!f) return fail(Msg::SettingsFileWriteFailed, std::format("cannot write {}: {}", path, std::strerror(errno)));
    return {};
}

} // namespace

Settings::Settings() {
    for (const SettingDef &d : table()) values_.emplace_back(d.def);
}

std::span<const SettingDef> Settings::defs() { return table(); }

std::string Settings::render() const {
    std::string out = "# vsg settings. This file is written by the program: it adds new settings at\n"
                      "# their default and removes settings it no longer has. A value you set is kept.\n"
                      "# The previous version of this file is kept beside it as .bak.\n";
    std::string_view group;
    const auto &defs = table();
    for (size_t i = 0; i < defs.size(); i++) {
        const SettingDef &d = defs[i];
        if (d.group != group) {
            group = d.group;
            out += std::format("\n[{}]\n", group);
        }
        out += '\n';
        size_t start = 0;
        while (start <= d.help.size()) {
            size_t end = d.help.find('\n', start);
            if (end == std::string_view::npos) end = d.help.size();
            out += std::format("# {}\n", d.help.substr(start, end - start));
            start = end + 1;
        }
        if (d.kind == SettingKind::Choice) {
            out += "# choices:";
            for (std::string_view c : d.choices) out += std::format(" {}", c);
            out += '\n';
        }
        if (d.kind == SettingKind::Int) out += std::format("# range: {} to {}\n", d.min, d.max);
        out += std::format("# default: {}\n", toml_value(d, std::string(d.def)));
        out += std::format("{} = {}\n", d.key, toml_value(d, values_[i]));
    }
    return out;
}

Result<void> Settings::write_file() const {
    std::string text = render();
    auto old = read_file(path_);
    if (old && *old == text) return {};
    if (old) {
        // Keep the file being replaced: a value the program removed or
        // corrected is still there to look up.
        if (auto r = write_text(path_ + ".bak", *old); !r) return r;
    }
    std::string fresh = path_ + ".new";
    if (auto r = write_text(fresh, text); !r) return r;
    if (std::rename(fresh.c_str(), path_.c_str()) != 0)
        return fail(Msg::SettingsFileWriteFailed,
                    std::format("cannot replace {}: {}", path_, std::strerror(errno)));
    log_msg(Msg::SettingsFileWritten, LogLevel::Detail, "Settings file written: {}", path_);
    return {};
}

Result<void> Settings::load(const std::string &path) {
    path_ = path;
    const auto &defs = table();
    for (size_t i = 0; i < defs.size(); i++) values_[i] = std::string(defs[i].def);

    std::ifstream probe(path);
    if (!probe) return write_file(); // first run: the file with every default

    toml_result_t parsed = toml_parse_file_ex(path.c_str());
    if (!parsed.ok) {
        std::string why = parsed.errmsg;
        toml_free(parsed);
        return fail(Msg::SettingsFileInvalid,
                    std::format("Settings file {} is not valid and was left as it is: {}", path, why));
    }

    std::vector<bool> seen(defs.size(), false);
    const toml_datum_t &top = parsed.toptab;
    for (int32_t g = 0; g < top.u.tab.size; g++) {
        std::string group(top.u.tab.key[g], static_cast<size_t>(top.u.tab.len[g]));
        const toml_datum_t &table_value = top.u.tab.value[g];
        if (table_value.type != TOML_TABLE) {
            log_msg(Msg::SettingRemoved, LogLevel::Warning, "Settings file: {} is no setting: removed", group);
            continue;
        }
        for (int32_t k = 0; k < table_value.u.tab.size; k++) {
            std::string name =
                group + "." + std::string(table_value.u.tab.key[k], static_cast<size_t>(table_value.u.tab.len[k]));
            int index = find(name);
            if (index < 0) {
                log_msg(Msg::SettingRemoved, LogLevel::Warning, "Settings file: {} is no setting: removed", name);
                continue;
            }
            size_t i = static_cast<size_t>(index);
            seen[i] = true;
            std::string raw;
            if (!as_text(defs[i], table_value.u.tab.value[k], raw)) {
                log_msg(Msg::SettingBadValue, LogLevel::Error,
                        "Settings file: {} must be {}: the default ({}) is used", name, kind_name(defs[i].kind),
                        defs[i].def);
                continue;
            }
            auto value = checked(defs[i], raw);
            if (!value) {
                log_msg(Msg::SettingBadValue, LogLevel::Error, "Settings file: {}: the default ({}) is used",
                        value.error().text, defs[i].def);
                continue;
            }
            values_[i] = *value;
        }
    }
    toml_free(parsed);

    for (size_t i = 0; i < defs.size(); i++)
        if (!seen[i])
            log_msg(Msg::SettingAdded, LogLevel::Info, "Settings file: {} added at its default ({})",
                    full_name(defs[i]), defs[i].def);
    return write_file();
}

Result<void> Settings::set(std::string_view assignment) {
    size_t eq = assignment.find('=');
    if (eq == std::string_view::npos)
        return fail(Msg::SettingUnknown, std::format("'{}' is not group.key=value", assignment));
    std::string_view name = assignment.substr(0, eq);
    int index = find(name);
    if (index < 0) return fail(Msg::SettingUnknown, std::format("{} is no setting", name));
    size_t i = static_cast<size_t>(index);
    auto value = checked(table()[i], assignment.substr(eq + 1));
    if (!value) return std::unexpected(value.error());
    values_[i] = *value;
    return {};
}

Result<void> Settings::store(std::string_view name, std::string_view value) {
    if (auto r = set(std::string(name) + "=" + std::string(value)); !r) return r;
    return path_.empty() ? Result<void>{} : write_file();
}

namespace {
size_t must_find(std::string_view name, SettingKind kind) {
    int index = find(name);
    if (index < 0 || table()[static_cast<size_t>(index)].kind != kind) {
        std::fprintf(stderr, "settings: no %.*s of the kind asked for\n", static_cast<int>(name.size()), name.data());
        std::abort();
    }
    return static_cast<size_t>(index);
}
} // namespace

int64_t Settings::get_int(std::string_view name) const {
    return std::stoll(values_[must_find(name, SettingKind::Int)]);
}

bool Settings::get_bool(std::string_view name) const { return values_[must_find(name, SettingKind::Bool)] == "true"; }

const std::string &Settings::get_text(std::string_view name) const {
    int index = find(name);
    if (index < 0) {
        std::fprintf(stderr, "settings: no %.*s\n", static_cast<int>(name.size()), name.data());
        std::abort();
    }
    return values_[static_cast<size_t>(index)];
}

} // namespace vsg
