#include "subtitles/font_library.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <map>
#include <set>
#include <system_error>
#include <utility>

#include "base/pytext.h"

namespace vsg::subtitles {

namespace {

namespace fs = std::filesystem;

// A name made fit for a file or a folder: what no file system takes in a
// name becomes "_", and no name ends in a space or a dot.
std::string safe_name(const std::string &name) {
    std::string out;
    for (const char c : name) {
        const bool refused = static_cast<unsigned char>(c) < 0x20 || c == 0x7f || c == '/' || c == '\\' || c == ':' ||
                             c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|';
        out += refused ? '_' : c;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    return out.empty() ? "Unnamed" : out;
}

std::string without_spaces(const std::string &text) {
    std::string out;
    for (const char c : text)
        if (c != ' ') out += c;
    return out;
}

// The path below the root, with "/" between its parts.
std::string below(const std::string &root, const std::string &path) {
    std::error_code ec;
    const fs::path relative = fs::path(path).lexically_relative(fs::path(root));
    return relative.empty() ? path : relative.generic_string();
}

std::string ending_of(const std::string &path) {
    return py::lower_ascii(fs::path(path).extension().string());
}

// The parts of "2.138" as numbers, to say which of two versions is the later.
std::vector<int64_t> version_parts(const std::string &version) {
    std::vector<int64_t> parts{0};
    for (const char c : version) {
        if (c == '.')
            parts.push_back(0);
        else if (parts.back() < 1'000'000'000'000)
            parts.back() = parts.back() * 10 + (c - '0');
    }
    return parts;
}

// One font: the files that are it differ only in their version.
std::string font_key(const FontDetails &d) {
    return py::lower_ascii(d.family) + "\n" + py::lower_ascii(d.subfamily) + "\n" + py::lower_ascii(d.postscript_name);
}

// Newest first: by the date (a font without one last), the version, the glyphs; then by the bytes' sum, so the
// order never hangs on where the files came from.
bool newer(const LibraryFont &a, const LibraryFont &b) {
    if (a.details.date != b.details.date) return a.details.date > b.details.date;
    const std::vector<int64_t> va = version_parts(font_version(a.details.version_text)),
                               vb = version_parts(font_version(b.details.version_text));
    if (va != vb) return va > vb;
    if (a.details.glyphs != b.details.glyphs) return a.details.glyphs > b.details.glyphs;
    return a.sha256 < b.sha256;
}

bool readable(const LibraryFont &font) {
    return font.details.is_valid && !font.sha256.empty();
}

std::string with_label(const std::string &base, const std::string &label, const std::string &ending) {
    return label.empty() ? base + ending : std::format("{} ({}){}", base, label, ending);
}

// Every font given its folder and its name. `fonts`: readable ones, each bytes' sum once.
std::vector<LibraryEntry> name_fonts(std::vector<LibraryFont> fonts) {
    // the spelling of a family's folder: one for all that differ only in case (the first in order)
    std::map<std::string, std::string> folder_spelling;
    const auto folder_of = [](const LibraryFont &font) {
        const FontDetails &d = font.details;
        return safe_name(d.typographic_family.empty() ? d.family : d.typographic_family);
    };
    for (const LibraryFont &font : fonts) {
        const std::string folder = folder_of(font);
        const auto [at, fresh] = folder_spelling.try_emplace(py::lower_ascii(folder), folder);
        if (!fresh && folder < at->second) at->second = folder;
    }

    std::map<std::string, std::vector<LibraryFont>> groups;
    for (LibraryFont &font : fonts) groups[font_key(font.details)].push_back(std::move(font));

    std::vector<LibraryEntry> entries;
    for (auto &[key, group] : groups) {
        std::sort(group.begin(), group.end(), newer);
        // what tells the versions apart: the version, else the date; the date as well where two share that; the
        // start of the bytes' sum where even that is the same
        std::vector<std::string> labels;
        for (const LibraryFont &font : group) {
            const std::string version = font_version(font.details.version_text);
            labels.push_back(group.size() < 2 ? "" : !version.empty() ? "v" + version : font.details.date);
        }
        if (group.size() > 1) {
            const auto shared = [&](size_t i) {
                return labels[i].empty() || std::count(labels.begin(), labels.end(), labels[i]) > 1;
            };
            std::vector<std::string> next = labels;
            for (size_t i = 0; i < group.size(); i++)
                if (shared(i) && !group[i].details.date.empty() && labels[i] != group[i].details.date)
                    next[i] = labels[i].empty() ? group[i].details.date : labels[i] + ", " + group[i].details.date;
            labels = next;
            for (size_t i = 0; i < group.size(); i++)
                if (shared(i)) next[i] = (labels[i].empty() ? "" : labels[i] + ", ") + group[i].sha256.substr(0, 6);
            labels = next;
        }
        for (size_t i = 0; i < group.size(); i++) {
            const FontDetails &d = group[i].details;
            LibraryEntry entry;
            entry.folder = folder_spelling[py::lower_ascii(folder_of(group[i]))];
            const std::string base = safe_name(
                !d.postscript_name.empty()
                    ? d.postscript_name
                    : without_spaces(d.family) + (d.subfamily.empty() ? "" : "-" + without_spaces(d.subfamily)));
            entry.name = with_label(base, labels[i], ending_of(group[i].path));
            entry.style = d.typographic_subfamily.empty() ? d.subfamily : d.typographic_subfamily;
            entry.version = font_version(d.version_text);
            entry.versions = static_cast<int>(group.size());
            entry.font = std::move(group[i]);
            entries.push_back(std::move(entry));
        }
    }
    // two different fonts that would get one name (they call themselves the same): each gets the start of its
    // bytes' sum
    std::map<std::string, int> taken;
    for (const LibraryEntry &entry : entries) taken[py::lower_ascii(entry.place())]++;
    for (LibraryEntry &entry : entries) {
        if (taken[py::lower_ascii(entry.place())] < 2) continue;
        const std::string ending = ending_of(entry.name);
        entry.name = std::format("{} ({}){}", entry.name.substr(0, entry.name.size() - ending.size()),
                                 entry.font.sha256.substr(0, 6), ending);
    }
    // by folder, then style; a font's versions stay newest first (the sort keeps their order)
    std::stable_sort(entries.begin(), entries.end(), [](const LibraryEntry &a, const LibraryEntry &b) {
        const std::string fa = py::lower_ascii(a.folder), fb = py::lower_ascii(b.folder);
        if (fa != fb) return fa < fb;
        const std::string sa = py::lower_ascii(a.style), sb = py::lower_ascii(b.style);
        if (sa != sb) return sa < sb;
        return font_key(a.font.details) < font_key(b.font.details);
    });
    return entries;
}

Error cannot(const std::string &what, const std::string &path, const std::error_code &ec) {
    return Error{Msg::FontLibraryFailed, std::format("{} {}: {}", what, path, ec.message())};
}

// A file moved to a place nothing is at. (rename() would write over what is there.)
Result<void> move_to(const std::string &from, const std::string &to) {
    std::error_code ec;
    if (fs::exists(fs::symlink_status(to, ec)))
        return std::unexpected(
            Error{Msg::FontLibraryFailed, std::format("{} is not moved: {} is there already", from, to)});
    fs::create_directories(fs::path(to).parent_path(), ec);
    if (ec) return std::unexpected(cannot("no folder could be made for", to, ec));
    fs::rename(from, to, ec);
    if (ec) return std::unexpected(cannot("could not move", from, ec));
    return {};
}

// The folders the moved files left, removed where they are empty now (never the root).
void remove_emptied(const std::string &root, const std::set<std::string> &folders) {
    std::error_code ec;
    const fs::path top = fs::path(root).lexically_normal();
    for (auto it = folders.rbegin(); it != folders.rend(); ++it) { // deeper ones first
        fs::path folder = fs::path(*it).lexically_normal();
        while (folder != top && folder.string().size() > top.string().size() && fs::is_empty(folder, ec) && !ec) {
            if (!fs::remove(folder, ec) || ec) break;
            folder = folder.parent_path();
        }
    }
}

// Files moved to their places in two passes, so that one may take the place another leaves. Each is set aside
// under a name that is free; when a move fails, what was moved is put back where it came from, so that the folder
// is as it was and no file is left hidden.
Result<int> move_all(const std::string &root, const std::vector<std::pair<std::string, std::string>> &moves) {
    struct Move {
        std::string from, aside, to;
    };
    std::vector<Move> set_aside, placed;
    std::set<std::string> left;
    std::error_code ec;
    // (back in the order opposite to the way out; what cannot be put back is said in the error)
    const auto undo = [&](Error error) -> Result<int> {
        for (auto it = placed.rbegin(); it != placed.rend(); ++it)
            if (const Result<void> back = move_to(it->to, it->aside); !back) error.text += "; and " + back.error().text;
        for (auto it = set_aside.rbegin(); it != set_aside.rend(); ++it)
            if (const Result<void> back = move_to(it->aside, it->from); !back)
                error.text += "; and " + back.error().text;
        return std::unexpected(std::move(error));
    };
    int n = 0;
    for (const auto &[from, place] : moves) {
        std::string aside;
        do {
            aside = py::path_join(root, std::format(".moving-{}", n++));
        } while (fs::exists(fs::symlink_status(aside, ec)));
        if (const Result<void> moved = move_to(from, aside); !moved) return undo(moved.error());
        set_aside.push_back({from, aside, py::path_join(root, place)});
        left.insert(fs::path(from).parent_path().string());
    }
    for (const Move &move : set_aside) {
        if (const Result<void> moved = move_to(move.aside, move.to); !moved) return undo(moved.error());
        placed.push_back(move);
    }
    remove_emptied(root, left);
    return static_cast<int>(moves.size());
}

} // namespace

LibraryPlan plan_library(const std::string &root, const std::vector<LibraryFont> &fonts) {
    LibraryPlan plan;
    std::map<std::string, std::vector<const LibraryFont *>> same; // by the bytes' sum
    for (const LibraryFont &font : fonts) {
        if (!readable(font))
            plan.unread.push_back(font.path);
        else
            same[font.sha256].push_back(&font);
    }
    std::sort(plan.unread.begin(), plan.unread.end());
    std::vector<LibraryFont> once;
    for (const auto &[sum, files] : same) once.push_back(*files.front());
    plan.fonts = name_fonts(std::move(once));
    for (LibraryEntry &entry : plan.fonts) {
        // of the files with these bytes the one at the place stays, else the first by path
        std::vector<const LibraryFont *> files = same[entry.font.sha256];
        std::sort(files.begin(), files.end(),
                  [](const LibraryFont *a, const LibraryFont *b) { return a->path < b->path; });
        const LibraryFont *kept = files.front();
        for (const LibraryFont *file : files)
            if (below(root, file->path) == entry.place()) kept = file;
        entry.font = *kept;
        entry.in_place = below(root, kept->path) == entry.place();
        for (const LibraryFont *file : files)
            if (file != kept) plan.duplicates.push_back({file->path, kept->path});
    }
    std::sort(plan.duplicates.begin(), plan.duplicates.end(),
              [](const LibraryDuplicate &a, const LibraryDuplicate &b) { return a.path < b.path; });
    return plan;
}

LibraryAddition plan_addition(const std::string &root, const std::vector<LibraryFont> &existing,
                              const std::vector<LibraryFont> &incoming) {
    LibraryAddition addition;
    const LibraryPlan before = plan_library(root, existing);
    std::map<std::string, std::string> place_before; // a library file's place, where it is at it
    for (const LibraryEntry &entry : before.fonts)
        if (entry.in_place) place_before[entry.font.path] = entry.place();

    // which of the new ones are taken
    std::vector<LibraryFont> all;
    for (const LibraryFont &font : existing)
        if (readable(font)) all.push_back(font);
    std::vector<size_t> taken;
    for (const LibraryFont &font : incoming) {
        LibraryAdded added;
        added.from = font.path;
        if (readable(font)) {
            added.outcome = AddOutcome::Added;
            for (const LibraryFont &have : all) {
                const bool one_font = font_key(have.details) == font_key(font.details);
                if (have.sha256 == font.sha256) {
                    added.outcome = AddOutcome::AlreadyThere, added.beside = have.path;
                    break;
                }
                if (one_font && have.details.version_text == font.details.version_text &&
                    have.details.date == font.details.date) {
                    added.outcome = AddOutcome::SameVersion, added.beside = have.path;
                    break;
                }
                if (one_font) added.outcome = AddOutcome::NewVersion;
            }
            if (added.outcome == AddOutcome::Added || added.outcome == AddOutcome::NewVersion) {
                all.push_back(font);
                taken.push_back(addition.files.size());
            }
        }
        addition.files.push_back(std::move(added));
    }

    const LibraryPlan after = plan_library(root, all);
    std::map<std::string, std::string> place_after;
    for (const LibraryEntry &entry : after.fonts) place_after[entry.font.path] = entry.place();
    for (const size_t i : taken) addition.files[i].place = place_after[addition.files[i].from];
    // one left out for another that came with it: that one's place in the library
    std::map<std::string, std::string> arriving;
    for (const size_t i : taken) arriving[addition.files[i].from] = py::path_join(root, addition.files[i].place);
    for (LibraryAdded &file : addition.files)
        if (const auto with = arriving.find(file.beside); with != arriving.end()) file.beside = with->second;
    for (const auto &[path, place] : place_before)
        if (const auto now = place_after.find(path); now != place_after.end() && now->second != place)
            addition.renames.push_back({path, now->second});
    return addition;
}

Result<LibraryApplied> apply_library(const std::string &root, const LibraryPlan &plan, bool remove_duplicates) {
    LibraryApplied applied;
    std::set<std::string> left;
    if (remove_duplicates) {
        for (const LibraryDuplicate &duplicate : plan.duplicates) {
            std::error_code ec;
            if (!fs::remove(duplicate.path, ec) || ec)
                return std::unexpected(cannot("could not remove", duplicate.path, ec));
            left.insert(fs::path(duplicate.path).parent_path().string());
            applied.removed++;
        }
    }
    std::vector<std::pair<std::string, std::string>> moves;
    for (const LibraryEntry &entry : plan.fonts)
        if (!entry.in_place) moves.emplace_back(entry.font.path, entry.place());
    const Result<int> moved = move_all(root, moves);
    if (!moved) return std::unexpected(moved.error());
    applied.moved = *moved;
    remove_emptied(root, left);
    return applied;
}

Result<LibraryApplied> apply_addition(const std::string &root, const LibraryAddition &addition) {
    LibraryApplied applied;
    std::vector<std::pair<std::string, std::string>> moves;
    for (const LibraryRename &rename : addition.renames) moves.emplace_back(rename.from, rename.place);
    const Result<int> moved = move_all(root, moves);
    if (!moved) return std::unexpected(moved.error());
    for (const LibraryAdded &added : addition.files) {
        if (added.place.empty()) continue;
        const std::string to = py::path_join(root, added.place), part = to + ".part";
        std::error_code ec;
        if (fs::exists(fs::symlink_status(to, ec)))
            return std::unexpected(
                Error{Msg::FontLibraryFailed, std::format("{} is not added: {} is there already", added.from, to)});
        fs::create_directories(fs::path(to).parent_path(), ec);
        if (ec) return std::unexpected(cannot("no folder could be made for", to, ec));
        // written beside its place until it is whole
        fs::copy_file(added.from, part, fs::copy_options::overwrite_existing, ec);
        if (ec) return std::unexpected(cannot("could not copy", added.from, ec));
        fs::rename(part, to, ec);
        if (ec) return std::unexpected(cannot("could not put in place", to, ec));
        applied.moved++;
    }
    return applied;
}

} // namespace vsg::subtitles
