// The checks of where the output's audio starts and ends: each track's delay
// as the container states it and as its first packet has it, against the
// delay the job worked out; and each track's end against the video's.
//
// Ports of the Python app's postprocess/auditors/audio_sync.py and
// audio_duration.py.

#include <algorithm>
#include <cmath>
#include <format>

#include "audit/check.h"
#include "base/pytext.h"

namespace vsg::audit {

namespace {

// How many samples a frame of a codec holds: 0 for a codec that can be cut
// at any sample, nothing for one the check does not know.
std::optional<int64_t> samples_per_frame(const std::string &codec_id) {
    const std::string codec = py::upper_ascii(codec_id);
    const auto has = [&codec](std::string_view part) { return codec.find(part) != std::string::npos; };
    if (has("AC3") || has("EAC3")) return 1536;
    if (has("DTS")) return 512;
    if (has("TRUEHD") || has("MLP")) return 40;
    if (has("AAC")) return 1024;
    if (has("MP3") || (has("MPEG") && has("L3"))) return 1152;
    if (has("OPUS")) return 960;
    if (has("VORBIS")) return 2048;
    if (has("FLAC")) return 0;
    if (has("PCM")) return 0;
    if (has("ALAC")) return 0;
    if (has("WAV")) return 0;
    return std::nullopt;
}

// A number of a tool's answer as a float (a number, or a text that is one).
std::optional<double> number(const json *value) {
    if (!value) return std::nullopt;
    if (value->is_number()) return value->get<double>();
    if (value->is_string()) return py::to_float(value->get_ref<const std::string &>());
    return std::nullopt;
}

struct SyncCheck {
    Check &c;
    const std::string &mode; // the job's sync mode

    // What cutting whole frames at the start leaves of a delay before 0.
    struct Cut {
        double frame_ms = 0;
        int64_t frames = 0;
        double cut_ms = 0;
        double delay_ms = 0; // the delay after the cut
    };
    static Cut cut_of(double expected_ms, int64_t samples, double rate) {
        Cut cut;
        cut.frame_ms = static_cast<double>(samples) / rate * 1000;
        cut.frames = static_cast<int64_t>(std::ceil(std::fabs(expected_ms) / cut.frame_ms));
        cut.cut_ms = static_cast<double>(cut.frames) * cut.frame_ms;
        cut.delay_ms = expected_ms + cut.cut_ms;
        return cut;
    }

