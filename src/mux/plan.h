// The merge plan: the tracks that go into the output file, in order, with
// everything mkvmerge has to be told about each one. This is the mux module's
// plain-data input; the steps before it fill it in (extraction, audio
// processing, subtitle work), and nothing here knows about jobs or steps.
//
// Port of the Python app's Track / StreamProps / PlanItem / Delays / MergePlan
// (python/vsg_core/models/media.py, jobs.py), holding the fields the options
// builder reads. Fields of PlanItem that only other steps use are added to
// this struct by the port of those steps.

#ifndef VSG_MUX_PLAN_H
#define VSG_MUX_PLAN_H

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/types.h"

namespace vsg::mux {

enum class TrackType { Video, Audio, Subtitles };

// The name the Python app and mkvmerge use: "video", "audio", "subtitles".
std::string_view track_type_name(TrackType type);

struct Track {
    std::string source; // "Source 1", "Source 2", ..., or "External"
    int64_t id = 0;     // mkvmerge track id in its container
    TrackType type = TrackType::Video;
    std::string codec_id;     // Matroska codec id ("A_AC3")
    std::string lang = "und"; // empty counts as "und"
    std::string name;
    bool operator==(const Track &) const = default;
};

struct PlanItem {
    Track track;
    // The file this track is muxed from. Absent is an error at mux time.
    std::optional<std::string> extracted_path;
    // The file as it was taken out, when the audio step put another in its
    // place (a FLAC, a cut file).
    std::optional<std::string> original_extracted_path;
    // The audio step made this track a FLAC (codec_id is then "A_FLAC").
    bool flac_converted = false;
    bool is_default = false;
    bool is_forced_display = false;
    bool apply_track_name = false;
    // A kept original of a track that was also corrected or converted; placed
    // after the last track of its type.
    bool is_preserved = false;
    // The track's whole delay is already in its samples (the FLAC finisher):
    // mkvmerge must apply none.
    bool delay_baked = false;
    // A stepped source's track with every part put right (a FLAC, its codec
    // id written "FLAC" as the Python job writes it).
    bool is_corrected = false;
    // A track the app cut in its own codec: the delay mkvmerge uses instead of
    // the analysis delay.
    std::optional<Ms> mux_sync;
    bool dialnorm_removed = false; // the app already removed it
    bool keep_dialnorm = false;    // E-AC-3 Atmos: never edited
    // Source 1 audio keeps its own container delay. A measured value: it can
    // carry a fraction and is rounded when the delay is worked out.
    double container_delay_ms = 0;
    std::string custom_lang;  // empty: the track's own language
    std::string custom_name;  // empty: see apply_track_name
    std::string aspect_ratio; // video only; empty: none given ("109:60")
    // External subtitles: the source whose delay they take.
    std::optional<std::string> sync_to;
    // The delay is already in the subtitle file's timestamps.
    bool stepping_adjusted = false;
    bool frame_adjusted = false;

    // ---- what the steps before the merge read (the options do not) ----
    // ticked on the row
    bool perform_ocr = false;
    bool convert_to_ass = false;
    bool convert_to_flac = false;
    bool rescale = false;
    double size_multiplier = 1.0;
    // the style editor's records, each as the layout holds it (JSON; empty for none)
    std::string style_patch, font_replacements, filter_config, script_edits;
    // a track made of another's lines (a signs track): the track it is made of
    bool is_generated = false;
    std::optional<int64_t> source_track_id;
    std::vector<std::string> original_style_list;

    // ---- what the subtitle step records for the final audit ----
    // The track went through its sync mode and the sync gave a result (the
    // Python app's framelocked_stats, which every sync fills in).
    bool sync_recorded = false;
    // Lines the sync moved to before 0: they are written at 0.
    struct ClampedToZero {
        int64_t events = 0;
        // What the Python job notes as the delay: a figure its sync results
        // do not carry, so it is always 0.
        double delay_ms = 0;
        double min_time_ms = 0, max_time_ms = 0; // the earliest and the latest of those starts
        bool operator==(const ClampedToZero &) const = default;
    };
    std::optional<ClampedToZero> clamped_to_zero;

    // Where the rescale put the subtitle source's picture on Source 1's, as
    // (x0, y0, x1, y1) in Source 1's stored pixels, when it added black bars
    // of a pixel or more (the two pictures differ in shape).
    std::optional<std::array<double, 4>> rescale_picture;
    // A track read by OCR: the pixel check's counts, by name ("paddle_empty",
    // "paddle_empty_recovered", "outside", ...); empty when none were kept.
    std::vector<std::pair<std::string, int64_t>> pixel_verification;

    // Two rows that hold the same (the final audit looks a row up by what it holds).
    bool operator==(const PlanItem &) const = default;
};

struct Delays {
    // Per source, from the analysis; the global shift is already included.
    // Whole milliseconds in practice, but measured values: rounded when used.
    std::map<std::string, double> source_delays_ms;
    // The same before rounding; only reported (the audit trail).
    std::map<std::string, double> raw_source_delays_ms;
    Ms global_shift{0};
};

struct MergePlan {
    std::vector<PlanItem> items;
    Delays delays;
    std::optional<std::string> chapters_xml;
    std::vector<std::string> attachments;
    // Per source, for subtitles only, when a sync mode worked out its own
    // delay (video-verified). Takes the place of the source delay.
    std::map<std::string, double> subtitle_delays_ms;
};

} // namespace vsg::mux

#endif
