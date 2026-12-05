// The fonts folder kept as a library, as commands: what a tidy would do
// (and the tidy itself), and fonts from elsewhere added. The rules are
// src/subtitles/font_library.h's; here the files are found, read and summed.

#include <filesystem>
#include <system_error>

#include "engine/engine.h"
#include "subtitles/font_library.h"

namespace vsg {

namespace fs = std::filesystem;

namespace {

// Every font file of a folder (or the one file), as the library takes it.
std::vector<subtitles::LibraryFont> library_fonts(const std::string &from, std::string (*sum_of)(const std::string &)) {
    std::vector<std::string> paths;
    std::error_code ec;
    if (fs::is_directory(from, ec)) {
        for (const subtitles::FontFile &file : subtitles::scan_fonts(from, true)) paths.push_back(file.path);
    } else {
        paths.push_back(from);
    }
    std::vector<subtitles::LibraryFont> fonts;
    for (const std::string &path : paths) {
        subtitles::LibraryFont font;
        font.path = path;
        font.details = subtitles::read_font_details(path);
        font.sha256 = sum_of(path);
        const uintmax_t size = fs::file_size(path, ec);
        font.bytes = ec ? 0 : static_cast<int64_t>(size);
        fonts.push_back(std::move(font));
    }
    return fonts;
}

} // namespace

Status Engine::fonts_tidy(const std::string &folder, bool apply, bool remove_duplicates) {
    begin();
    EventFontLibrary out;
    out.folder = folder.empty() ? where().fonts : folder;
    std::error_code ec;
    out.there = fs::is_directory(out.folder, ec);
    if (!out.there) {
        log_msg(Msg::FontFolderMissing, LogLevel::Error, "the fonts folder is not there: {}", out.folder);
        send(std::move(out));
        return finish("fonts", Status::Failed);
    }
    out.plan = subtitles::plan_library(out.folder, library_fonts(out.folder, &Engine::sha256_of));
    Status status = Status::Ok;
    if (apply) {
        const Result<subtitles::LibraryApplied> applied =
            subtitles::apply_library(out.folder, out.plan, remove_duplicates);
        if (!applied) {
            log_msg(applied.error().code, LogLevel::Error, "{}", applied.error().text);
            status = Status::Failed;
        } else {
            out.applied = true, out.moved = applied->moved, out.removed = applied->removed;
        }
    }
    send(std::move(out));
    return finish("fonts", status);
}

Status Engine::fonts_add(const std::vector<std::string> &from, const std::string &folder) {
    begin();
    EventFontsAdded out;
    out.folder = folder.empty() ? where().fonts : folder;
    std::error_code ec;
    std::vector<subtitles::LibraryFont> incoming;
    for (const std::string &one : from) {
        if (!fs::exists(one, ec)) {
            log_msg(Msg::FontFolderMissing, LogLevel::Error, "no such file or folder to add fonts from: {}", one);
            return finish("fonts", Status::Failed);
        }
        for (subtitles::LibraryFont &font : library_fonts(one, &Engine::sha256_of)) incoming.push_back(std::move(font));
    }
    fs::create_directories(out.folder, ec);
    if (!fs::is_directory(out.folder, ec)) {
        log_msg(Msg::FontFolderMissing, LogLevel::Error, "the fonts folder is not there: {}", out.folder);
        return finish("fonts", Status::Failed);
    }
    out.addition = subtitles::plan_addition(out.folder, library_fonts(out.folder, &Engine::sha256_of), incoming);
    const Result<subtitles::LibraryApplied> applied = subtitles::apply_addition(out.folder, out.addition);
    Status status = Status::Ok;
    if (!applied) {
        log_msg(applied.error().code, LogLevel::Error, "{}", applied.error().text);
        status = Status::Failed;
    } else {
        out.applied = true;
    }
    send(std::move(out));
    return finish("fonts", status);
}

} // namespace vsg