    // The delay the container states for the track (what mkvmerge's --sync sets).
    void container_delay(const mux::PlanItem &item, const json &track, double expected_ms) {
        const json *props = get(track, "properties");
        const json *stated = get(props, "codec_delay");
        double actual_ms = truthy(stated) && stated->is_number() ? stated->get<double>() / 1'000'000.0 : 0.0;
        const json *first = get(props, "minimum_timestamp");
        if (truthy(first) && first->is_number() && actual_ms == 0.0) actual_ms = first->get<double>() / 1'000'000.0;

        const std::string &source = item.track.source;
        const std::string lang = item.track.lang.empty() ? "und" : item.track.lang;
        const std::string name = name_or_track(item, item.track.id);
        const std::string &codec = item.track.codec_id;
        double tolerance_ms = 1.0; // (for rounding)

        // A delay before 0 where those are allowed: mkvmerge cuts whole frames, so the delay that is left is
        // worked out first.
        if (mode == "allow_negative" && expected_ms < 0) {
            const json *rate_at = get(props, "audio_sampling_frequency");
            const std::string rate_text = rate_at ? py_str(rate_at) : "48000";
            const double rate = rate_at && rate_at->is_number() ? rate_at->get<double>() : 48000.0;
            const std::optional<int64_t> samples = samples_per_frame(codec);
            if (samples && *samples == 0) {
                c.log(std::format("  ⓘ '{}' ({}) is sample-accurate codec ({})", name, source, codec));
                c.log("     No frame boundary constraints - delay should be exact");
            } else if (samples) {
                const Cut cut = cut_of(expected_ms, *samples, rate);
                const double flat_ms = py::round_digits(cut.frame_ms, 2);
                const int64_t matroska_ms = static_cast<int64_t>(cut.delay_ms); // (whole milliseconds, cut off)
                c.log(std::format("  ⓘ '{}' ({}) negative delay calculation (codec: {}):", name, source, codec));
                c.log(std::format("     Requested delay: {:+.1f}ms", expected_ms));
                c.log(std::format("     Frame size: {}ms ({} samples @ {}Hz = {:.6f}ms)", py::repr_float(flat_ms),
                                  *samples, rate_text, cut.frame_ms));
                c.log(std::format("     Frames to cut: {}", cut.frames));
                c.log(std::format("     Frames cut: {:.1f}ms (exact: {:.3f}ms)",
                                  flat_ms * static_cast<double>(cut.frames), cut.cut_ms));
                c.log(std::format("     Calculated actual delay: {:+.3f}ms (Matroska: {:+d}ms)", cut.delay_ms,
                                  matroska_ms));
                const double apart = std::fabs(cut.delay_ms - actual_ms);
                if (apart <= 2.0) {
                    c.log(std::format("  ✓ '{}' ({}) metadata: {:+.1f}ms (matches calculated {:+.3f}ms)", name, source,
                                      actual_ms, cut.delay_ms));
                    return;
                }
                c.remark(
                    std::format("[WARNING] Audio sync mismatch (metadata) for '{}' ({}, {}):", name, source, lang));
                c.log(std::format("          Expected delay: {:+.1f}ms (requested)", expected_ms));
                c.log(std::format("          Calculated delay: {:+.3f}ms (Matroska: {:+d}ms)", cut.delay_ms,
                                  matroska_ms));
                c.log(std::format("          Actual delay:   {:+.1f}ms", actual_ms));
                c.log(std::format("          Difference:     {:.1f}ms", apart));
                c.log(std::format("          Sync mode:      {}", mode));
                c.track(std::format("Audio sync mismatch (metadata) for '{}' ({}, {}): calculated {:+.3f}ms vs actual "
                                    "{:+.1f}ms (diff {:.1f}ms, sync mode {})",
                                    name, source, lang, cut.delay_ms, actual_ms, apart, mode));
                return;
            } else {
                tolerance_ms = 100.0;
                c.log(std::format("  ⓘ '{}' ({}) has negative delay with unknown frame size (codec: {})", name, source,
                                  codec));
                c.log(std::format("     Using generous tolerance: ±{:.0f}ms", tolerance_ms));
            }
        }

        const double apart = std::fabs(expected_ms - actual_ms);
        // (above 5 seconds mkvmerge does not state the delay reliably: the first packet is what counts)
        if (std::fabs(expected_ms) > 5000) {
            c.log(std::format("  ⓘ '{}' ({}) has large delay ({:+.1f}ms) - skipping metadata check, will verify "
                              "packet timestamps",
                              name, source, expected_ms));
            return;
        }
        if (apart <= tolerance_ms) {
            c.log(std::format("  ✓ '{}' ({}) metadata: {:+.1f}ms", name, source, actual_ms));
            return;
        }
        c.remark(std::format("[WARNING] Audio sync mismatch (metadata) for '{}' ({}, {}):", name, source, lang));
        c.log(std::format("          Expected delay: {:+.1f}ms", expected_ms));
        c.log(std::format("          Actual delay:   {:+.1f}ms", actual_ms));
        c.log(std::format("          Difference:     {:.1f}ms", apart));
        c.log(std::format("          Sync mode:      {}", mode));
        if (mode == "allow_negative" && expected_ms < 0 && actual_ms >= 0) {
            c.log("          NOTE: Expected negative delay in allow_negative mode, but got positive.");
            c.log("          This may indicate a muxing issue or chain correction problem.");
        }
        c.track(std::format("Audio sync mismatch (metadata) for '{}' ({}, {}): expected {:+.1f}ms vs actual {:+.1f}ms "
                            "(diff {:.1f}ms, sync mode {})",
                            name, source, lang, expected_ms, actual_ms, apart, mode));
    }

