// A subtitle track in memory: everything an ASS, SRT or WebVTT file holds,
// kept so that the file can be written again with nothing lost. Port of the
// Python app's python/vsg_core/subtitles/data.py (the container and its
// plain operations; what sync, stepping and style changes do to it lives
// with those pieces).
//
// A file is read once, changed by the steps of a job, and written once.
// Times are kept as milliseconds with a fraction, as the Python app keeps
// them (floats): the steps move them by amounts that are not whole
// milliseconds, and the one rounding to what the file format can hold is
// made when the file is written.

#ifndef VSG_SUBTITLES_DATA_H
#define VSG_SUBTITLES_DATA_H

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace vsg::subtitles {

// What sync did to one line: where it was before, how far each end moved.
struct SyncRecord {
    double original_start_ms = 0.0;
    double original_end_ms = 0.0;
    double start_adjustment_ms = 0.0;
    double end_adjustment_ms = 0.0;
    bool snapped_to_frame = false;             // the move came from frame alignment
    std::optional<int64_t> target_frame_start; // the frame, when one is known
    std::optional<int64_t> target_frame_end;
};

// What stepping correction did to one line.
struct SteppingRecord {
    double original_start_ms = 0.0;
    double original_end_ms = 0.0;
    std::optional<int64_t> segment_index; // which segment of the edit list it fell into
    double adjustment_ms = 0.0;
};

// What OCR knows of one line that came from a picture (the Python app's
// OCREventData): which picture, how sure the reading was, the text before
// the fix-ups and what they did, where the text stood on the frame.
struct OcrRecord {
    int64_t index = 0;       // the picture's number in its track
    std::string image;       // the picture's file in the debug folder ("sub_0000.png")
    double confidence = 0.0; // 0 to 100
    std::string raw_text;
    std::vector<std::pair<std::string, int64_t>> fixes_applied; // by name, how many times
    std::vector<std::string> unknown_words;
    int64_t x = 0; // the text's box on the frame
    int64_t y = 0;
    int64_t width = 0;
    int64_t height = 0;
    int64_t frame_width = 0;
    int64_t frame_height = 0;
    bool is_forced = false;
    std::vector<std::vector<int64_t>> subtitle_colors; // each line's colour (R, G, B), when kept
    std::vector<int64_t> dominant_color;
};

// A word no word list knows, across a whole track.
struct OcrUnknownWord {
    std::string word;
    int64_t first_seen_index = 0;
    int64_t occurrences = 0;
};

// What OCR knows of a whole track (the Python app's OCRMetadata).
struct OcrMetadata {
    std::string engine = "easyocr";
    std::string language = "eng";
    std::string source_format = "vobsub"; // "vobsub", "pgs"
    std::string source_file;
    std::vector<int64_t> source_resolution = {0, 0};
    std::vector<std::vector<int64_t>> master_palette;
    int64_t total_subtitles = 0;
    int64_t successful = 0;
    int64_t failed = 0;
    double average_confidence = 0.0;
    double min_confidence = 0.0;
    double max_confidence = 0.0;
    int64_t total_fixes_applied = 0;
    int64_t positioned_subtitles = 0;
    std::vector<std::pair<std::string, int64_t>> fixes_by_type;
    std::vector<OcrUnknownWord> unknown_words;
    std::vector<std::pair<std::string, int64_t>> pixel_verification; // the pixel check's counts, by name
};

// A value of an operation's record or result (the Python app keeps these in
// dictionaries): nothing, a truth value, a whole number, a number, a text, a
// list of values, or named values in the order they were given.
struct Value;
using ValueList = std::vector<Value>;
using Fields = std::vector<std::pair<std::string, Value>>;
struct Value : std::variant<std::nullptr_t, bool, int64_t, double, std::string, ValueList, Fields> {
    using variant::variant;
    // (a text given as a literal is a text, not a truth value)
    Value(const char *text) : variant(std::string(text)) {}
    Value(int whole) : variant(static_cast<int64_t>(whole)) {}
};

// One operation applied to a track, kept with the track.
struct OperationRecord {
    std::string operation; // "sync", "stepping", "style_patch", ...
    std::string timestamp; // when, as the system's clock had it (ISO 8601)
    Fields parameters;
    int64_t events_affected = 0;
    int64_t styles_affected = 0;
    std::string summary;
};

// What applying an operation gave.
struct OperationResult {
    bool success = false;
    std::string operation;
    int64_t events_affected = 0;
    int64_t styles_affected = 0;
    std::string summary;
    Fields details;
    std::optional<std::string> error;
};

// A style of an ASS file, its 23 fields in the order of the usual Format line.
struct Style {
    std::string name;
    std::string fontname = "Arial";
    double fontsize = 48.0;
    std::string primary_color = "&H00FFFFFF"; // &HAABBGGRR
    std::string secondary_color = "&H000000FF";
    std::string outline_color = "&H00000000";
    std::string back_color = "&H00000000";
    int64_t bold = 0; // -1: on, 0: off
    int64_t italic = 0;
    int64_t underline = 0;
    int64_t strike_out = 0;
    double scale_x = 100.0;
    double scale_y = 100.0;
    double spacing = 0.0;
    double angle = 0.0;
    int64_t border_style = 1; // 1: outline and shadow, 3: opaque box
    double outline = 2.0;
    double shadow = 2.0;
    int64_t alignment = 2; // as on the number pad, 1 to 9
    int64_t margin_l = 10;
    int64_t margin_r = 10;
    int64_t margin_v = 10;
    int64_t encoding = 1;
    std::optional<std::string> original_line; // the line it was read from
};

// One line of dialogue, or a comment line.
struct Event {
    double start_ms = 0.0;
    double end_ms = 0.0;
    std::string text;
    std::string style = "Default";
    int64_t layer = 0;
    std::string name; // the Actor field
    int64_t margin_l = 0;
    int64_t margin_r = 0;
    int64_t margin_v = 0;
    std::string effect;
    bool is_comment = false;
    std::vector<int64_t> extradata_ids;    // Aegisub's extradata this line refers to
    std::optional<int64_t> original_index; // its place in the file it was read from
    std::optional<int64_t> srt_index;      // its number, when read from an SRT file
    std::optional<std::string> original_line;
    // Filled by the steps that move the line:
    std::optional<SyncRecord> sync;
    std::optional<SteppingRecord> stepping;
    std::optional<OcrRecord> ocr; // of a line that came from a picture

    double duration_ms() const { return end_ms - start_ms; }
};

// A font or a picture carried inside an ASS file, as its lines of text.
struct Embedded {
    std::string name;
    std::string data; // the lines, joined by "\n"
};

// One entry of [Script Info]: "Key: Value", or the section's comment lines,
// which the Python app gathers into one entry at the place of the first.
struct InfoEntry {
    std::string key;
    std::string value;
    std::vector<std::string> comments;
    bool is_comments = false;
};

struct Data {
    std::string source_path;
    std::string source_format = "ass"; // "ass", "ssa", "srt", "vtt", "ocr"
    // The file is written as UTF-8, with a byte order mark when has_bom is
    // set. A file that was read has "utf-8-sig" and a mark here whatever it
    // was in, as the Python app records for every UTF-8 file.
    std::string encoding = "utf-8";
    bool has_bom = false;
    // What the file that was read was really in (subtitles/detect.h).
    std::string source_encoding; // the Encoding Standard's name; empty for data not read from a file
    std::string source_found_by; // "mark", "pattern", "utf-8", "detector", "fallback"
    bool source_had_mark = false;
    int64_t source_replaced = 0; // bytes that were no text in that encoding
    std::string source_detector; // the detector's own answer, when it was asked

    std::vector<InfoEntry> script_info;                               // in the file's order
    std::vector<std::pair<std::string, std::string>> aegisub_garbage; // [Aegisub Project Garbage], in order
    std::vector<std::string> aegisub_extradata;                       // [Aegisub Extradata], its lines
    // sections the app does not know, each with its lines as they were
    std::vector<std::pair<std::string, std::vector<std::string>>> custom_sections;
    std::vector<std::string> section_order; // the sections as the file had them
    std::vector<std::string> header_lines;  // what stood before the first section

    std::vector<Style> styles; // in order; a name appears once
    std::vector<std::string> styles_format;
    std::vector<Event> events;
    std::vector<std::string> events_format;
    std::vector<Embedded> fonts;
    std::vector<Embedded> graphics;
    std::vector<OperationRecord> operations; // what was done to the track, in order
    std::optional<OcrMetadata> ocr_metadata; // of a track that came from pictures

    Data(); // with the usual Format lines

    // The style of that name, or nothing.
    const Style *style(const std::string &name) const;
    // styles[name] = style: replaces the one of that name where it stands, or adds it at the end.
    void set_style(Style style);
    // The value of a [Script Info] key, or nothing.
    const std::string *info(const std::string &key) const;
    // script_info[key] = value: replaces the value where the key stands, or adds the key at the end.
    void set_info(const std::string &key, std::string value);

    // How many dialogue lines (comments left out) use each style, in the order the styles first appear.
    std::vector<std::pair<std::string, int64_t>> style_counts() const;
    // The earliest start and the latest end of all events; 0 and 0 without any.
    std::pair<double, double> timing_range() const;
    // What looks wrong: an end not after its start, a start before 0, a style that is not defined.
    std::vector<std::string> validate() const;
    // By start time, then by layer; lines equal in both keep their order.
    void sort_events_by_time();
    // Removes the events at these places (a place named twice removes two; one that is not there is passed over).
    // Returns how many places were named.
    int64_t remove_events(std::vector<int64_t> indices);
    // Removes every event of that style; how many went.
    int64_t remove_events_by_style(const std::string &style);
    // Moves every event by that many milliseconds; no time goes below 0.
    void shift_timing(double offset_ms);
    // Removes events that repeat an earlier one's start, end and text; how many went.
    int64_t remove_overlapping_events();
};

// An ASS time ("H:MM:SS.cc") in milliseconds; 0 for text that is not one.
// As the Python app reads it: whatever follows the point is taken as a count
// of centiseconds, so "0:00:01.5" is 1,050 ms and "0:00:01.500" is 6,000 ms.
double parse_ass_time(const std::string &text);

// A number as an ASS style holds it: "48" for 48.0, "48.5" for 48.5. Empty for a number that is not finite.
std::optional<std::string> format_number(double value);

} // namespace vsg::subtitles

#endif
