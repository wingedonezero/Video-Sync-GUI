// Settings. They decide how the program works and stay until changed (the
// settings file, vsg.toml next to the program by default); commands decide
// what one run does. The file is written by the program: every setting with
// its help, new settings added at their default, settings it no longer has
// removed (both logged); a value given there is kept. A value that is not
// valid is reported and the default used. The file is replaced safely: the
// new text is written beside it and swapped in, and the previous file stays
// as vsg.toml.bak. `group.key=value` (set()) changes a setting for one run.

#ifndef VSG_BASE_SETTINGS_H
#define VSG_BASE_SETTINGS_H

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/error.h"

namespace vsg {

// Number: a number that may have a fraction (10.0, -60.0, 0.5).
enum class SettingKind { Bool, Int, Choice, Text, Number };

// A setting as the settings view shows it.
struct SettingDef {
    std::string_view group, key;
    SettingKind kind;
    std::string_view def;                  // default, as text
    int64_t min = 0, max = 0;              // Int
    std::vector<std::string_view> choices; // Choice
    std::string_view help;
    bool kept = false;        // a value a front end keeps for itself (window size): not shown in the settings view
    double low = 0, high = 0; // Number
};

class Settings {
  public:
    Settings();

    // Every setting the program has, in the file's order.
    static std::span<const SettingDef> defs();

    // Reads the file (created with every default when missing) and brings it
    // up to date. A file that cannot be parsed is left untouched and is an error.
    Result<void> load(const std::string &path);

    // "group.key=value" for this run only; the file is not changed.
    Result<void> set(std::string_view assignment);

    // Changes a setting and rewrites the file (a front end's kept values).
    Result<void> store(std::string_view name, std::string_view value);
    // Changes several settings and rewrites the file once (a front end's Save), so the file kept as .bak is the
    // one from before them all. A change that is refused goes into `refused` (by its name) and the rest are made;
    // the error is the file's, when it cannot be written.
    Result<void> store_all(const std::vector<std::pair<std::string, std::string>> &changes,
                           std::vector<std::pair<std::string, Error>> &refused);

    // By "group.key". Asking for a name or kind the program does not have is
    // a programming error and aborts.
    int64_t get_int(std::string_view name) const;
    bool get_bool(std::string_view name) const;
    double get_number(std::string_view name) const;
    const std::string &get_text(std::string_view name) const;

    // Setting i's value in effect, as text.
    const std::string &value(size_t i) const { return values_[i]; }
    const std::string &path() const { return path_; }

  private:
    std::string path_;
    std::vector<std::string> values_; // in effect: the file's, and this run's --set on top
    std::vector<std::string> kept_;   // what the file holds: loaded and stored, never a --set of this run

    std::string render() const;
    void keep(std::string_view name); // a stored setting: its value in effect is the file's from now on
    Result<void> write_file() const;
};

} // namespace vsg

#endif