    // The time of the track's first packet: the delay as the stream's data has it.
    void first_packet(size_t audio_index, const mux::PlanItem &item, double expected_ms, const json *rate_at) {
        const auto printed = c.metadata.run(
            "ffprobe", {"-v", "error", "-select_streams", std::format("a:{}", audio_index), "-show_entries",
                        "packet=pts_time", "-of", "json", "-read_intervals", "%+#1", c.output});
        if (!printed || printed->empty()) return; // (cannot be checked: no fault of the track)
        const json data = json::parse(*printed, nullptr, false);
        const auto unreadable = [&](std::string_view why) {
            c.log(std::format("  [INFO] Could not verify packet timestamps for track {} ({})", audio_index, why));
        };
        // (the Python line gives its JSON reader's or number reader's own words)
        if (data.is_discarded()) return unreadable("the answer is not JSON");
        const json &packets = list_at(&data, "packets");
        if (packets.empty()) return;
        const json *first = get(packets[0], "pts_time");
        if (!first) return;
        const std::optional<double> seconds = number(first);
        if (!seconds)
            return unreadable(first->is_string()
                                  ? "could not convert string to float: " + py::repr_str(first->get<std::string>())
                                  : "the first packet's time is no number");
        const double first_ms = *seconds * 1000.0;

        const std::string &source = item.track.source;
        const std::string name = name_or_track(item, item.track.id);
        // (10 ms: a codec's own delay and where its frames begin make the first packet less exact than the tag)
        double tolerance_ms = 10.0;
        if (mode == "allow_negative" && expected_ms < 0) {
            const std::optional<int64_t> samples = samples_per_frame(item.track.codec_id);
            if (samples && *samples == 0) {
                tolerance_ms = 1.0;
            } else if (samples) {
                const double rate = rate_at && rate_at->is_number() ? rate_at->get<double>() : 48000.0;
                const Cut cut = cut_of(expected_ms, *samples, rate);
                const double apart = std::fabs(cut.delay_ms - first_ms);
                tolerance_ms = 2.0;
                if (apart <= tolerance_ms) {
                    c.log(std::format("  ✓ '{}' ({}) first packet: {:+.1f}ms (matches calculated {:+.3f}ms)", name,
                                      source, first_ms, cut.delay_ms));
                    return;
                }
                c.remark(std::format("[WARNING] Audio sync mismatch (packet timestamp) for '{}' ({}):", name, source));
                c.log(std::format("          Expected delay: {:+.1f}ms (requested)", expected_ms));
                c.log(std::format("          Calculated delay: {:+.3f}ms (Matroska: {:+d}ms)", cut.delay_ms,
                                  static_cast<int64_t>(cut.delay_ms)));
                c.log(std::format("          Actual first packet at:  {:+.1f}ms", first_ms));
                c.log(std::format("          Difference:              {:.1f}ms", apart));
                c.log(std::format("          Tolerance used:          ±{:.0f}ms", tolerance_ms));
                c.log(std::format("          Sync mode:               {}", mode));
                c.log("          → Stream data may not be properly delayed!");
                c.track(std::format("Audio sync mismatch (packet timestamp) for '{}' ({}): calculated {:+.3f}ms vs "
                                    "first packet {:+.1f}ms (diff {:.1f}ms)",
                                    name, source, cut.delay_ms, first_ms, apart));
                return;
            } else {
                tolerance_ms = 100.0;
            }
        }
        const double apart = std::fabs(expected_ms - first_ms);
        if (apart <= tolerance_ms) {
            c.log(std::format("  ✓ '{}' ({}) first packet: {:+.1f}ms", name, source, first_ms));
            return;
        }
        c.remark(std::format("[WARNING] Audio sync mismatch (packet timestamp) for '{}' ({}):", name, source));
        c.log(std::format("          Expected first packet at: {:+.1f}ms", expected_ms));
        c.log(std::format("          Actual first packet at:  {:+.1f}ms", first_ms));
        c.log(std::format("          Difference:              {:.1f}ms", apart));
        c.log(std::format("          Tolerance used:          ±{:.0f}ms", tolerance_ms));
        c.log(std::format("          Sync mode:               {}", mode));
        c.log("          → Stream data may not be properly delayed!");
        if (mode == "allow_negative" && expected_ms < 0 && first_ms >= 0) {
            c.log("          NOTE: Expected negative delay in allow_negative mode, but got positive.");
            c.log("          This may indicate a muxing issue or chain correction problem.");
        }
        c.track(std::format("Audio sync mismatch (packet timestamp) for '{}' ({}): expected {:+.1f}ms vs first packet "
                            "{:+.1f}ms (diff {:.1f}ms, sync mode {})",
                            name, source, expected_ms, first_ms, apart, mode));
    }
};

// Where the last packet of a stream ends, read from `seek_s` on; nothing
// when no packet is found there.
std::optional<double> stream_end(Check &c, const std::string &selector, double seek_s) {
    const auto printed = c.metadata.run("ffprobe", {"-v", "quiet", "-print_format", "json", "-select_streams", selector,
                                                    "-show_entries", "packet=pts_time,duration_time", "-read_intervals",
                                                    // (an explicit end: ffprobe gives no packets for an interval
                                                    // without one when its error output is a pipe)
                                                    std::format("{}%+60", static_cast<int64_t>(seek_s)), c.output});
    if (!printed || printed->empty()) return std::nullopt;
    const json data = json::parse(*printed, nullptr, false);
    if (data.is_discarded()) return std::nullopt;
    double best = 0.0;
    bool any = false;
    for (const json &packet : list_at(&data, "packets")) {
        any = true;
        const json *pts = get(packet, "pts_time");
        if (!pts) continue;
        const std::optional<double> start = number(pts);
        if (!start) return std::nullopt;
        double end = *start;
        if (const json *length = get(packet, "duration_time"); truthy(length)) {
            const std::optional<double> seconds = number(length);
            if (!seconds) return std::nullopt;
            end += *seconds;
        }
        best = std::max(best, end);
    }
    if (!any || best <= 0) return std::nullopt;
    return best;
}

} // namespace

void check_audio_sync(Check &c) {
    if (!c.job.has_delays) {
        c.log("✅ No delays were calculated (single source or analysis skipped).");
        return;
    }
    const std::string &mode = c.job.sync_mode;
    c.log("[SYNC MODE] Validating delays for mode: " + mode);
    if (mode == "allow_negative")
        c.log("[SYNC MODE] Negative delays are allowed in this mode - validation adjusted accordingly.");

    std::vector<const mux::PlanItem *> items;
    for (const mux::PlanItem &item : c.job.items)
        if (item.track.type == mux::TrackType::Audio) items.push_back(&item);

    // Audio of another source that starts at another time in its file than the track the source's delay was
    // measured on: only that track's start is in the delay, so this one is off by the difference.
    for (const mux::PlanItem *item : items) {
        const std::string &source = item->track.source;
        if (source == "Source 1" || source == "External" || item->is_preserved) continue;
        const auto measured = c.job.correlation_track_ids.find(source);
        if (measured == c.job.correlation_track_ids.end() || item->track.id == measured->second) continue;
        const auto delays = c.job.container_delays.find(source);
        if (delays == c.job.container_delays.end()) continue;
        const auto own = delays->second.find(item->track.id), other = delays->second.find(measured->second);
        if (own == delays->second.end() || other == delays->second.end()) continue;
        const int64_t apart = own->second.value - other->second.value;
        if (apart == 0) continue;
        c.report(std::format("'{}' ({} track {}) starts {:+d} ms from the correlated track {} in its file; that "
                             "offset is not applied (it gets {}'s delay), so it plays {} ms {}",
                             name_or_track(*item, item->track.id), source, item->track.id, apart, measured->second,
                             source, apart < 0 ? -apart : apart, apart > 0 ? "early" : "late"));
    }

    std::vector<const json *> tracks;
    for (const json &track : list_at(&c.output_mkvmerge, "tracks"))
        if (text_or(&track, "type", "") == "audio") tracks.push_back(&track);
    if (tracks.size() != items.size()) {
        c.report(std::format("Audio track count mismatch! Expected {}, got {}.", items.size(), tracks.size()));
        return;
    }

    SyncCheck sync{c, mode};
    for (size_t i = 0; i < items.size(); ++i) {
        const mux::PlanItem &item = *items[i];
        // (a track the app cut in its own codec: the passthrough check looks at its frames' times, and what
        // the container states here would be Opus's pre-skip, no delay)
        if (item.mux_sync) {
            c.log(std::format("  ⓘ '{}' ({}) cut in its codec: timing checked by the passthrough audit",
                              name_or_track(item, item.track.id), item.track.source));
            continue;
        }
        const double expected_ms = c.expected_delay(item);
        sync.container_delay(item, *tracks[i], expected_ms);
        sync.first_packet(i, item, expected_ms, get(get(*tracks[i], "properties"), "audio_sampling_frequency"));
    }
    if (c.issues.empty()) c.log("✅ All audio sync delays verified correctly (dual verification passed).");
}

void check_audio_duration(Check &c) {
    size_t video_streams = 0, audio_streams = 0;
    for (const json &stream : list_at(c.output_ffprobe, "streams")) {
        const std::string type = text_or(&stream, "codec_type", "");
        video_streams += type == "video";
        audio_streams += type == "audio";
    }
    if (!video_streams || !audio_streams) return;
    const json *length = get(get(get(c.output_mkvmerge, "container"), "properties"), "duration");
    if (!length || !length->is_number()) return;
    // (the last 15 seconds are enough to find where each stream ends)
    const double seek_s = std::max(0.0, length->get<double>() / 1e9 - 15);

    const std::optional<double> video_end = stream_end(c, "v:0", seek_s);
    if (!video_end) {
        c.log("[INFO] Could not determine video end time — skipping.");
        return;
    }
    c.log(std::format("  Video ends at {:.3f}s", *video_end));

    std::vector<const mux::PlanItem *> items;
    for (const mux::PlanItem &item : c.job.items)
        if (item.track.type == mux::TrackType::Audio) items.push_back(&item);
    const auto label_of = [](const mux::PlanItem &item) {
        return audio::track_label(item.track.source, item.track.id, item.is_preserved);
    };
    // a track made FLAC whose end was trimmed to the sample; a track cut in its codec after the last unit that
    // starts before the video's end: how far it is to run past it, in seconds
    const auto end_trimmed = [&](const std::string &label) {
        return std::ranges::any_of(c.job.audio_results, [&](const audio::TrackOutcome &result) {
            return result.label == label && result.samples_trimmed_end != 0;
        });
    };
    const auto cut_overrun_s = [&](const std::string &label) -> std::optional<double> {
        std::optional<double> found;
        for (const audio::TrackOutcome &result : c.job.audio_results)
            if (result.label == label && result.cut && result.cut->end_overrun)
                found = static_cast<double>(result.cut->end_overrun->value) / 1e9;
        return found;
    };

    for (size_t i = 0; i < audio_streams; ++i) {
        const std::optional<double> audio_end = stream_end(c, std::format("a:{}", i), seek_s);
        if (!audio_end) continue;
        const mux::PlanItem *item = i < items.size() ? items[i] : nullptr;
        const std::string track = item
                                      ? std::format("{} ({})", name_or_track(*item, item->track.id), item->track.source)
                                      : std::format("Audio #{}", i + 1);
        const double over_s = *audio_end - *video_end;
        const std::string label = item ? label_of(*item) : "";

        if (const auto planned_s = cut_overrun_s(label)) {
            if (std::fabs(over_s - *planned_s) > 0.002)
                c.report(std::format("{} was cut at the video end in whole units to end {:+.1f} ms after it, but ends "
                                     "{:+.1f} ms from it ({:.3f}s vs {:.3f}s)",
                                     track, *planned_s * 1000, over_s * 1000, *audio_end, *video_end));
            else
                c.log(std::format("  {}: cut at the video end in its codec — ends at {:.3f}s (delta {:+.1f} ms, "
                                  "planned {:+.1f} ms, less than one unit)",
                                  track, *audio_end, over_s * 1000, *planned_s * 1000));
            continue;
        }
        if (item && item->delay_baked && end_trimmed(label)) {
            if (std::fabs(over_s) > 0.002)
                c.report(std::format("{} was trimmed to the video end but ends {:+.1f} ms from it ({:.3f}s vs {:.3f}s)",
                                     track, over_s * 1000, *audio_end, *video_end));
            else
                c.log(std::format("  {}: trimmed to the video end — ends at {:.3f}s (delta {:+.1f} ms)", track,
                                  *audio_end, over_s * 1000));
        } else if (over_s > 0.6) {
            const char *hint = !c.job.trim_audio_to_video_duration ? "Enable 'Trim audio to the video end' to trim it."
                               : item && item->track.source == "Source 1" ? "Source 1 audio is never trimmed."
                               : item && item->delay_baked ? "Converted but not trimmed; see the audio processing log."
                                                           : "Its codec is not cut by the app, or the cut was refused; "
                                                             "see the audio processing log.";
            c.report(std::format("{} extends {:.1f}s past the video end ({:.1f}s vs {:.1f}s). {}", track, over_s,
                                 *audio_end, *video_end, hint));
        } else {
            c.log(std::format("  {} ends at {:.3f}s — OK (delta {:+.3f}s)", track, *audio_end, over_s));
        }
    }
    if (c.issues.empty()) c.log("  All audio tracks end within video duration.");
}

} // namespace vsg::audit
