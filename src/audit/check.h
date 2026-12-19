// What the audit's checks share (not part of the module's interface): a
// tool's JSON answer read the way the Python code reads it, the answers kept
// for the whole audit, and what one check writes to (its lines, its issues).

#ifndef VSG_AUDIT_CHECK_H
#define VSG_AUDIT_CHECK_H

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <json.hpp>

#include "audit/audit.h"

namespace vsg::audit {

// (ordered: a value that is printed whole keeps the order its file had)
using json = nlohmann::ordered_json;

// ---- a JSON value as Python has it ----
// dict.get(key): the value, or nothing when the key is not there or `in` is
// no dict. A JSON null is Python's None, which .get() of a missing key gives
// too: both are "nothing" here.
const json *get(const json *in, std::string_view key);
inline const json *get(const json &in, std::string_view key) {
    return get(&in, key);
}
// The list at `key`, or an empty one (Python's `.get(key, [])`).
const json &list_at(const json *in, std::string_view key);
// Python's truth of a value (nothing, false, 0, "", [], {} are false).
bool truthy(const json *value);
// `a != b` for two values (nothing equals nothing and JSON null).
bool differ(const json *a, const json *b);
// str(value), as an f-string writes it: a text as it is, None, True, a
// number as Python prints it, a list or dict as their repr.
std::string py_str(const json *value);
// repr(value): a text in quotes.
std::string py_repr(const json *value);
// A text value, or `otherwise` when the key is missing (`.get(key, "x")`);
// a value that is no text is written as str() writes it.
std::string text_or(const json *in, std::string_view key, std::string_view otherwise);
// f"{n:,}"
std::string with_commas(int64_t n);

// ---- the answers of mkvmerge -J and ffprobe, asked once per file ----
// (BaseAuditor._get_metadata: the two caches every check shares)
class Metadata {
  public:
    Metadata(const Tools &tools, const Log &log) : tools_(tools), log_(log) {}
    // Nothing when the tool failed or its answer is no JSON.
    const json *mkvmerge(const std::string &file);
    // ffprobe's streams and format; with a longer look into the file when one
    // of its tracks starts later than 5 seconds.
    const json *ffprobe(const std::string &file);
    // A tool run for a check's own question (its answer is not kept).
    std::optional<std::string> run(const std::string &tool, const std::vector<std::string> &args) const {
        return tools_.run(tool, args);
    }
    const Tools &tools() const { return tools_; }
    bool stopped() const { return tools_.cancel && tools_.cancel->load(); }

  private:
    const Tools &tools_;
    const Log &log_;
    std::map<std::string, std::unique_ptr<json>> mkvmerge_, ffprobe_; // a null pointer: asked, no answer
};

// A tool's answer as JSON; nothing when it is none (`log` gets the Python
// app's line for that).
std::optional<json> parse_answer(const std::optional<std::string> &printed, std::string_view tool, const Log &log);

// ---- one check as it runs ----
struct Check {
    const Job &job;
    const std::string &output;   // the output file
    const json &output_mkvmerge; // what mkvmerge -J lists of it
    const json *output_ffprobe;  // what ffprobe lists of it, when it gave an answer
    Metadata &metadata;          // of the sources
    const Log &log_to;
    std::string name; // the check's short name, on its issues
    std::vector<Issue> issues;
    std::vector<SteppingNote> stepping_notes; // (the stepping check's)
    int64_t damaged = 0;                      // (the content check's) tracks found different from what went in

    void log(std::string text) const { log_to({Line::Kind::Plain, false, std::move(text)}); }
    // A "[WARNING] ..." line that is no issue.
    void remark(std::string text) const { log_to({Line::Kind::Remark, false, std::move(text)}); }
    // Logs the finding and counts it (BaseAuditor._report).
    void report(std::string message, bool error = false);
    // Counts a finding whose lines are already logged (BaseAuditor._track_issue).
    void track(std::string message) { issues.push_back({name, "warning", std::move(message)}); }

    // The file of a source by its name; nothing when the job has no such source.
    const std::string *source_file(const std::string &source) const;
    // What mkvmerge should have been told to move a track by (BaseAuditor._calculate_expected_delay).
    double expected_delay(const mux::PlanItem &item) const;
};

// mkvmerge's codec id against ffprobe's codec name (BaseAuditor._codecs_match).
bool codecs_match(const std::string &mkv_codec, const std::string &ffprobe_codec);
// A plan item's name for a message: the track's own, or "Track <n>".
std::string name_or_track(const mux::PlanItem &item, int64_t n);
// The place of the audio track `track_id` among a file's audio tracks, as
// mkvmerge lists them (ffprobe counts its audio streams the same way).
std::optional<size_t> audio_place(const json *mkvmerge, int64_t track_id);
// The stream of the output that an audio item of the plan became: the n-th
// audio stream for the n-th audio item (the first item equal to this one).
const json *output_audio_stream(const Check &check, const mux::PlanItem &item);

// ---- the checks (one function each; track_checks.cpp, video_checks.cpp,
// audio_checks.cpp, subtitle_checks.cpp) ----
void check_track_flags(Check &c);
void check_stepping_correction(Check &c);
void check_video_metadata(Check &c);
void check_dolby_vision(Check &c);
void check_object_audio(Check &c);
void check_codec_integrity(Check &c);
void check_flac_conversion(Check &c);
void check_audio_channels(Check &c);
void check_audio_quality(Check &c);
void check_drift(Check &c);
void check_stepping_separated(Check &c);
void check_global_shift(Check &c);
void check_subtitle_duration(Check &c);
void check_frame_locked(Check &c);
void check_frame_audit(Check &c);
void check_bitmap_timing(Check &c);
void check_subtitle_clamping(Check &c);
void check_track_order(Check &c);
void check_language_tags(Check &c);
void check_track_names(Check &c);
void check_attachments(Check &c);
// (sync_checks.cpp, match_checks.cpp, chapter_checks.cpp, passthrough_check.cpp, subtitle_file_checks.cpp)
void check_audio_sync(Check &c);
void check_audio_duration(Check &c);
void check_sliding_confidence(Check &c);
void check_chapters(Check &c);
void check_audio_passthrough(Check &c);
void check_subtitle_formats(Check &c);
void check_subtitle_bars(Check &c);
// (content_check.cpp: the app's own, run after the others when the job asks for it)
void check_track_content(Check &c);

} // namespace vsg::audit

#endif
