// A source's chapters made ready for the output: the chapter file mkvextract
// writes is read, its times moved onto the output's timeline, optionally
// snapped to Source 1's keyframes, tidied up (sorted, doubles dropped, each
// chapter ending where the next begins), optionally renamed "Chapter NN",
// and written again for mkvmerge.
//
// Port of the Python app's vsg_core/chapters/process.py (process_chapters and
// what it calls) and keyframes.py (what ffprobe's answers are read as). The
// log lines are the Python app's.
//
// Not carried over: a chapter file with an XML namespace (mkvextract writes
// none; the Python code's handling of one builds wrong element names), a
// file that is not well-formed (the Python reader goes on past faults; here
// it is an error, and the job goes on without chapters), comments inside the
// document (kept by the Python writer, dropped here; mkvextract writes one,
// before the root, which is kept).

#ifndef VSG_MUX_CHAPTERS_H
#define VSG_MUX_CHAPTERS_H

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "base/types.h"

namespace vsg::mux {

// "HH:MM:SS.fffffffff" (any number of fraction digits, cut or filled to nine)
// as nanoseconds. Fails with ChaptersInvalid for what is no such time.
Result<Ns> parse_chapter_time(std::string_view text);
// Nanoseconds as "HH:MM:SS.fffffffff"; a time before 0 is written as 0.
std::string chapter_time(Ns ns);
// For the log: "00:01:31.074.316.666" (milli-, micro- and nanoseconds apart).
std::string chapter_time_for_log(Ns ns);
// A difference for the log, in the unit that fits: "0ns", "+123ns",
// "-12.345µs", "+41.708ms".
std::string chapter_delta_for_log(Ns delta);

// A video's keyframe times as its file stores them, and the unit it stores
// times in (1,000,000 ns for a Matroska file with the usual time scale);
// no unit when it is no whole number of nanoseconds.
struct KeyframeTimes {
    std::vector<Ns> times; // rising
    std::optional<int64_t> unit_ns;
};

// ffprobe's answer to -select_streams v:0 -show_entries
// packet=pts,flags:stream=time_base -of json. Nothing when it lists no
// keyframe or is not that JSON; `log` gets the Python app's lines.
std::optional<KeyframeTimes> parse_keyframes(std::string_view ffprobe_json, std::vector<std::string> &log);
// ffprobe's answer to -show_entries format=duration -of json, as nanoseconds.
std::optional<Ns> parse_format_duration(std::string_view ffprobe_json, std::vector<std::string> &log);

struct ChapterSettings {
    bool snap = false;                  // snap_chapters
    std::string snap_mode = "previous"; // "previous": the keyframe before; anything else: the nearest
    int64_t snap_threshold_ms = 250;    // a keyframe further away than this is not snapped to
    bool snap_starts_only = true;       // only the starts are snapped
    bool rename = false;                // rename_chapters
};

struct ChapterWork {
    ChapterSettings settings;
    // The global shift: what mkvmerge moves the video by. Applied after the
    // snap, so that a chapter on a keyframe stays on it in the output.
    Ms shift{0};
    // Chapters of another source than Source 1: what moves that source's
    // times onto Source 1's (applied first, before the snap).
    Ns donor_offset{0};
    // The first chapter in time, when it stood at 0 in the donor, is put
    // back at 0 after the donor's offset (a first chapter marks the start).
    bool pin_first_to_zero = false;
    // Asked for when they are needed, at the place the Python code asks:
    // Source 1's keyframes (only with snap on), and its length. Both run a
    // tool and log.
    std::function<std::optional<KeyframeTimes>()> keyframes;
    std::function<std::optional<Ns>()> duration;
    std::function<void(const std::string &)> log;
};

struct ChaptersDone {
    std::string xml; // the file for mkvmerge
    // The first chapter was put back at 0, from this time.
    std::optional<Ns> pinned_from;
};

// xml: what `mkvextract <file> chapters -` printed (a byte order mark at its
// start is passed over). Fails with ChaptersInvalid when it is no XML or a
// time in it is no time.
Result<ChaptersDone> process_chapters(std::string_view xml, const ChapterWork &work);

} // namespace vsg::mux

#endif
