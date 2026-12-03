#include "jobs/favorite_colors.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <sstream>

#include <json.hpp>

#include "base/pyjson.h"
#include "base/pytext.h"
#include "jobs/pyjson_value.h"

namespace vsg::jobs {

namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;

namespace {

// A value of an entry as text: a text as it is, anything else as JSON
// writes it (only a file changed by hand has such an id or name).
std::string as_text(const Json &value) {
    return value.is_string() ? value.get<std::string>() : value.dump();
}

Error unreadable(const std::string &file, std::string_view why) {
    return {Msg::FavoriteColorsUnreadable, std::format("Could not load favorite colors: {} {}", file, why)};
}

// Python's hex_color.upper(), then "#" before it when it has none. (A colour
// is plain letters and digits; other letters are left as they are.)
std::string stored_hex(std::string_view hex) {
    std::string out = py::upper_ascii(hex);
    if (!out.starts_with('#')) out.insert(out.begin(), '#');
    return out;
}

// name.strip() if name else "Unnamed Color"
std::string stored_name(std::string_view name) {
    return name.empty() ? "Unnamed Color" : py::strip(name);
}

} // namespace

std::string favorite_colors_file(const std::string &config_dir) {
    return (fs::path(config_dir) / "favorite_colors.json").string();
}

Result<std::vector<FavoriteColor>> load_favorite_colors(const std::string &file) {
    std::error_code ec;
    if (!fs::exists(file, ec)) return std::vector<FavoriteColor>();
    std::ifstream in(file, std::ios::binary);
    std::ostringstream held;
    held << in.rdbuf();
    if (!in) return std::unexpected(unreadable(file, "cannot be read"));
    const std::string text = held.str();
    // (Python's json refuses a byte order mark; the JSON reader here would step over it)
    if (text.starts_with("\xEF\xBB\xBF")) return std::unexpected(unreadable(file, "is not JSON"));
    const Json root = Json::parse(text, nullptr, false);
    if (root.is_discarded()) return std::unexpected(unreadable(file, "is not JSON"));
    if (!root.is_object()) return std::unexpected(unreadable(file, "is not a list of favorite colors"));
    std::vector<FavoriteColor> colors;
    const auto list = root.find("favorites");
    if (list == root.end()) return colors;
    if (!list->is_array()) return std::unexpected(unreadable(file, "is not a list of favorite colors"));
    for (const Json &one : *list) {
        if (!one.is_object() || !one.contains("id") || !one.contains("name") || !one.contains("hex")) continue;
        const Json &hex = one["hex"];
        if (!hex.is_string() || !hex.get_ref<const std::string &>().starts_with('#')) continue;
        colors.push_back({as_text(one["id"]), as_text(one["name"]), hex.get<std::string>(), one.dump()});
    }
    return colors;
}

std::string favorite_colors_text(const std::vector<FavoriteColor> &colors) {
    py::JsonWriter w(false);
    w.open('{');
    w.key("version"), w.whole(1);
    w.key("favorites");
    w.open('[');
    for (const FavoriteColor &color : colors) {
        w.item();
        write_python_value(w, Json::parse(color.entry, nullptr, false));
    }
    w.close(']');
    w.close('}');
    return w.out;
}

Result<void> save_favorite_colors(const std::string &file, const std::vector<FavoriteColor> &colors) {
    std::error_code ec;
    fs::create_directories(fs::path(file).parent_path(), ec);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << favorite_colors_text(colors);
    out.flush();
    if (!out)
        return fail(Msg::FavoriteColorsSaveFailed,
                    std::format("Error saving favorite colors: {}: {}", file, std::strerror(errno)));
    return {};
}

std::string new_favorite_id() {
    std::random_device device;
    std::array<unsigned char, 16> b{};
    for (unsigned char &byte : b) byte = static_cast<unsigned char>(device() & 0xFF);
    b[6] = static_cast<unsigned char>((b[6] & 0x0F) | 0x40); // version 4: random
    b[8] = static_cast<unsigned char>((b[8] & 0x3F) | 0x80); // the variant of RFC 4122
    std::string id;
    for (size_t i = 0; i < b.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) id += '-';
        id += std::format("{:02x}", b[i]);
    }
    return id;
}

std::string favorite_created_now() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    const auto micro =
        std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count() % 1'000'000;
    std::tm local{};
    localtime_r(&seconds, &local);
    std::string out = std::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}", local.tm_year + 1900, local.tm_mon + 1,
                                  local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
    // (isoformat leaves the fraction out when it is nought)
    if (micro != 0) out += std::format(".{:06}", micro);
    return out;
}

void add_favorite_color(std::vector<FavoriteColor> &colors, std::string_view name, std::string_view hex,
                        std::string_view id, std::string_view created) {
    FavoriteColor color{std::string(id), stored_name(name), stored_hex(hex), {}};
    Json entry = Json::object();
    entry["id"] = color.id;
    entry["name"] = color.name;
    entry["hex"] = color.hex;
    entry["created"] = std::string(created);
    color.entry = entry.dump();
    colors.push_back(std::move(color));
}

bool update_favorite_color(std::vector<FavoriteColor> &colors, std::string_view id,
                           std::optional<std::string_view> name, std::optional<std::string_view> hex) {
    const auto found =
        std::find_if(colors.begin(), colors.end(), [&](const FavoriteColor &color) { return color.id == id; });
    if (found == colors.end()) return false;
    Json entry = Json::parse(found->entry, nullptr, false);
    if (name) {
        found->name = stored_name(*name);
        entry["name"] = found->name;
    }
    if (hex) {
        found->hex = stored_hex(*hex);
        entry["hex"] = found->hex;
    }
    found->entry = entry.dump();
    return true;
}

bool remove_favorite_color(std::vector<FavoriteColor> &colors, std::string_view id) {
    return std::erase_if(colors, [&](const FavoriteColor &color) { return color.id == id; }) > 0;
}

std::optional<std::string> starred_favorite_name(std::string_view typed) {
    if (typed.empty()) return std::nullopt;
    return py::strip(typed);
}

std::string saved_favorite_name(std::string_view typed) {
    std::string name = py::strip(typed);
    return name.empty() ? "Unnamed Color" : name;
}

std::string favorite_shown_hex(std::string_view hex) {
    // len(hex) == 9: nine characters, not bytes; "#" + hex[3:]
    const std::u32string points = py::code_points(hex);
    if (points.size() != 9) return std::string(hex);
    size_t bytes = 0, seen = 0;
    while (seen < 3 && bytes < hex.size()) {
        ++bytes;
        while (bytes < hex.size() && (static_cast<unsigned char>(hex[bytes]) & 0xC0) == 0x80) ++bytes;
        ++seen;
    }
    return "#" + std::string(hex.substr(bytes));
}

std::string favorite_menu_text(const FavoriteColor &color) {
    return std::format("{} ({})", color.name, favorite_shown_hex(color.hex));
}

std::string favorite_row_text(const FavoriteColor &color) {
    return std::format("{}  ({})", color.name, favorite_shown_hex(color.hex));
}

bool is_qt_color(std::string_view hex) {
    if ((hex.size() != 7 && hex.size() != 9) || hex[0] != '#') return false;
    return std::all_of(hex.begin() + 1, hex.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    });
}

} // namespace vsg::jobs
