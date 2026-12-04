// Which font files a job attaches to its output, and under which names.
//
// A job gathers fonts from several places: the attachments of every source
// ticked for them, the replacement fonts the style editor's Fonts tab named,
// the OCR font. Taken as they come, the same font goes in twice when two
// sources carry it, and under the name its file has in the work folder
// ("Source 1_att_1_Arial.ttf"). The rules here (the app's own; the Python
// job attaches every file as it was taken out):
//
//   1. A font is attached under the name it had where it came from.
//   2. A file that is byte for byte one already taken is left out.
//   3. Two files of one name that differ are both kept; the later one gets
//      where it came from into its name ("Arial (Source 2).ttf").
//   4. Two files that differ and say they are the same font (the same
//      family and style in the font's own names) are both kept too, and
//      the pair is handed back: the job's final audit warns of it. Which of
//      two such files is the better one is not decided here (a font cut
//      down to one release's letters, another version, a file saved again).
//
// Plain data in, plain data out: the caller hashes the files and reads the
// fonts' names.

#ifndef VSG_MUX_ATTACHMENTS_H
#define VSG_MUX_ATTACHMENTS_H

#include <cstdint>
#include <string>
#include <vector>

namespace vsg::mux {

// A font file a job could attach.
struct FontCandidate {
    std::string path;   // where the file is now
    std::string name;   // the name it had where it came from ("Arial.ttf")
    std::string source; // "Source 1", "the replacement fonts"
    std::string sha256; // of its bytes; empty when it could not be read (such a file is never taken for another)
    int64_t bytes = 0;
    // The fonts in it by their own names, each "family|style" in lower case;
    // none when the file could not be read as a font.
    std::vector<std::string> faces;
    std::string font; // the first of them as it is written ("Arial Bold"), for a message
};

// One font file of the output.
struct Attached {
    size_t candidate = 0; // which of the candidates
    std::string name;     // the name it is attached under
};

// Two attached files that say they are the same font.
struct SameFont {
    std::string font; // "Arial Bold"
    std::string first_name, first_source, second_name, second_source;
    int64_t first_bytes = 0, second_bytes = 0;

    bool operator==(const SameFont &) const = default;
};

struct AttachmentPlan {
    std::vector<Attached> attached; // in the candidates' order
    std::vector<SameFont> same_font;
    std::vector<std::string> log; // what was left out, renamed, or found to be the same font
};

AttachmentPlan plan_attachments(const std::vector<FontCandidate> &candidates);

} // namespace vsg::mux

#endif
