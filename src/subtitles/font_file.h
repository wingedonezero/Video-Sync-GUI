// What the app needs to know of a font file: how wide its characters are,
// what the font is called, and which file of the fonts folder a name means.
// The file's own tables are read here; no font library is used.
//
// Port of the Python app's
//   python/vsg_core/subtitles/ocr/line_fit.py   load_font_widths, _height_units, find_font_file
//   python/vsg_core/font_manager.py             FontInfo (the names), FontScanner.scan
// and of what those call in the fontTools package: the file's table
// directory (a single font, or a collection's member), and the tables
// "cmap" (which glyph a character is), "hmtx" with "hhea" and "maxp" (how
// far each glyph moves the pen), "OS/2" (the font's height as libass takes
// it) and "name" (what the font is called).
//
// Read: TrueType and OpenType files (.ttf, .otf) and collections (.ttc);
// character maps of formats 0, 4, 6, 12 and 13; names stored as UTF-16, as
// Mac Roman, as ASCII or as Latin-1. Not read, where fontTools reads them:
// WOFF and WOFF2 files, character maps of formats 2 and 14, and names
// stored in the other old Mac and Windows encodings (Japanese, Chinese,
// Korean, Greek, Cyrillic, Central European); such a file gives no widths,
// and such a name record is passed over for the next one. None of 2,827
// font files tried (the app's fonts folder and this machine's) needs them.

#ifndef VSG_SUBTITLES_FONT_FILE_H
#define VSG_SUBTITLES_FONT_FILE_H

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace vsg::subtitles {

// A font's widths: how far each character moves the pen, in the font's own
// units, and how many of those units the font size stands for. libass takes
// that from the OS/2 table's Windows ascent and descent (read as signed
// numbers, since some fonts store a negative descent), and from the "hhea"
// table's when those add up to nothing.
struct FontWidths {
    std::map<char32_t, int64_t> advances; // by character; one the font has no glyph for is not in it
    int64_t height_units = 0;
};

// The widths of the font in a file (of a collection named .ttc: its first
// font), or nothing when the file cannot be used for measuring.
std::optional<FontWidths> read_font_widths(const std::string &path);

// What a font file says the font is called. A file that cannot be read is
// called by its file name (without the ending) and is not valid.
struct FontNames {
    std::string family_name;     // "Roboto"
    std::string subfamily;       // "Medium Italic"
    std::string full_name;       // "Roboto Medium Italic"; the family's name when the file gives none
    std::string postscript_name; // "Roboto-MediumItalic"
    bool is_valid = false;

    // The name libass knows the font by: the full name when it says more than the family's.
    const std::string &libass_name() const {
        return !full_name.empty() && full_name != family_name ? full_name : family_name;
    }
};
FontNames read_font_names(const std::string &path);

struct FontFile {
    std::string path;
    FontNames names;
    // What tells two versions of one font apart, where the folder has both ("v2.138", or the font's date where
    // its version text names none; see font_library.h), and the font's date. Filled in by scan_fonts.
    std::string version_label, date;
};

// What the fonts library tells two files of one font apart by, and what it
// names a file after (font_library.h). Not a port: the Python app has no
// such thing. The names here are the font's English ones where it has them
// (a Windows record in US English, then a Mac record in English, then the
// first record that reads), since a folder is named after them; FontNames
// above keeps the Python app's rule (the first record that reads).
struct FontDetails {
    std::string family;                // name 1: "Roboto Medium"
    std::string subfamily;             // name 2: "Italic"
    std::string typographic_family;    // name 16: "Roboto"; empty when the font has none
    std::string typographic_subfamily; // name 17: "Medium Italic"
    std::string postscript_name;       // name 6: "Roboto-MediumItalic"
    std::string version_text;          // name 5: "Version 2.138"
    // The day the font says it was last changed ("head", seconds since
    // 1904), as "2020-10-18"; empty when it is before 1985 or after 2099,
    // which a font's maker did not mean.
    std::string date;
    int64_t glyphs = 0; // "maxp"
    bool is_valid = false;
};
// The version a version text names: "2.138" of "Version 2.138; 2020", the
// number at the start of "001.000"; empty when it names none (a text that
// only names the program the font was made with).
std::string font_version(const std::string &version_text);

FontDetails read_font_details(const std::string &path);

// Every font file of a folder (.ttf, .otf, .ttc, .woff, .woff2, in any
// case), with its names; each file once, whatever links lead to it. In the
// order of their paths: the Python app takes them in the order the file
// system lists them.
std::vector<FontFile> scan_fonts(const std::string &folder, bool include_subfolders = true);

// The file of the font libass would call `font_name`, in the fonts folder
// and its subfolders; when several are called that, the one with the latest
// date inside it (a font kept in several versions: the newest), and of those
// the first in path order.
std::optional<std::string> find_font_file(const std::string &font_name, const std::string &fonts_folder);

} // namespace vsg::subtitles

#endif
