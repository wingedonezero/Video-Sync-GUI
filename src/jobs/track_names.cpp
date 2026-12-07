#include "jobs/track_names.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

#include <json.hpp>

#include "base/pyjson.h"
#include "base/pytext.h"

namespace vsg::jobs {

namespace fs = std::filesystem;

std::string track_names_file(const std::string &config_dir, bool audio) {
    return (fs::path(config_dir) / (audio ? "audio_track_names.json" : "track_names.json")).string();
}

Result<std::vector<std::string>> load_track_names(const std::string &file) {
    std::error_code ec;
    if (!fs::exists(file, ec)) return std::vector<std::string>();
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    if (!in)
        return fail(Msg::TrackNamesUnreadable,
                    std::format("Could not load saved track names: {} cannot be read", file));
    const nlohmann::json root = nlohmann::json::parse(text.str(), nullptr, false);
    if (root.is_discarded() || !root.is_object())
        return fail(Msg::TrackNamesUnreadable,
                    std::format("Could not load saved track names: {} is not a list of names", file));
    std::vector<std::string> names;
    const auto held = root.find("names");
    if (held == root.end()) return names;
    if (!held->is_array())
        return fail(Msg::TrackNamesUnreadable,
                    std::format("Could not load saved track names: {} is not a list of names", file));
    // what is no text, or nothing but space, is not a name
    for (const nlohmann::json &one : *held)
        if (one.is_string() && !py::strip(one.get_ref<const std::string &>()).empty())
            names.push_back(one.get<std::string>());
    return names;
}

std::string track_names_text(const std::vector<std::string> &names) {
    py::JsonWriter w(false);
    w.open('{');
    w.key("version"), w.whole(1);
    w.key("names"), w.texts(names);
    w.close('}');
    return w.out;
}

Result<void> save_track_names(const std::string &file, const std::vector<std::string> &names) {
    std::error_code ec;
    fs::create_directories(fs::path(file).parent_path(), ec);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << track_names_text(names);
    out.flush();
    if (!out)
        return fail(Msg::TrackNamesSaveFailed,
                    std::format("Error saving track names: {}: {}", file, std::strerror(errno)));
    return {};
}

std::vector<std::string> sorted_track_names(std::vector<std::string> names) {
    // Python's sorted(names, key=str.casefold): by the folded text's characters; names the same that way keep their
    // order
    std::vector<std::pair<std::u32string, std::string>> keyed;
    for (std::string &name : names) keyed.emplace_back(py::code_points(py::casefold(name)), std::move(name));
    std::stable_sort(keyed.begin(), keyed.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    std::vector<std::string> out;
    for (auto &[key, name] : keyed) out.push_back(std::move(name));
    return out;
}

std::vector<std::string> find_track_names(const std::vector<std::string> &names, std::string_view query) {
    const std::string wanted = py::casefold(py::strip(query));
    std::vector<std::string> out;
    for (const std::string &name : names)
        if (wanted.empty() || py::casefold(name).find(wanted) != std::string::npos) out.push_back(name);
    return out;
}

namespace {

bool holds(const std::vector<std::string> &names, std::string_view name) {
    const std::string target = py::casefold(name);
    return std::any_of(names.begin(), names.end(), [&](const std::string &n) { return py::casefold(n) == target; });
}

} // namespace

bool add_track_name(std::vector<std::string> &names, std::string_view name) {
    const std::string kept = py::strip(name);
    if (kept.empty() || holds(names, kept)) return false;
    names.push_back(kept);
    return true;
}

bool remove_track_name(std::vector<std::string> &names, std::string_view name) {
    return std::erase_if(names, [&](const std::string &n) { return n == name; }) > 0;
}

bool rename_track_name(std::vector<std::string> &names, std::string_view old_name, std::string_view new_name) {
    const std::string kept = py::strip(new_name);
    if (kept.empty() || std::find(names.begin(), names.end(), old_name) == names.end()) return false;
    // the same name in another case is a rename; any other name of the list is not to be taken
    if (py::casefold(kept) != py::casefold(old_name) && holds(names, kept)) return false;
    for (std::string &n : names)
        if (n == old_name) n = kept;
    return true;
}

} // namespace vsg::jobs
