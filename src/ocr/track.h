// A whole image subtitle track turned into text: every subtitle's picture
// read (reading.h), its lines put through the fix-ups (postprocess.h), the
// report and the debug folder filled (record.h), and the results made into
// a track (output.h).
//
// Port of OCRPipeline.process and of the loop of _process_subtitles_vlm
// (python/vsg_core/subtitles/ocr/pipeline.py), from "Found N subtitles" on;
// reading the track's file comes before (src/subtitles/vobsub.h, pgs.h) and
// writing the track's files after, both the caller's.
//
// The model is handed in as two questions about a picture. What it answered
// for every subtitle is given back, and a run can be made from such answers
// instead of asking the model: the same track comes out, which is how a run
// is compared with the Python app's on any machine.

#ifndef VSG_OCR_TRACK_H
#define VSG_OCR_TRACK_H

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/error.h"
#include "ocr/note.h"
#include "ocr/postprocess.h"
#include "ocr/reading.h"
#include "subtitles/data.h"
#include "subtitles/image_subs.h"

namespace vsg::ocr {

// What the model said about one subtitle's picture: its lines with boxes,
// and, when it was asked a second time, the text alone. Nothing where a
// question was not asked.
struct TrackAnswer {
    std::optional<std::string> spotting;
    std::optional<std::string> text_only;
};

struct TrackJob {
    std::string input_path;  // the track's file as it was given: goes into the report and the track
    std::string output_path; // where the subtitle file will be written: goes into the report
    std::string language = "eng";
    std::string engine_name = "paddleocr-vl-native";
    std::string config_dir; // the OCR folder (rules, word lists, Subtitle Edit's lists)
    std::string logs_dir;   // the report goes here
    std::string debug_dir;  // the debug folder is made here
    std::string fonts_dir;  // where the OCR font's file is looked for
    std::string timestamp;  // "20261201_120000": part of the report's and the debug folder's names
    std::string started;    // "2026-12-01T12:00:00.123456": the report's own time

    PostProcessConfig fixups;
    KeepColours keep;              // Blu-ray lines that keep their colour, by zone
    double font_size_ratio = 5.80; // the font size in percent of the picture's height
    std::string font_name;         // empty: the default name, no font file measured
    bool generate_report = true;
    bool debug_output = false;
    bool save_object_crops = false; // a Blu-ray subtitle's objects as pictures in the debug folder

    // Answers to use in place of the model, by subtitle number.
    const std::map<int64_t, TrackAnswer> *replay = nullptr;
};

struct TrackCallbacks {
    // A line of progress as the Python app words it, and how far the run is (0 to 1).
    std::function<void(const std::string &message, double progress)> progress;
    // Something to log (a rule left out, a font not found).
    std::function<void(const Note &)> note;
    std::function<bool()> cancelled;
};

struct TrackOutcome {
    subtitles::Data track;
    int64_t subtitle_count = 0;
    int64_t result_count = 0; // events before repeats are merged
    double seconds = 0;
    std::string report_path;  // empty when no report was written
    std::string summary_json; // the report's short form
    std::string debug_dir;    // empty when no debug folder was written
    std::vector<std::pair<std::string, int64_t>> verification_counts, grouping_counts;
    int64_t sized_lines = 0; // positioned lines given a size from their disc box
    double average_confidence = 0;
    int64_t total_fixes = 0;
    int64_t unknown_words = 0;
    std::map<int64_t, TrackAnswer> answers; // what the model (or the replay) said, by subtitle number
};

// The language name the track and the report carry for a three-letter code ("chi" is "chi_sim"; most are themselves).
std::string ocr_language(const std::string &code);

// The font size a track read from pictures of this height gets: the ratio, in percent, of the height (a half
// goes to the even neighbour, as in the Python app).
int64_t font_size_for(int64_t picture_height, double ratio_percent);

// The OCR font for a job's Source 1 of this size: `sd_font` when it is set and the picture is under 1080 lines
// and under 1920 wide (a DVD, an SD Blu-ray; a cropped 1920x800 encode is not small), else `font`. Only the
// output's picture counts, not the picture the subtitles were read from.
const std::string &font_for_source1(int64_t width, int64_t height, const std::string &font, const std::string &sd_font);

Result<TrackOutcome> run_track(const subtitles::ImageParse &parsed, const TrackJob &job, const Recogniser &recogniser,
                               const TrackCallbacks &callbacks);

// Answers as a JSON file ({"answers": [{"index": 0, "spotting": "...", "text_only": null}, ...]}), written and read.
Result<void> save_answers(const std::map<int64_t, TrackAnswer> &answers, const std::string &path);
Result<std::map<int64_t, TrackAnswer>> load_answers(const std::string &path);

} // namespace vsg::ocr

#endif
