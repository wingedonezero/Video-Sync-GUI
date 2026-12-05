// The checks of the output's track list against the plan: the flags, the
// order, the languages, the names, the codecs, the FLAC conversions, the
// attachments.
//
// Ports of the Python app's postprocess/auditors/track_flags.py,
// track_order.py, language_tags.py, track_names.py, codec_integrity.py,
// flac_conversion.py and attachments.py.

#include <cmath>
#include <filesystem>
#include <format>

#include "audit/check.h"
#include "base/pytext.h"

namespace vsg::audit {

namespace {

// A track's type as mkvmerge names it ("unknown" when it names none).
std::string type_of(const json &track) {
    return text_or(&track, "type", "unknown");
}

} // namespace

void check_track_flags(Check &c) {
    int64_t default_video = 0, default_audio = 0, default_subtitles = 0, forced_subtitles = 0, audio_tracks = 0;
    for (const json &track : list_at(&c.output_mkvmerge, "tracks")) {
        const json *type = get(track, "type");
        const std::string kind = type && type->is_string() ? type->get<std::string>() : "";
        const bool is_default = truthy(get(get(track, "properties"), "default_track"));
        if (kind == "video") {
            default_video += is_default;
        } else if (kind == "audio") {
            ++audio_tracks;
            default_audio += is_default;
        } else if (kind == "subtitles") {
            default_subtitles += is_default;
            forced_subtitles += truthy(get(get(track, "properties"), "forced_track"));
        }
    }
    if (default_video > 1)
        c.report(
            std::format("Multiple default video tracks found ({}). Players may behave unexpectedly.", default_video));
    if (default_audio == 0 && audio_tracks > 0)
        c.report("No default audio track set. Some players may not play audio automatically.");
    else if (default_audio > 1)
        c.report(std::format("Multiple default audio tracks found ({}).", default_audio));
    if (default_subtitles > 1) c.report(std::format("Multiple default subtitle tracks found ({}).", default_subtitles));
    if (forced_subtitles > 1)
        c.report(
            std::format("Multiple forced subtitle tracks found ({}). Only one should be forced.", forced_subtitles));
    if (c.issues.empty()) c.log("✅ All track flags are correct.");
}

void check_track_order(Check &c) {
    // video before audio before subtitles
    std::optional<size_t> last_video, first_audio, last_audio, first_subtitles;
    size_t place = 0;
    for (const json &track : list_at(&c.output_mkvmerge, "tracks")) {
        const std::string kind = type_of(track);
        if (kind == "video") last_video = place;
        if (kind == "audio") {
            if (!first_audio) first_audio = place;
            last_audio = place;
        }
        if (kind == "subtitles" && !first_subtitles) first_subtitles = place;
        ++place;
    }
    if (last_video && first_audio && *last_video > *first_audio)
        c.report("Track order issue: Audio tracks appear before some video tracks");
    if (last_audio && first_subtitles && *last_audio > *first_subtitles)
        c.report("Track order issue: Subtitle tracks appear before some audio tracks");

    // a kept original stands after a track of its source and kind that is none
    for (size_t i = 0; i < c.job.items.size(); ++i) {
        const mux::PlanItem &item = c.job.items[i];
        if (!item.is_preserved) continue;
        bool found = false;
        for (size_t j = 0; j < i && !found; ++j) {
            const mux::PlanItem &other = c.job.items[j];
            found =
                other.track.source == item.track.source && other.track.type == item.track.type && !other.is_preserved;
        }
        if (!found)
            c.report(std::format("Preserved track '{}' appears without a main track before it",
                                 name_or_track(item, static_cast<int64_t>(i))));
    }
    if (c.issues.empty()) c.log("✅ Track order is correct.");
}

void check_language_tags(Check &c) {
    const json &tracks = list_at(&c.output_mkvmerge, "tracks");
    for (size_t i = 0; i < c.job.items.size() && i < tracks.size(); ++i) {
        const mux::PlanItem &item = c.job.items[i];
        const std::string expected =
            !item.custom_lang.empty() ? item.custom_lang : (item.track.lang.empty() ? "und" : item.track.lang);
        const std::string actual = text_or(get(tracks[i], "properties"), "language", "und");
        if (expected != actual)
            c.report(std::format("Language tag mismatch for '{}': expected '{}', actual '{}'",
                                 name_or_track(item, static_cast<int64_t>(i)), expected, actual));
    }
    if (c.issues.empty()) c.log("✅ All language tags are correct.");
}

void check_track_names(Check &c) {
    const json &tracks = list_at(&c.output_mkvmerge, "tracks");
    for (size_t i = 0; i < c.job.items.size() && i < tracks.size(); ++i) {
        const mux::PlanItem &item = c.job.items[i];
        if (item.custom_name.empty() && !item.apply_track_name) continue;
        const std::string &expected = !item.custom_name.empty() ? item.custom_name : item.track.name;
        const std::string actual = text_or(get(tracks[i], "properties"), "track_name", "");
        if (!expected.empty() && expected != actual)
            c.report(std::format("Track name mismatch for track {}: expected '{}', actual '{}'", i, expected, actual));
    }
    if (c.issues.empty()) c.log("✅ All track names are correct.");
}

void check_codec_integrity(Check &c) {
    const json &streams = list_at(c.output_ffprobe, "streams");
    for (size_t i = 0; i < c.job.items.size() && i < streams.size(); ++i) {
        const mux::PlanItem &item = c.job.items[i];
        std::string expected = py::upper_ascii(item.track.codec_id);
        const std::string actual = py::upper_ascii(text_or(&streams[i], "codec_name", ""));
        // a track put right by stepping correction is a FLAC
        if (item.is_corrected) expected = "FLAC";
        // a subtitle track the app wrote anew is ASS; a kept original stays what it was
        if (item.track.type == mux::TrackType::Subtitles && !item.is_preserved &&
            (item.perform_ocr || item.convert_to_ass))
            expected = "S_TEXT/ASS";
        if (codecs_match(expected, actual)) continue;
        c.report(std::format("Codec mismatch for '{}': expected {}, actual {}",
                             name_or_track(item, static_cast<int64_t>(i)), expected, actual));
    }
    if (c.issues.empty()) c.log("✅ All codecs preserved correctly (no unintended transcoding).");
}

void check_flac_conversion(Check &c) {
    // A FLAC written with a channel order that is none of FLAC's own: stored exactly, but named only by a
    // channel-mask tag; and a source that names no layout gets FLAC's default order for its channel count.
    for (const audio::TrackOutcome &result : c.job.audio_results) {
        if ((result.route != "flac" && result.route != "corrected") || !result.ok) continue;
        if (result.channel_layout.empty()) {
            if (result.channels > 2)
                c.report(std::format("{}: the source names no layout for its {} channels; the FLAC uses FLAC's "
                                     "default {}-channel order - check each channel plays from the right speaker",
                                     result.label, result.channels, result.channels));
        } else if (!result.native_layout) {
            c.report(std::format("{}: converted to FLAC with a non-native channel layout ({}) - stored with a "
                                 "channel-mask tag; players that ignore it assume FLAC's default order",
                                 result.label, result.channel_layout));
        }
    }

    const bool any_converted = std::ranges::any_of(c.job.items, &mux::PlanItem::flac_converted);
    if (!any_converted && c.job.flac_conversion_failures.empty() && c.job.flac_conversion_skips.empty()) {
        if (c.issues.empty()) c.log("No FLAC conversions were requested for this job.");
        return;
    }
    for (const std::string &entry : c.job.flac_conversion_failures)
        c.report("FLAC conversion failed (original track kept): " + entry);
    for (const std::string &entry : c.job.flac_conversion_skips) c.log("[INFO] FLAC conversion skipped: " + entry);

    // every converted track is a FLAC in the output (the plan is in the output's order by now)
    const json &tracks = list_at(&c.output_mkvmerge, "tracks");
    for (size_t i = 0; i < c.job.items.size(); ++i) {
        const mux::PlanItem &item = c.job.items[i];
        if (!item.flac_converted) continue;
        if (i >= tracks.size()) {
            c.report(std::format("Converted track at plan index {} not found in final file", i));
            continue;
        }
        const json *codec = get(get(tracks[i], "properties"), "codec_id");
        const std::string actual = truthy(codec) ? py_str(codec) : "";
        const std::string label = std::format("{} track {}", item.track.source, item.track.id);
        if (py::upper_ascii(actual) != "A_FLAC")
            c.report(std::format("Converted track ({}) expected A_FLAC in output, found '{}'", label, actual));
        else
            c.log(std::format("✅ {} muxed as FLAC (converted, verified).", label));
    }
    if (c.issues.empty()) c.log("✅ FLAC conversion audit clean.");
}

void check_attachments(Check &c) {
    const json &actual = list_at(&c.output_mkvmerge, "attachments");
    if (c.job.attachments.empty()) {
        if (actual.empty())
            c.log("✅ No attachments were planned or found.");
        else
            c.log(std::format("[INFO] File contains {} attachment(s) (likely from source files).", actual.size()));
        return;
    }
    // Not the Python audit's: two attached files that say they are the same font and are not the same file. A
    // player takes one of them for every track; which one a track was made with cannot be told here. Said so
    // that a real case is seen (the job's attachments step keeps both).
    for (const mux::SameFont &pair : c.job.same_fonts)
        c.report(std::format("The font '{}' is attached twice, in files that differ: '{}' from {} ({} bytes) and '{}' "
                             "from {} ({} bytes). Both are kept; a player uses one of them for every track",
                             pair.font, pair.first_name, pair.first_source, with_commas(pair.first_bytes),
                             pair.second_name, pair.second_source, with_commas(pair.second_bytes)));
    const size_t expected_count = c.job.attachments.size();
    if (actual.size() < expected_count) {
        c.report(std::format("Expected {} attachments but only found {} - some fonts may be missing, which could "
                             "affect subtitle rendering",
                             expected_count, actual.size()));
    } else if (actual.size() > expected_count) {
        c.log(std::format("[INFO] Found {} attachments (expected {}).", actual.size(), expected_count));
        c.log("       Extra attachments may be from source files.");
    }

    // what was to be attached: the files that are still there, by name and size
    struct Expected {
        std::string name;
        int64_t size = 0;
    };
    std::vector<Expected> expected;
    for (const std::string &path : c.job.attachments) {
        std::error_code failed;
        const auto size = std::filesystem::file_size(path, failed);
        if (!failed) expected.push_back({py::path_name(path), static_cast<int64_t>(size)});
    }
    if (expected.empty()) {
        c.log("✅ Could not verify attachment details (files not accessible).");
        return;
    }

    for (const Expected &want : expected) {
        const json *matching = nullptr;
        for (const json &one : actual) {
            if (text_or(&one, "file_name", "") == want.name) {
                matching = &one;
                break;
            }
        }
        if (!matching) {
            c.report(std::format("Expected attachment '{}' not found in final file", want.name));
            continue;
        }
        const json *listed = get(*matching, "size");
        if (!listed || !listed->is_number()) {
            c.log(std::format("  ✓ Attachment '{}' present (size unknown)", want.name));
            continue;
        }
        const int64_t size = listed->get<int64_t>();
        const int64_t apart = size > want.size ? size - want.size : want.size - size;
        const double apart_percent =
            want.size > 0 ? static_cast<double>(apart) / static_cast<double>(want.size) * 100 : 0.0;
        if (apart == 0)
            c.log(std::format("  ✓ Attachment '{}' verified ({} bytes)", want.name, with_commas(size)));
        else if (size < 100)
            c.report(std::format("Attachment '{}' appears corrupted (expected {} bytes, got {} bytes, likely "
                                 "truncated)",
                                 want.name, with_commas(want.size), with_commas(size)));
        else if (apart_percent > 5.0)
            c.report(std::format("Attachment '{}' size mismatch (expected {} bytes, got {} bytes, {:.1f}% "
                                 "difference) - may be a different version of the file",
                                 want.name, with_commas(want.size), with_commas(size), apart_percent));
        else
            c.log(
                std::format("  ✓ Attachment '{}' verified ({} bytes, within tolerance)", want.name, with_commas(size)));
    }
    if (c.issues.empty()) c.log(std::format("✅ All {} attachment(s) verified correctly.", expected.size()));
}

} // namespace vsg::audit
