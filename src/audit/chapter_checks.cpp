// The check of the output's chapters: whose chapters the job used against
// whose were asked for, and the chapters in the output against the chapter
// file the job made (or, when it made none, against Source 1's own).
//
// Port of the Python app's postprocess/auditors/chapters.py.
//
// Not carried over: a chapter file with an XML namespace (mkvextract writes
// none), and the Python reader's going on past faults in a file: a chapter
// file that is not well-formed is reported as one that could not be checked.

#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <set>

#include "audit/check.h"
#include "base/pytext.h"
#include "base/xml.h"

namespace vsg::audit {

namespace {

// A file's chapters as mkvextract prints them; nothing when it has none.
std::optional<std::string> chapters_of(Check &c, const std::string &file) {
    auto printed = c.metadata.run("mkvextract", {file, "chapters", "-"});
    if (!printed || py::strip(*printed).empty() || printed->find("No chapters found") != std::string::npos)
        return std::nullopt;
    return printed;
}

size_t count_atoms(const std::string &xml) {
    size_t count = 0;
    for (size_t at = xml.find("<ChapterAtom>"); at != std::string::npos; at = xml.find("<ChapterAtom>", at + 13))
        ++count;
    return count;
}

// Without a byte order mark (or several) at its start.
std::string_view without_marks(std::string_view text) {
    while (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    return text;
}

// "Chapter NN": the name the rename gives.
bool renamed(const std::string &name) {
    std::string_view text = name;
    if (text.ends_with('\n')) text.remove_suffix(1); // (the Python pattern's "$" allows one line end)
    return text.size() == 10 && text.starts_with("Chapter ") && text[8] >= '0' && text[8] <= '9' && text[9] >= '0' &&
           text[9] <= '9';
}

// The chapters of the output against the chapter file the job made.
void processed(Check &c, const std::optional<std::string> &final_xml) {
    const std::string &path = *c.job.chapters_xml;
    std::error_code failed;
    if (!std::filesystem::exists(path, failed)) {
        c.report("Processed chapters XML file not found: " + path);
        return;
    }
    std::ifstream file(path, std::ios::binary);
    const std::string made(std::istreambuf_iterator<char>(file), {});
    if (!file) {
        c.report("Could not read processed chapters XML: " + path);
        return;
    }
    if (!final_xml) {
        c.report("Chapters were processed but are MISSING from the final file");
        return;
    }
    const auto made_root = parse_xml(without_marks(made));
    const auto final_root = parse_xml(without_marks(*final_xml));
    if (!made_root || !final_root) {
        c.report("Could not verify processed chapters: " + (!made_root ? made_root : final_root).error().text);
        return;
    }
    const std::vector<const XmlElement *> made_atoms = made_root->iter("ChapterAtom");
    const std::vector<const XmlElement *> atoms = final_root->iter("ChapterAtom");
    if (made_atoms.size() != atoms.size()) {
        c.report(std::format("Chapter count mismatch! Processed: {}, Final: {}", made_atoms.size(), atoms.size()));
        return;
    }
    c.log(std::format("  ✓ Chapter count: {} chapters", atoms.size()));
    const size_t before = c.issues.size();

    // the times are the ones the job wrote
    size_t mismatches = 0;
    for (size_t i = 0; i < atoms.size(); ++i) {
        const XmlElement *made_start = made_atoms[i]->find("ChapterTimeStart");
        const XmlElement *start = atoms[i]->find("ChapterTimeStart");
        if (made_start && start && made_start->text != start->text) {
            c.remark(std::format("[WARNING] Chapter {} start time mismatch!", i + 1));
            c.log("          Processed: " + made_start->text);
            c.log("          Final:     " + start->text);
            c.log("          → Processed chapters were not merged correctly!");
            c.track(std::format("Chapter {} start time mismatch: processed {}, final {} (processed chapters not "
                                "merged correctly)",
                                i + 1, made_start->text, start->text));
            ++mismatches;
        }
        const XmlElement *made_end = made_atoms[i]->find("ChapterTimeEnd");
        const XmlElement *end = atoms[i]->find("ChapterTimeEnd");
        if (made_end && end && made_end->text != end->text)
            c.log(std::format("[INFO] Chapter {} end time differs (may be normalized differently)", i + 1));
    }
    if (mismatches == 0) c.log("  ✓ All chapter timestamps match processed version");

    // the names, when the rename is on
    if (c.job.rename_chapters) {
        size_t not_renamed = 0;
        for (size_t i = 0; i < atoms.size(); ++i) {
            const std::vector<const XmlElement *> names = atoms[i]->iter("ChapterString");
            // (the atom's first name; an atom is no name itself)
            if (names.empty() || names.front()->text.empty() || renamed(names.front()->text)) continue;
            c.report(std::format("Chapter {} was not renamed: '{}' (expected 'Chapter {:02d}') - chapter renaming was "
                                 "enabled but not applied",
                                 i + 1, names.front()->text, i + 1));
            ++not_renamed;
        }
        if (not_renamed == 0) c.log("  ✓ Chapter renaming applied correctly");
    }

    // no two chapters at one time; each later than the one before, and ending after it starts
    std::vector<std::string> starts;
    for (const XmlElement *atom : atoms)
        if (const XmlElement *start = atom->find("ChapterTimeStart"); start && !start->text.empty())
            starts.push_back(start->text);
    if (std::set<std::string>(starts.begin(), starts.end()).size() != starts.size())
        c.report("Found duplicate chapter start times");
    else
        c.log("  ✓ No duplicate chapter timestamps");

    std::string previous;
    size_t out_of_order = 0;
    for (size_t i = 0; i < atoms.size(); ++i) {
        const XmlElement *start = atoms[i]->find("ChapterTimeStart");
        if (!start || start->text.empty()) continue;
        if (!previous.empty() && start->text <= previous) {
            c.report(std::format("Chapter {} timestamp is not in ascending order", i + 1));
            ++out_of_order;
        }
        if (const XmlElement *end = atoms[i]->find("ChapterTimeEnd"); end && !end->text.empty())
            if (start->text >= end->text) {
                c.report(std::format("Chapter {} start time >= end time", i + 1));
                ++out_of_order;
            }
        previous = start->text;
    }
    if (out_of_order == 0) c.log("  ✓ Chapter timestamps are in correct order");

    if (c.issues.size() == before)
        c.log(std::format("✅ Processed chapters correctly merged ({} chapter(s) verified).", atoms.size()));
}

} // namespace

void check_chapters(Check &c) {
    // whose chapters, when the set-up asked for other than Source 1's: a fallback and a first chapter put
    // back at 0 are both worth a look
    if (const auto &asked = c.job.chapter_source) {
        if (asked->requested != asked->actual) {
            std::string message = std::format("Chapter donor '{}' fell back to '{}' (reason: {})", asked->requested,
                                              asked->actual, asked->reason.empty() ? "unknown" : asked->reason);
            c.track(message);
            c.remark("[WARNING] " + message);
        } else if (asked->requested == "None") {
            c.log("  ✓ Chapters intentionally suppressed (chapter_source = None).");
        } else {
            c.log(std::format("  ✓ Chapter donor '{}' was honored as requested.", asked->requested));
        }
        if (asked->pinned_from) {
            std::string message =
                std::format("Chapter 1 from donor '{}' was pinned to 00:00:00 (would have been at {:+.3f}ms after "
                            "donor offset). Verify that the first chapter cut still lines up with the intended scene.",
                            asked->requested, static_cast<double>(asked->pinned_from->value) / 1'000'000.0);
            c.track(message);
            c.remark("[WARNING] " + message);
        }
    }

    const std::string *source1 = c.source_file("Source 1");
    if (!source1) {
        c.log("✅ No Source 1 file to check for chapters.");
        return;
    }
    const std::optional<std::string> source_xml = chapters_of(c, *source1);
    const std::optional<std::string> final_xml = chapters_of(c, c.output);

    if (c.job.chapters_xml && !c.job.chapters_xml->empty()) {
        c.log("  → Chapter processing was enabled");
        processed(c, final_xml);
        return;
    }
    // no chapter file was made: the output is held against Source 1's own chapters
    c.log("  → Chapter processing was not enabled");
    if (!source_xml && !final_xml) {
        c.log("✅ No chapters in source or final file (as expected).");
    } else if (!source_xml) {
        c.log(std::format("[INFO] Final file has {} chapter(s) (none in source).", count_atoms(*final_xml)));
    } else if (!final_xml) {
        c.report("Source file had chapters but they are MISSING from the final file");
    } else if (const size_t source_count = count_atoms(*source_xml), final_count = count_atoms(*final_xml);
               source_count != final_count) {
        c.report(std::format("Chapter count mismatch! Source: {}, Final: {}", source_count, final_count));
    } else {
        c.log(std::format("✅ Chapters preserved successfully ({} chapter(s) found).", final_count));
    }
}

} // namespace vsg::audit
