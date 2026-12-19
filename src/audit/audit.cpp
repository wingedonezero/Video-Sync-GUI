// The audit's frame: the output read back, the plan put in the output's
// order, the checks run one after another, the closing count. And what the
// checks share: a tool's JSON read as the Python code reads it, the answers
// kept per file, the delay a track should have got.
//
// Port of the Python app's postprocess/final_auditor.py (FinalAuditor) and
// postprocess/auditors/base.py (BaseAuditor).

#include "audit/audit.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "audit/check.h"
#include "base/pytext.h"

namespace vsg::audit {

// ---------------------------------------------------------------- JSON as Python has it

const json *get(const json *in, std::string_view key) {
    if (!in || !in->is_object()) return nullptr;
    const auto found = in->find(key);
    if (found == in->end() || found->is_null()) return nullptr;
    return &*found;
}

const json &list_at(const json *in, std::string_view key) {
    static const json kNone = json::array();
    const json *found = get(in, key);
    return found && found->is_array() ? *found : kNone;
}

bool truthy(const json *value) {
    if (!value) return false;
    switch (value->type()) {
    case json::value_t::null: return false;
    case json::value_t::boolean: return value->get<bool>();
    case json::value_t::number_integer: return value->get<int64_t>() != 0;
    case json::value_t::number_unsigned: return value->get<uint64_t>() != 0;
    case json::value_t::number_float: return value->get<double>() != 0.0;
    case json::value_t::string: return !value->get_ref<const std::string &>().empty();
    case json::value_t::array:
    case json::value_t::object: return !value->empty();
    default: return true;
    }
}

bool differ(const json *a, const json *b) {
    const bool none_a = !a || a->is_null(), none_b = !b || b->is_null();
    if (none_a || none_b) return none_a != none_b;
    return *a != *b;
}

std::string py_repr(const json *value) {
    if (!value) return "None";
    switch (value->type()) {
    case json::value_t::null: return "None";
    case json::value_t::boolean: return value->get<bool>() ? "True" : "False";
    case json::value_t::number_integer: return std::to_string(value->get<int64_t>());
    case json::value_t::number_unsigned: return std::to_string(value->get<uint64_t>());
    case json::value_t::number_float: return py::repr_float(value->get<double>());
    case json::value_t::string: return py::repr_str(value->get_ref<const std::string &>());
    case json::value_t::array: {
        std::string out = "[";
        for (const json &one : *value) {
            if (out.size() > 1) out += ", ";
            out += py_repr(&one);
        }
        return out + "]";
    }
    case json::value_t::object: {
        std::string out = "{";
        for (const auto &[key, one] : value->items()) {
            if (out.size() > 1) out += ", ";
            out += py::repr_str(key) + ": " + py_repr(&one);
        }
        return out + "}";
    }
    default: return "None";
    }
}

std::string py_str(const json *value) {
    if (value && value->is_string()) return value->get<std::string>();
    return py_repr(value);
}

std::string text_or(const json *in, std::string_view key, std::string_view otherwise) {
    if (!in || !in->is_object()) return std::string(otherwise);
    const auto found = in->find(key);
    if (found == in->end()) return std::string(otherwise);
    return py_str(&*found);
}

std::string with_commas(int64_t n) {
    std::string digits = std::to_string(n < 0 ? -n : n), out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return n < 0 ? "-" + out : out;
}

// ---------------------------------------------------------------- the tools' answers

std::optional<json> parse_answer(const std::optional<std::string> &printed, std::string_view tool, const Log &log) {
    if (!printed || printed->empty()) return std::nullopt;
    json parsed = json::parse(*printed, nullptr, false);
    if (parsed.is_discarded()) {
        // (the Python line ends in its JSON reader's own words for the fault)
        log({Line::Kind::Remark, true, std::format("[ERROR] Failed to get {} metadata: the answer is not JSON", tool)});
        return std::nullopt;
    }
    return parsed;
}

const json *Metadata::mkvmerge(const std::string &file) {
    if (const auto known = mkvmerge_.find(file); known != mkvmerge_.end()) return known->second.get();
    auto parsed = parse_answer(tools_.run("mkvmerge", {"-J", file}), "mkvmerge", log_);
    auto &kept = mkvmerge_[file];
    if (parsed) kept = std::make_unique<json>(std::move(*parsed));
    return kept.get();
}

const json *Metadata::ffprobe(const std::string &file) {
    if (const auto known = ffprobe_.find(file); known != ffprobe_.end()) return known->second.get();
    // a file whose tracks start late needs a longer look: its track list says whether one does
    const json *listed = nullptr;
    if (const auto known = mkvmerge_.find(file); known != mkvmerge_.end()) {
        listed = known->second.get();
    } else if (const auto printed = tools_.run("mkvmerge", {"-J", file}); printed && !printed->empty()) {
        // (an answer that is no JSON is passed over without a word here, and remembered as none)
        json parsed = json::parse(*printed, nullptr, false);
        auto &kept = mkvmerge_[file];
        if (!parsed.is_discarded()) kept = std::make_unique<json>(std::move(parsed));
        listed = kept.get();
    }
    double latest_ms = 0;
    for (const json &track : list_at(listed, "tracks")) {
        const json *start = get(get(track, "properties"), "minimum_timestamp");
        if (!truthy(start) || !start->is_number()) continue;
        latest_ms = std::max(latest_ms, start->get<double>() / 1'000'000);
    }
    std::vector<std::string> args{"-v", "quiet", "-print_format", "json"};
    if (latest_ms > 5000) {
        log_({Line::Kind::Plain, false,
              std::format("[INFO] Detected large timestamp offset ({:.0f}ms) in {}. Using enhanced ffprobe parameters.",
                          latest_ms, py::path_name(file))});
        args.insert(args.end(), {"-analyzeduration", "30000M", "-probesize", "100M"});
    }
    args.insert(args.end(), {"-show_streams", "-show_format", file});
    auto parsed = parse_answer(tools_.run("ffprobe", args), "ffprobe", log_);
    auto &kept = ffprobe_[file];
    if (parsed) kept = std::make_unique<json>(std::move(*parsed));
    return kept.get();
}

// ---------------------------------------------------------------- what a check uses

void Check::report(std::string message, bool error) {
    log_to({Line::Kind::Finding, error, (error ? "[ERROR] " : "[WARNING] ") + message});
    issues.push_back({name, error ? "error" : "warning", std::move(message)});
}

const std::string *Check::source_file(const std::string &source) const {
    for (const auto &[name_of, file] : job.sources)
        if (name_of == source) return file.empty() ? nullptr : &file;
    return nullptr;
}

namespace {

// The source whose delay a track takes: its own, or for a subtitle file from
// outside the one it is synced to (nothing: it is synced to none).
std::optional<std::string> sync_key(const mux::PlanItem &item) {
    if (item.track.source == "External") return item.sync_to;
    return item.track.source;
}

// The delay of the source a track takes its delay from (the dictionaries'
// `.get(key or "", 0)`).
double delay_of(const Job &job, const mux::PlanItem &item, bool rounded_subtitle_delay) {
    const std::optional<std::string> key = sync_key(item);
    if (item.track.type == mux::TrackType::Subtitles && key) {
        if (const auto own = job.subtitle_delays_ms.find(*key); own != job.subtitle_delays_ms.end())
            return rounded_subtitle_delay ? static_cast<double>(py::round_half_even(own->second)) : own->second;
    }
    if (!job.has_delays) return 0;
    const auto found = job.source_delays.find(key.value_or(""));
    return found == job.source_delays.end() ? 0.0 : static_cast<double>(found->second.value);
}

} // namespace

double Check::expected_delay(const mux::PlanItem &item) const {
    const double global_shift = job.has_delays ? static_cast<double>(job.global_shift.value) : 0.0;
    // the delay is in the FLAC's samples: mkvmerge was told none
    if (item.delay_baked) return 0.0;
    // cut by the app in its own codec: mkvmerge was told the remainder
    if (item.mux_sync) return static_cast<double>(item.mux_sync->value);
    // Source 1's audio and video keep their own container delay, plus the global shift
    if (item.track.source == "Source 1" && item.track.type != mux::TrackType::Subtitles)
        return item.container_delay_ms + global_shift;
    return delay_of(job, item, false);
}

bool codecs_match(const std::string &mkv_codec, const std::string &ffprobe_codec) {
    const std::string mkv = py::upper_ascii(mkv_codec), ffp = py::upper_ascii(ffprobe_codec);
    if (mkv == ffp) return true;
    static const std::map<std::string, std::string, std::less<>> kNames = {
        {"V_MPEGH/ISO/HEVC", "HEVC"},
        {"HEVC", "HEVC"},
        {"V_MPEG4/ISO/AVC", "H264"},
        {"H264", "H264"},
        {"V_MPEG2", "MPEG2"},
        {"MPEG2VIDEO", "MPEG2"},
        {"V_MPEG1", "MPEG1"},
        {"MPEG1VIDEO", "MPEG1"},
        {"V_VP9", "VP9"},
        {"VP9", "VP9"},
        {"V_AV1", "AV1"},
        {"AV1", "AV1"},
        {"A_AC3", "AC3"},
        {"AC3", "AC3"},
        {"A_EAC3", "EAC3"},
        {"EAC3", "EAC3"},
        {"A_DTS", "DTS"},
        {"DTS", "DTS"},
        {"A_TRUEHD", "TRUEHD"},
        {"TRUEHD", "TRUEHD"},
        {"A_FLAC", "FLAC"},
        {"FLAC", "FLAC"},
        {"A_AAC", "AAC"},
        {"AAC", "AAC"},
        {"A_OPUS", "OPUS"},
        {"OPUS", "OPUS"},
        {"A_VORBIS", "VORBIS"},
        {"VORBIS", "VORBIS"},
        {"S_HDMV/PGS", "PGS"},
        {"HDMV_PGS_SUBTITLE", "PGS"},
        {"S_TEXT/UTF8", "SRT"},
        {"SUBRIP", "SRT"},
        {"S_TEXT/ASS", "ASS"},
        {"ASS", "ASS"},
        {"S_TEXT/SSA", "SSA"},
        {"SSA", "SSA"},
        {"S_VOBSUB", "VOBSUB"},
        {"DVD_SUBTITLE", "VOBSUB"},
    };
    const auto named = [](const std::string &codec) {
        const auto found = kNames.find(codec);
        return found == kNames.end() ? codec : found->second;
    };
    if (named(mkv) == named(ffp)) return true;
    // every kind of PCM goes with every other
    return mkv.find("PCM") != std::string::npos && ffp.starts_with("PCM");
}

std::string name_or_track(const mux::PlanItem &item, int64_t n) {
    return item.track.name.empty() ? std::format("Track {}", n) : item.track.name;
}

std::optional<size_t> audio_place(const json *mkvmerge, int64_t track_id) {
    size_t place = 0;
    for (const json &track : list_at(mkvmerge, "tracks")) {
        const json *type = get(track, "type");
        if (!type || !type->is_string() || type->get_ref<const std::string &>() != "audio") continue;
        const json *id = get(track, "id");
        if (id && id->is_number_integer() && id->get<int64_t>() == track_id) return place;
        ++place;
    }
    return std::nullopt;
}

const json *output_audio_stream(const Check &check, const mux::PlanItem &item) {
    std::vector<const json *> streams;
    for (const json &stream : list_at(check.output_ffprobe, "streams")) {
        const json *type = get(stream, "codec_type");
        if (type && type->is_string() && type->get_ref<const std::string &>() == "audio") streams.push_back(&stream);
    }
    size_t place = 0;
    for (const mux::PlanItem &other : check.job.items) {
        if (other.track.type != mux::TrackType::Audio) continue;
        // (the plan's rows are compared by what they hold: of two rows that hold the same, the first is found)
        if (other == item && place < streams.size()) return streams[place];
        ++place;
    }
    return nullptr;
}

// ---------------------------------------------------------------- the checks, in their order

namespace {

struct Entry {
    CheckInfo info;
    const char *name;     // on its issues: the Python class's name without "Auditor"
    void (*run)(Check &); // null: not built
};

const std::vector<Entry> &table() {
    static const std::vector<Entry> kTable = {
        {{"Track Flags (Default/Forced)", true, false}, "TrackFlags", check_track_flags},
        {{"Video Core Metadata (HDR, 3D, Color)", true, true}, "VideoMetadata", check_video_metadata},
        {{"Dolby Vision Metadata", true, true}, "DolbyVision", check_dolby_vision},
        {{"Object-Based Audio (Atmos/DTS:X)", true, true}, "AudioObjectBased", check_object_audio},
        {{"Codec Integrity", true, true}, "CodecIntegrity", check_codec_integrity},
        {{"FLAC Conversion", true, false}, "FlacConversion", check_flac_conversion},
        {{"Audio Channel Layouts", true, true}, "AudioChannels", check_audio_channels},
        {{"Audio Quality Parameters", true, true}, "AudioQuality", check_audio_quality},
        {{"Drift Corrections", true, false}, "DriftCorrection", check_drift},
        {{"Stepping Correction Quality", true, false}, "SteppingCorrection", check_stepping_correction},
        {{"Stepping Detected in Source-Separated Sources", true, false}, "SteppingSeparated", check_stepping_separated},
        {{"Global Shift", true, false}, "GlobalShift", check_global_shift},
        {{"Audio Sync Delays", true, false}, "AudioSync", check_audio_sync},
        {{"Audio Cut in Its Codec (Passthrough)", true, false}, "AudioPassthrough", check_audio_passthrough},
        {{"Audio Duration vs Video", true, true}, "AudioDuration", check_audio_duration},
        {{"Subtitle Duration vs Video", true, false}, "SubtitleDuration", check_subtitle_duration},
        {{"Subtitle Formats", true, false}, "SubtitleFormats", check_subtitle_formats},
        {{"Rescaled Subtitles vs Black Bars", true, true}, "SubtitleBars", check_subtitle_bars},
        {{"Sliding-Window Verification Confidence", true, false}, "SlidingConfidence", check_sliding_confidence},
        {{"FrameLocked Subtitle Quality", true, false}, "FrameLocked", check_frame_locked},
        {{"Frame Alignment (Rounding Drift)", true, false}, "FrameAudit", check_frame_audit},
        {{"Bitmap Subtitle Timing (PGS/VobSub)", true, false}, "BitmapTiming", check_bitmap_timing},
        {{"Subtitle Timestamp Clamping", true, false}, "SubtitleClamping", check_subtitle_clamping},
        {{"Chapters", true, false}, "Chapters", check_chapters},
        {{"Track Order", true, false}, "TrackOrder", check_track_order},
        {{"Language Tags", true, false}, "LanguageTags", check_language_tags},
        {{"Track Names", true, false}, "TrackNames", check_track_names},
        {{"Attachments", true, false}, "Attachments", check_attachments},
    };
    return kTable;
}

// The plan in the order the output has its tracks: a kept original stands
// after the last track of its kind.
void sort_as_merged(std::vector<mux::PlanItem> &items) {
    std::vector<mux::PlanItem> placed, kept_audio, kept_subtitles;
    for (mux::PlanItem &item : items) {
        if (!item.is_preserved)
            placed.push_back(std::move(item));
        else if (item.track.type == mux::TrackType::Audio)
            kept_audio.push_back(std::move(item));
        else if (item.track.type == mux::TrackType::Subtitles)
            kept_subtitles.push_back(std::move(item));
        // (a kept original of another kind is in neither list and leaves the plan, as in the Python code)
    }
    const auto put_after_last = [&placed](std::vector<mux::PlanItem> &kept, mux::TrackType type) {
        if (kept.empty()) return;
        auto after = placed.end();
        for (auto it = placed.begin(); it != placed.end(); ++it)
            if (it->track.type == type) after = it + 1;
        placed.insert(after, std::make_move_iterator(kept.begin()), std::make_move_iterator(kept.end()));
    };
    put_after_last(kept_audio, mux::TrackType::Audio);
    put_after_last(kept_subtitles, mux::TrackType::Subtitles);
    items = std::move(placed);
}

} // namespace

const std::vector<CheckInfo> &checks() {
    static const std::vector<CheckInfo> kChecks = [] {
        std::vector<CheckInfo> out;
        for (const Entry &entry : table()) out.push_back(entry.info);
        return out;
    }();
    return kChecks;
}

Outcome final_audit(Job job, const std::string &output, const Tools &tools, const Log &log) {
    const auto say = [&log](std::string text) { log({Line::Kind::Plain, false, std::move(text)}); };
    Outcome outcome;
    say("========================================");
    say("=== POST-MERGE FINAL AUDIT STARTING ===");
    say("========================================");

    // A track that starts late hides its properties from ffprobe's usual short look: the delays the merge
    // applied say whether to let it look longer.
    double largest = 0;
    for (const mux::PlanItem &item : job.items) {
        const double global_shift = job.has_delays ? static_cast<double>(job.global_shift.value) : 0.0;
        const double applied =
            item.track.source == "Source 1" ? item.container_delay_ms + global_shift : delay_of(job, item, true);
        largest = std::max(largest, std::fabs(applied));
    }
    const bool longer_look = largest > 5000;
    if (longer_look)
        say(std::format("[INFO] Detected large sync delays (max: {:.0f}ms). Enhanced ffprobe will be used for accurate "
                        "metadata detection.",
                        largest));

    const std::optional<json> listed = parse_answer(tools.run("mkvmerge", {"-J", output}), "mkvmerge", log);
    if (!listed || !truthy(&*listed) || !listed->is_object() || !listed->contains("tracks")) {
        log({Line::Kind::Remark, true, "[ERROR] Could not read metadata from final file. Aborting audit."});
        return outcome;
    }
    outcome.read = true;
    const json &tracks = list_at(&*listed, "tracks");

    if (std::ranges::any_of(job.items, &mux::PlanItem::is_preserved)) {
        say("[INFO] Preserved tracks found. Re-sorting audit plan to match final mux order.");
        sort_as_merged(job.items);
    }
    if (tracks.size() != job.items.size()) {
        std::string message = std::format("Track count mismatch! Plan expected {}, but final file has {}.",
                                          job.items.size(), tracks.size());
        log({Line::Kind::Finding, false, "[WARNING] " + message});
        outcome.issues.push_back({"FinalAuditor", "warning", std::move(message)});
    }

    std::vector<std::string> probe{"-v", "quiet", "-print_format", "json"};
    if (longer_look) probe.insert(probe.end(), {"-analyzeduration", "30000M", "-probesize", "100M"});
    probe.insert(probe.end(), {"-show_streams", "-show_format", output});
    const std::optional<json> probed = parse_answer(tools.run("ffprobe", probe), "ffprobe", log);
    const json *streams = probed && truthy(&*probed) ? &*probed : nullptr;

    Metadata metadata(tools, log);
    std::vector<std::string> unasked; // the checks that need ffprobe's answer, when it gave none
    for (const Entry &entry : table()) {
        if (entry.info.needs_ffprobe && !streams) {
            unasked.push_back(entry.info.label);
            continue;
        }
        say(std::format("\n--- Auditing {} ---", entry.info.label));
        if (!entry.run) {
            // (the stepping check has nothing to say of a job no source of which is flagged for correction)
            const bool nothing_to_say = entry.info.built && job.stepping_flags.empty();
            if (!nothing_to_say) outcome.not_built.push_back(entry.info.label);
            continue;
        }
        Check check{job, output, *listed, streams, metadata, log, entry.name, {}, {}};
        entry.run(check);
        outcome.issues.insert(outcome.issues.end(), std::make_move_iterator(check.issues.begin()),
                              std::make_move_iterator(check.issues.end()));
        outcome.stepping_notes.insert(outcome.stepping_notes.end(),
                                      std::make_move_iterator(check.stepping_notes.begin()),
                                      std::make_move_iterator(check.stepping_notes.end()));
    }

    // (the Python audit passed over these in silence, and so could say it passed: fixed here)
    if (!unasked.empty()) {
        std::string names;
        for (const std::string &label : unasked) names += (names.empty() ? "" : "; ") + label;
        std::string message =
            std::format("ffprobe could not read the output: {} check(s) were not made ({})", unasked.size(), names);
        log({Line::Kind::Finding, false, "[WARNING] " + message});
        outcome.issues.push_back({"FinalAuditor", "warning", std::move(message)});
    }

    // The app's own check, after the Python app's: the tracks' content.
    if (job.verify_track_content) {
        say("\n--- Auditing Track Content ---");
        Check check{job, output, *listed, streams, metadata, log, "TrackContent", {}, {}};
        check_track_content(check);
        outcome.damaged_tracks = check.damaged;
        outcome.issues.insert(outcome.issues.end(), std::make_move_iterator(check.issues.begin()),
                              std::make_move_iterator(check.issues.end()));
    }

    say("\n========================================");
    if (outcome.issues.empty()) {
        say("✅ FINAL AUDIT PASSED - NO ISSUES FOUND");
    } else {
        say(std::format("⚠️  FINAL AUDIT FOUND {} POTENTIAL ISSUE(S)", outcome.issues.size()));
        say("    Please review the warnings above.");
    }
    say("========================================\n");
    return outcome;
}

std::vector<Issue> run_check(const std::string &label, const Job &job, const std::string &output,
                             const std::string &output_mkvmerge, const std::optional<std::string> &output_ffprobe,
                             const Tools &tools, const Log &log, std::vector<SteppingNote> *stepping_notes) {
    const auto entry = std::ranges::find(table(), label, [](const Entry &one) { return one.info.label; });
    if (entry == table().end() || !entry->run) return {};
    const json listed = json::parse(output_mkvmerge, nullptr, false);
    std::optional<json> probed;
    if (output_ffprobe) probed = json::parse(*output_ffprobe, nullptr, false);
    Metadata metadata(tools, log);
    Check check{job,         output, listed, probed && truthy(&*probed) ? &*probed : nullptr, metadata, log,
                entry->name, {},     {}};
    entry->run(check);
    if (stepping_notes) *stepping_notes = std::move(check.stepping_notes);
    return std::move(check.issues);
}

} // namespace vsg::audit
