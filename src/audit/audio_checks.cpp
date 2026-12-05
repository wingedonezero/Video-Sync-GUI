// The checks of the output's audio against its sources' and against what
// the analysis flagged: object-based audio (Atmos, DTS:X), channels and
// their layout, sample rate and bit depth, drift, stepping in a separated
// source, the global shift.
//
// Ports of the Python app's postprocess/auditors/audio_object_based.py,
// audio_channels.py, audio_quality.py, drift_correction.py,
// stepping_separated.py and global_shift.py.

#include <algorithm>
#include <charconv>
#include <format>

#include "audit/check.h"
#include "base/pytext.h"

namespace vsg::audit {

namespace {

// An audio item's stream in its source and in the output, as ffprobe lists
// them; nothing where one of them cannot be found (the three audio checks
// then pass the item over).
struct AudioPair {
    const json *source = nullptr;
    const json *actual = nullptr;
};

std::optional<AudioPair> audio_pair(Check &c, const mux::PlanItem &item) {
    const std::string *file = c.source_file(item.track.source);
    if (!file) return std::nullopt;
    const json *listed = c.metadata.mkvmerge(*file);
    const json *probed = c.metadata.ffprobe(*file);
    if (!truthy(listed) || !truthy(probed)) return std::nullopt;
    // mkvmerge's track id is the track's place among all tracks; ffprobe counts the audio streams alone
    const std::optional<size_t> place = audio_place(listed, item.track.id);
    if (!place) return std::nullopt;
    std::vector<const json *> streams;
    for (const json &stream : list_at(probed, "streams"))
        if (text_or(&stream, "codec_type", "") == "audio") streams.push_back(&stream);
    if (*place >= streams.size()) return std::nullopt;
    const json *actual = output_audio_stream(c, item);
    if (!actual) return std::nullopt;
    return AudioPair{streams[*place], actual};
}

// int(value) of a number, or of a text that is a whole number (ffprobe
// writes sample rates and bit depths as text).
std::optional<int64_t> whole(const json *value) {
    if (!value) return std::nullopt;
    if (value->is_number_integer()) return value->get<int64_t>();
    if (value->is_number_float()) return static_cast<int64_t>(value->get<double>());
    if (!value->is_string()) return std::nullopt;
    const std::string text = py::strip(value->get_ref<const std::string &>());
    int64_t out = 0;
    const char *first = text.data(), *last = text.data() + text.size();
    if (first != last && *first == '+') ++first;
    const auto [end, error] = std::from_chars(first, last, out);
    if (error != std::errc() || end != last || first == last) return std::nullopt;
    return out;
}

// The source a flag of the analysis is about: what stands before the first "_" of its key.
std::string source_of(const std::string &key) {
    return key.substr(0, key.find('_'));
}

} // namespace

void check_object_audio(Check &c) {
    for (const mux::PlanItem &item : c.job.items) {
        if (item.track.type != mux::TrackType::Audio) continue;
        const auto pair = audio_pair(c, item);
        if (!pair) continue;
        const std::string source_profile = text_or(pair->source, "profile", "");
        const std::string actual_profile = text_or(pair->actual, "profile", "");
        for (const auto &[mark, lost, kept] :
             {std::tuple{"Atmos", "Dolby Atmos metadata was lost for audio track from {}",
                         "✅ Dolby Atmos preserved for track from {}."},
              std::tuple{"DTS:X", "DTS:X metadata was lost for audio track from {}",
                         "✅ DTS:X preserved for track from {}."}}) {
            if (source_profile.find(mark) == std::string::npos) continue;
            if (actual_profile.find(mark) == std::string::npos)
                c.report(std::vformat(lost, std::make_format_args(item.track.source)));
            else
                c.log(std::vformat(kept, std::make_format_args(item.track.source)));
        }
    }
    if (c.issues.empty()) c.log("✅ All object-based audio metadata preserved correctly.");
}

void check_audio_channels(Check &c) {
    for (const mux::PlanItem &item : c.job.items) {
        if (item.track.type != mux::TrackType::Audio) continue;
        const auto pair = audio_pair(c, item);
        if (!pair) continue;
        const json *source_channels = get(pair->source, "channels");
        const json *actual_channels = get(pair->actual, "channels");
        // (a stream without a channel count counts as 0 channels)
        const int64_t source_count = whole(source_channels).value_or(0);
        const int64_t actual_count = whole(actual_channels).value_or(0);
        if (source_count != actual_count) {
            c.report(std::format("Channel count mismatch for '{}' ({}): source {} channels, output {} channels{}",
                                 name_or_track(item, item.track.id), item.track.source, source_count, actual_count,
                                 actual_count < source_count ? " - CRITICAL: Audio was downmixed!" : ""));
            continue;
        }
        const std::string source_layout = text_or(pair->source, "channel_layout", "");
        const std::string actual_layout = text_or(pair->actual, "channel_layout", "");
        if (!source_layout.empty() && !actual_layout.empty() && source_layout != actual_layout)
            c.report(std::format("Channel layout changed for '{}': source '{}', output '{}'",
                                 name_or_track(item, item.track.id), source_layout, actual_layout));
    }
    if (c.issues.empty()) c.log("✅ All audio channel layouts preserved correctly.");
}

void check_audio_quality(Check &c) {
    for (const mux::PlanItem &item : c.job.items) {
        if (item.track.type != mux::TrackType::Audio) continue;
        const auto pair = audio_pair(c, item);
        if (!pair) continue;
        const std::string name = name_or_track(item, item.track.id);

        const json *source_rate_at = get(pair->source, "sample_rate");
        const json *actual_rate_at = get(pair->actual, "sample_rate");
        if (truthy(source_rate_at) && truthy(actual_rate_at)) {
            const auto source_rate = whole(source_rate_at), actual_rate = whole(actual_rate_at);
            if (source_rate && actual_rate && *source_rate != *actual_rate) {
                if (*actual_rate < *source_rate)
                    c.report(std::format("Sample rate reduced for '{}' ({}): {} Hz -> {} Hz (CRITICAL: audio was "
                                         "downsampled)",
                                         name, item.track.source, *source_rate, *actual_rate));
                else
                    c.remark(std::format("[WARNING] Sample rate changed for '{}' ({}): {} Hz -> {} Hz", name,
                                         item.track.source, *source_rate, *actual_rate));
            }
        }

        // the bit depth: of the samples as stored, or else of the samples as they were made
        const auto depth_of = [](const json *stream) {
            const json *stored = get(stream, "bits_per_sample");
            return truthy(stored) ? stored : get(stream, "bits_per_raw_sample");
        };
        const json *source_bits = depth_of(pair->source), *actual_bits = depth_of(pair->actual);
        if (truthy(source_bits) && truthy(actual_bits)) {
            const auto source_depth = whole(source_bits), actual_depth = whole(actual_bits);
            if (source_depth && actual_depth && *source_depth != *actual_depth) {
                if (*actual_depth < *source_depth)
                    c.report(std::format("Bit depth reduced for '{}' ({}): {}-bit -> {}-bit (CRITICAL: bit depth "
                                         "reduced)",
                                         name, item.track.source, *source_depth, *actual_depth));
                else
                    c.remark(std::format("[WARNING] Bit depth changed for '{}' ({}): {}-bit -> {}-bit", name,
                                         item.track.source, *source_depth, *actual_depth));
            }
        }
    }
    if (c.issues.empty()) c.log("✅ All audio quality parameters preserved correctly.");
}

void check_drift(Check &c) {
    const size_t flagged = c.job.pal_drift.size() + c.job.linear_drift.size() + c.job.stepping_flags.size();
    if (flagged == 0) {
        c.log("✅ No drift corrections were flagged (none needed).");
        return;
    }
    c.log(std::format("  → Checking {} flagged timing issue(s)...", flagged));
    // drift is found and never corrected: the track drifts
    const auto uncorrected = [&c](const std::vector<DriftFlag> &flags, const char *kind) {
        for (const DriftFlag &flag : flags)
            c.report(std::format("{} detected in {} ({:+.2f} ms/s) but not corrected: drift correction is "
                                 "disconnected for now, so its audio keeps the analysis delay and drifts over the "
                                 "file",
                                 kind, source_of(flag.key), flag.rate));
    };
    uncorrected(c.job.pal_drift, "PAL drift");
    uncorrected(c.job.linear_drift, "Linear drift");
    for (const SteppingFlag &flag : c.job.stepping_flags) {
        if (flag.subs_only) continue;
        const std::string source = source_of(flag.key);
        // No verified edit list (the delays were even after all, or the correction's own check failed, which
        // the stepping check reports): the tracks went the usual way.
        if (std::ranges::find(c.job.stepping_corrections, source) == c.job.stepping_corrections.end()) {
            c.log(std::format("  Note: stepping flagged for {} but no verified EDL; its audio was muxed with the "
                              "analysis delay",
                              source));
            continue;
        }
        // a source with one: its audio tracks are corrected FLACs, and an original is kept beside them
        bool corrected = false, kept = false;
        for (const mux::PlanItem &item : c.job.items) {
            if (item.track.source != source || item.track.type != mux::TrackType::Audio) continue;
            kept = kept || item.is_preserved;
            corrected = corrected || (item.is_corrected && !item.is_preserved);
        }
        if (!corrected) {
            c.report(std::format("Stepping EDL verified for {} but no corrected track in the final file (see the "
                                 "Audio Processing log)",
                                 source));
            continue;
        }
        for (const mux::PlanItem &item : c.job.items) {
            if (item.track.source != source || item.track.type != mux::TrackType::Audio || !item.is_corrected ||
                item.is_preserved)
                continue;
            const std::string name = item.track.name.empty() ? std::format("Track {}", item.track.id) : item.track.name;
            if (item.track.codec_id != "FLAC")
                c.report(std::format("Stepping corrected track '{}' ({}) is not FLAC (got {})", name, source,
                                     item.track.codec_id));
            else
                c.log(std::format("  ✓ Stepping correction verified for '{}' ({})", name, source));
        }
        if (!kept) c.report(std::format("No preserved original for the stepping-corrected audio of {}", source));
    }
    if (c.issues.empty()) c.log(std::format("✅ All {} flagged timing issue(s) handled.", flagged));
}

void check_stepping_separated(Check &c) {
    if (c.job.stepping_detected_separated.empty()) return;
    c.remark("[WARNING] Stepping patterns were detected in sources using source separation.");
    c.remark("[WARNING] Automatic stepping correction is unreliable on separated stems.");
    c.remark("[WARNING] The following sources may have timing inconsistencies:");
    for (const std::string &source : c.job.stepping_detected_separated)
        c.report(source + ": Stepping detected but correction skipped (source separation enabled) - manually review "
                          "sync quality, and consider re-syncing without source separation if same-language audio "
                          "tracks are available");
}

void check_global_shift(Check &c) {
    if (!c.job.has_delays) {
        c.log("✅ No delays calculated (analysis skipped or single source).");
        return;
    }
    const int64_t shift = c.job.global_shift.value;
    if (shift == 0) {
        c.log("✅ No global shift was required (all delays were non-negative).");
        return;
    }
    c.log(std::format("  → Verifying global shift of +{}ms was applied correctly...", shift));
    for (const mux::PlanItem &item : c.job.items) {
        if (item.track.type != mux::TrackType::Audio) continue;
        const double expected = c.expected_delay(item);
        if (expected < 0)
            c.report(std::format("Audio track '{}' ({}) has negative delay after global shift (expected delay {}ms, "
                                 "global shift +{}ms) - global shift calculation may be incorrect",
                                 name_or_track(item, item.track.id), item.track.source, py::repr_float(expected),
                                 shift));
    }
    if (c.issues.empty()) c.log(std::format("✅ Global shift of +{}ms verified (no negative delays).", shift));
}

} // namespace vsg::audit
