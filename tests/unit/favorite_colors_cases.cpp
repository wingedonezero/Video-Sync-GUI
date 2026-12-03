// vsg-unit favorite-colors <cases.json> <work folder>: the favourite
// colours' rules (src/jobs/favorite_colors) on the cases of
// tests/reference/gen_favorite_colors.py: a file as it may be found, read
// and added to; lists built up and changed step by step, as the engine does
// each step (the file read, the change made, the file written).

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include <json.hpp>

#include "jobs/favorite_colors.h"

namespace {

using json = nlohmann::json;
using namespace vsg;
namespace fs = std::filesystem;

std::string text_of(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

json file_text(const std::string &path) {
    std::error_code ec;
    return fs::exists(path, ec) ? json(text_of(path)) : json(nullptr);
}

void write(const std::string &path, const json &text) {
    std::error_code ec;
    fs::remove(path, ec);
    if (!text.is_string()) return;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text.get<std::string>();
}

json listed(const std::vector<jobs::FavoriteColor> &colors) {
    json list = json::array(), menu = json::array(), rows = json::array();
    for (const jobs::FavoriteColor &color : colors) {
        list.push_back({{"id", color.id}, {"name", color.name}, {"hex", color.hex}});
        menu.push_back({{"text", jobs::favorite_menu_text(color)}, {"data", color.hex}});
        rows.push_back({{"text", jobs::favorite_row_text(color)}, {"id", color.id}});
    }
    return {{"favorites", list}, {"menu", menu}, {"rows", rows}};
}

} // namespace

int run_favorite_colors_cases(const char *path, const char *folder) {
    const json data = json::parse(text_of(path));
    std::error_code ec;
    fs::create_directories(folder, ec);
    const std::string file = jobs::favorite_colors_file(folder);
    json out;

    out["files"] = json::array();
    for (const json &c : data["files"]) {
        write(file, c["text"]);
        auto loaded = jobs::load_favorite_colors(file);
        json one = listed(loaded ? *loaded : std::vector<jobs::FavoriteColor>());
        if (!loaded) one["code"] = static_cast<int>(loaded.error().code);
        one["text_after_reading"] = file_text(file);
        std::vector<jobs::FavoriteColor> colors = loaded ? *loaded : std::vector<jobs::FavoriteColor>();
        jobs::add_favorite_color(colors, "added", "#ff010203", jobs::new_favorite_id(), jobs::favorite_created_now());
        (void)jobs::save_favorite_colors(file, colors);
        one["text_after_add"] = file_text(file);
        out["files"].push_back(std::move(one));
    }

    out["sessions"] = json::array();
    for (const json &c : data["sessions"]) {
        write(file, c["start"]);
        json steps = json::array();
        for (const json &s : c["steps"]) {
            const json &step = s["step"];
            const std::string what = step[0];
            auto loaded = jobs::load_favorite_colors(file);
            std::vector<jobs::FavoriteColor> colors = loaded ? *loaded : std::vector<jobs::FavoriteColor>();
            const auto who = [&](const json &number) {
                const size_t n = number.get<size_t>();
                return n < colors.size() ? colors[n].id : std::string("00000000-0000-4000-8000-000000000000");
            };
            bool done = false;
            if (what == "add") {
                // (the star: the name as it was typed)
                if (const auto name = jobs::starred_favorite_name(step[1].get<std::string>())) {
                    jobs::add_favorite_color(colors, *name, step[2].get<std::string>(), jobs::new_favorite_id(),
                                             jobs::favorite_created_now());
                    done = true;
                }
            } else if (what == "update") {
                const std::string name = step[2].is_string() ? step[2].get<std::string>() : std::string();
                const std::string hex = step[3].is_string() ? step[3].get<std::string>() : std::string();
                done = jobs::update_favorite_color(
                    colors, who(step[1]), step[2].is_string() ? std::optional<std::string_view>(name) : std::nullopt,
                    step[3].is_string() ? std::optional<std::string_view>(hex) : std::nullopt);
            } else {
                done = jobs::remove_favorite_color(colors, who(step[1]));
            }
            if (done) (void)jobs::save_favorite_colors(file, colors);
            auto again = jobs::load_favorite_colors(file);
            json one = listed(again ? *again : std::vector<jobs::FavoriteColor>());
            one["done"] = done;
            one["text"] = file_text(file);
            steps.push_back(std::move(one));
        }
        out["sessions"].push_back(std::move(steps));
    }
    // what the windows make of a typed name
    out["names"] = json::array();
    for (const json &c : data["typed"]["cases"]) {
        const std::string typed = c["typed"];
        // the star: the favourite the name gives (as it is kept), or none; Save: the name the favourite gets
        const auto starred = jobs::starred_favorite_name(typed);
        std::vector<jobs::FavoriteColor> one;
        if (starred) jobs::add_favorite_color(one, *starred, "#FFFFFFFF", "id", "now");
        out["names"].push_back({{"typed", typed},
                                {"starred", starred ? json(one[0].name) : json(nullptr)},
                                {"saved", jobs::saved_favorite_name(typed)}});
    }
    std::cout << out.dump() << '\n';
    return 0;
}
