// The fonts folder kept as a library: one folder for each family, each file
// named after the font in it, a font that is there in several versions with
// the version in its name, and no file kept twice.
//
// Not a port: the Python app keeps the fonts folder as the user fills it.
//
// The rules here decide; they read no file and move none. A caller hands in
// what font_file.h read of every file and the SHA-256 of its bytes, gets a
// plan, and has it carried out by apply_library (the only part that touches
// the disk). Nothing here deletes a font unless it is asked to in so many
// words, and no file is ever written over.
//
//   Where a font goes   <family>/<name>.<ending>: the family is the font's
//                       wider one where it names one ("Roboto" for Roboto
//                       Medium), the name its PostScript name (without one:
//                       family and style put together), the ending the
//                       file's own in small letters.
//   Two versions        Files that are one font (same family, style and
//                       PostScript name) and differ in their bytes each
//                       carry what tells them apart: "(v2.138)" from the
//                       version text, the font's date where that names no
//                       version, and the date as well where two share a
//                       version. Newest first: by the date, then the
//                       version, then the number of glyphs.
//   The same file twice One stays (the one already at its place, else the
//                       first by path); the others are named as duplicates.
//   A file not read     Left where it is and named.

#ifndef VSG_SUBTITLES_FONT_LIBRARY_H
#define VSG_SUBTITLES_FONT_LIBRARY_H

#include <cstdint>
#include <string>
#include <vector>

#include "base/error.h"
#include "subtitles/font_file.h"

namespace vsg::subtitles {

struct LibraryFont {
    std::string path;   // where the file is now
    std::string sha256; // of its bytes; empty: the file could not be read
    int64_t bytes = 0;
    FontDetails details;
};

struct LibraryEntry {
    LibraryFont font;
    std::string folder;    // the family's folder
    std::string name;      // the file's name there
    std::string style;     // "Medium Italic"
    std::string version;   // "2.138"; empty when the version text names none
    int versions = 1;      // how many versions of this font there are
    bool in_place = false; // it is at folder/name already
    std::string place() const { return folder + "/" + name; }
};

struct LibraryDuplicate {
    std::string path;    // the file left over
    std::string same_as; // the file kept, as it is now
};

struct LibraryPlan {
    std::vector<LibraryEntry> fonts; // by folder, then style, then newest first
    std::vector<LibraryDuplicate> duplicates;
    std::vector<std::string> unread; // font files that could not be read
};

// The library `fonts` would make under `root`.
LibraryPlan plan_library(const std::string &root, const std::vector<LibraryFont> &fonts);

// The version a version text names: "2.138" of "Version 2.138; 2020", the
// number at the start of "001.000"; empty when it names none (a text that
// only names the program the font was made with).
std::string font_version(const std::string &version_text);

// Fonts from elsewhere put into the library.
enum class AddOutcome {
    Added,        // a font the library did not have
    NewVersion,   // another version of one it has: kept beside it
    AlreadyThere, // the same bytes are in the library
    SameVersion,  // the same font in the same version, other bytes: not taken
    Unread,       // no font file that can be read
};
struct LibraryAdded {
    std::string from;
    AddOutcome outcome = AddOutcome::Unread;
    std::string place;  // folder/name, for one that is taken
    std::string beside; // the library's file it is the same as, for one that is not
};
struct LibraryRename {
    std::string from, place; // a file of the library that gets its version into its name
};
struct LibraryAddition {
    std::vector<LibraryAdded> files; // one for each font handed in, in their order
    std::vector<LibraryRename> renames;
};
// What adding `incoming` to the library of `existing` means. Only what the
// new fonts bring about is planned: a file of the library is renamed only
// when it was at its place and a new version of its font arrives.
LibraryAddition plan_addition(const std::string &root, const std::vector<LibraryFont> &existing,
                              const std::vector<LibraryFont> &incoming);

// The plan carried out under `root`: every font moved to its place and,
// when asked, the duplicates removed; folders left empty are removed. A
// file is never written over: a place taken by something else fails.
struct LibraryApplied {
    int moved = 0, removed = 0;
};
Result<LibraryApplied> apply_library(const std::string &root, const LibraryPlan &plan, bool remove_duplicates);
// An addition carried out: the renames, then each taken font copied in.
Result<LibraryApplied> apply_addition(const std::string &root, const LibraryAddition &addition);

} // namespace vsg::subtitles

#endif
