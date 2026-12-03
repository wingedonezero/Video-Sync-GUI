// The favourite colours: colours a user keeps under a name, to give to a
// subtitle style's colours again (the style editor's star saves one, its
// menu takes one, "Manage Favorite Colors" looks after the list), in
// favorite_colors.json in the config folder.
//
// A port of the Python app's vsg_core/favorite_colors.py
// (FavoriteColorsManager) and of what its two windows make of a name and
// show of a colour (vsg_qt/favorites_dialog/ui.py, the Styles tab of
// vsg_qt/subtitle_editor): the same file, the same rules. A favourite has
// an id (a random UUID), a name, a colour as Qt names it ("#AARRGGBB") and
// the time it was made; whatever else an entry of the file holds is kept
// and written back.

#ifndef VSG_JOBS_FAVORITE_COLORS_H
#define VSG_JOBS_FAVORITE_COLORS_H

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"

namespace vsg::jobs {

struct FavoriteColor {
    std::string id, name;
    std::string hex;   // as the file has it: "#AARRGGBB" when the app wrote it
    std::string entry; // the entry whole, as a JSON object's text: what else it holds stays in the file
    bool operator==(const FavoriteColor &) const = default;
};

std::string favorite_colors_file(const std::string &config_dir);

// The favourites in the file's order (the order they were added in). No
// file: none. An entry counts when it is an object with an id, a name and a
// colour that is a text starting with "#"; any other entry is passed over
// (and gone at the next save). A file that cannot be read, is no JSON, or
// is not an object with a list of favourites: an error (the Python app then
// starts with none and leaves the file where it is until a colour is
// saved).
Result<std::vector<FavoriteColor>> load_favorite_colors(const std::string &file);
// The file's text, as the Python app writes it.
std::string favorite_colors_text(const std::vector<FavoriteColor> &colors);
Result<void> save_favorite_colors(const std::string &file, const std::vector<FavoriteColor> &colors);

// A new favourite's id (a random UUID, version 4) and the time it is made
// (local, as Python's datetime.now().isoformat() writes it).
std::string new_favorite_id();
std::string favorite_created_now();

// A colour added at the end: its name without the space around it ("Unnamed
// Color" when there is none), its colour in capital letters with "#" before
// it. id and created: the two above.
void add_favorite_color(std::vector<FavoriteColor> &colors, std::string_view name, std::string_view hex,
                        std::string_view id, std::string_view created);
// The favourite with this id given another name, another colour, or both
// (nullopt: left as it is). An empty name is "Unnamed Color". false: nobody
// has the id.
bool update_favorite_color(std::vector<FavoriteColor> &colors, std::string_view id,
                           std::optional<std::string_view> name, std::optional<std::string_view> hex);
bool remove_favorite_color(std::vector<FavoriteColor> &colors, std::string_view id);

// What the windows make of a name that was typed. The Styles tab's star: no
// favourite for an empty name, else the name without the space around it.
// The manage window's Save: without the space around it, "Unnamed Color"
// when nothing is left.
std::optional<std::string> starred_favorite_name(std::string_view typed);
std::string saved_favorite_name(std::string_view typed);

// A colour as the lists show it: "#RRGGBB" for a colour of nine characters
// (the opacity left out), else as it is. A menu entry: "name (colour)"; a
// row of the manage window: "name  (colour)".
std::string favorite_shown_hex(std::string_view hex);
std::string favorite_menu_text(const FavoriteColor &color);
std::string favorite_row_text(const FavoriteColor &color);

// Is this a colour as Qt names one: "#" and six or eight hex digits.
bool is_qt_color(std::string_view hex);

} // namespace vsg::jobs

#endif
