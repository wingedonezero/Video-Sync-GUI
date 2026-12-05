// The check of the tracks the app cut in their own codec, against the output.
//
// Without the frame-by-frame setting: each cut track's first frame sits at
// the delay mkvmerge was given for it, read from the track list the audit
// already has. With it: mkvextract writes every cut track back out of the
// output, with each frame's time; the track must be the file the app wrote
// (byte for byte; AAC by its payloads, since mkvextract writes the ADTS
// headers anew), the first frame must sit at exactly the given delay, and
// every frame of a codec cut by bytes within half a millisecond of its exact
// time. Packets, not a decode: a decode passes every bad start this is here
// to catch.
//
// Port of the Python app's postprocess/auditors/audio_passthrough.py.

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>

#include "audio/frames.h"
#include "audio/ogg_opus.h"
#include "audio/passthrough.h"
#include "audit/check.h"
#include "base/pytext.h"
#include "media/hash.h"

namespace vsg::audit {

namespace {

namespace fs = std::filesystem;

struct CutTrack {
    const mux::PlanItem *item = nullptr;
    const audio::PassthroughCut *cut = nullptr;
    const json *track = nullptr; // the output's track, as mkvmerge lists it
    std::string name;            // "<name or Track n> (<source>)"
};

// The SHA-256 of a file, or of `length` bytes of it from `start`; nothing
// when it cannot be read.
std::optional<std::string> sum_of(const std::string &path, int64_t start = 0, int64_t length = -1) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return std::nullopt;
    file.seekg(start);
    media::Sha256 sum;
    std::vector<char> piece(8 * 1024 * 1024);
    int64_t left = length;
    while (left != 0) {
        const std::streamsize want =
            left < 0 ? static_cast<std::streamsize>(piece.size())
                     : static_cast<std::streamsize>(std::min<int64_t>(left, static_cast<int64_t>(piece.size())));
        file.read(piece.data(), want);
        const std::streamsize got = file.gcount();
        if (got <= 0) break;
        sum.update({reinterpret_cast<const uint8_t *>(piece.data()), static_cast<size_t>(got)});
        if (left > 0) left -= got;
    }
    return sum.hex();
}

// An AAC file's frames without their ADTS headers: how many, and their sum.
std::optional<std::pair<size_t, std::string>> aac_payloads(const std::string &path) {
    const auto map = audio::parse_frame_file(audio::FrameFamily::Aac, path);
    std::ifstream file(path, std::ios::binary);
    if (!map || !file) return std::nullopt;
    media::Sha256 sum;
    std::vector<uint8_t> frame;
    for (size_t i = 0; i < map->units(); ++i) {
        frame.resize(static_cast<size_t>(map->size[i]));
        file.seekg(map->pos[i]);
        file.read(reinterpret_cast<char *>(frame.data()), static_cast<std::streamsize>(frame.size()));
        if (static_cast<size_t>(file.gcount()) != frame.size() || frame.size() < 2) return std::nullopt;
        // (a header is 7 bytes, or 9 with a checksum)
        const size_t header = std::min<size_t>(frame[1] & 1 ? 7 : 9, frame.size());
        sum.update(std::span<const uint8_t>(frame).subspan(header));
    }
    return std::pair(map->units(), sum.hex());
}

// A time of a timestamps_v2 file ("1234.567"), in billionths of a
// millisecond; nothing for what is no such number.
std::optional<__int128> time_of(std::string_view text) {
    bool negative = false;
    if (!text.empty() && (text.front() == '-' || text.front() == '+')) {
        negative = text.front() == '-';
        text.remove_prefix(1);
    }
    const size_t point = text.find('.');
    const std::string_view whole = text.substr(0, point);
    const std::string_view part = point == std::string_view::npos ? std::string_view() : text.substr(point + 1);
    if ((whole.empty() && part.empty()) || part.size() > 9) return std::nullopt;
    __int128 value = 0;
    for (const char digit : whole) {
        if (digit < '0' || digit > '9') return std::nullopt;
        value = value * 10 + (digit - '0');
    }
    for (size_t i = 0; i < 9; ++i) {
        if (i < part.size() && (part[i] < '0' || part[i] > '9')) return std::nullopt;
        value = value * 10 + (i < part.size() ? part[i] - '0' : 0);
    }
    return negative ? -value : value;
}
inline constexpr int64_t kPerMs = 1'000'000'000; // billionths in a millisecond

// The frame times of a timestamps_v2 file (its last line is the end of the
// last frame and is left out); nothing when a line is no time.
std::optional<std::vector<__int128>> read_times(const std::string &path) {
    std::ifstream file(path, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(file)), {});
    std::vector<__int128> times;
    for (const std::string &line : py::splitlines(text)) {
        const std::string trimmed = py::strip(line);
        if (trimmed.empty() || line.starts_with("#")) continue;
        const auto time = time_of(trimmed);
        if (!time) return std::nullopt;
        times.push_back(*time);
    }
    if (!times.empty()) times.pop_back();
    return times;
}

std::string ms_text(__int128 billionths) {
    return std::format("{:.3f}", py::int_true_divide(billionths, kPerMs));
}

struct PassthroughCheck {
    Check &c;
    __int128 half_scale = 0; // half the output's timestamp unit, in billionths of a millisecond

    // ---- without the frame-by-frame setting ----
    void first_frames(const std::vector<CutTrack> &cuts) {
        for (const CutTrack &one : cuts) {
            const json *first = get(get(*one.track, "properties"), "minimum_timestamp");
            if (!first || !first->is_number()) {
                c.log(std::format("  ⓘ {}: no first timestamp reported; check skipped", one.name));
                continue;
            }
            const __int128 first_ns = first->get<int64_t>();
            const __int128 apart = first_ns * 1000 - static_cast<__int128>(one.cut->sync.value) * kPerMs;
            if ((apart < 0 ? -apart : apart) > half_scale)
                c.report(std::format("{}: first frame at {:.3f} ms, expected {} ms", one.name,
                                     py::int_true_divide(first_ns, 1'000'000), one.cut->sync.value));
            else
                c.log(std::format("  ✓ {}: first frame at {} ms (frame-by-frame check off: Options → Merge Behavior → "
                                  "'Verify audio cut in its codec')",
                                  one.name, one.cut->sync.value));
        }
    }

    // ---- with it ----
    void every_frame(const std::vector<CutTrack> &cuts) {
        const std::string work = py::path_join(c.job.temp, "passthrough_audit");
        std::error_code ignored;
        fs::create_directories(work, ignored);
        // Only a track the app wrote anew is taken out: one that is as it was extracted is the very file
        // mkvmerge was given, and only its frames' times are to be checked.
        std::vector<std::string> args{c.output};
        std::vector<int64_t> ids;
        for (const CutTrack &one : cuts) {
            const json *id = get(*one.track, "id");
            ids.push_back(id && id->is_number_integer() ? id->get<int64_t>() : -1);
        }
        bool any_rewritten = false;
        for (size_t i = 0; i < cuts.size(); ++i) {
            if (!cuts[i].cut->output) continue;
            if (!any_rewritten) args.push_back("tracks");
            any_rewritten = true;
            args.push_back(std::format("{}:{}", ids[i], py::path_join(work, std::format("{}.track", ids[i]))));
        }
        args.push_back("timestamps_v2");
        for (const int64_t id : ids)
            args.push_back(std::format("{}:{}", id, py::path_join(work, std::format("{}.times", id))));
        c.metadata.run("mkvextract", args);
        for (size_t i = 0; i < cuts.size(); ++i)
            one_track(cuts[i], py::path_join(work, std::format("{}.track", ids[i])),
                      py::path_join(work, std::format("{}.times", ids[i])));
        fs::remove_all(work, ignored);
    }

    void one_track(const CutTrack &one, const std::string &extracted, const std::string &times_path) {
        const audio::PassthroughCut &cut = *one.cut;
        std::error_code ignored;
        if (!one.item->extracted_path || !fs::exists(*one.item->extracted_path, ignored)) {
            c.log(std::format("  ⓘ {}: muxed file no longer on disk; check skipped", one.name));
            return;
        }
        const std::string &written = *one.item->extracted_path;
        if (!fs::exists(times_path, ignored) || (cut.output && !fs::exists(extracted, ignored))) {
            c.report(one.name + ": could not extract it from the final file");
            return;
        }
        const auto times = read_times(times_path);
        if (!times) {
            c.report(one.name + ": the frame times mkvextract wrote could not be read");
            return;
        }
        const bool by_samples = cut.kind == audio::PassthroughKind::Pcm || cut.kind == audio::PassthroughKind::Opus;
        std::vector<std::string> problems =
            same_as_written(cut, written, cut.output ? &extracted : nullptr, times->size());
        const __int128 sync = static_cast<__int128>(cut.sync.value) * kPerMs;
        const auto apart = [](__int128 a, __int128 b) { return a > b ? a - b : b - a; };
        if (times->empty() || apart(times->front(), sync) > half_scale)
            problems.push_back(std::format("first frame at {}, expected {} ms",
                                           times->empty() ? "nothing" : ms_text(times->front()) + " ms",
                                           cut.sync.value));
        else if (problems.empty() && !by_samples)
            if (auto late = first_off_time(cut, written, *times)) problems.push_back(std::move(*late));

        if (problems.empty()) {
            c.log(std::format("  ✓ {}: {} frames identical to the cut file, first at {} ms, every frame within half a "
                              "ms of its exact time",
                              one.name, times->size(), cut.sync.value));
            return;
        }
        for (const std::string &problem : problems) c.report(one.name + ": " + problem);
    }

    // The track taken out of the output is what the app wrote (no `extracted`:
    // the track was not written anew, only its count of frames is checked).
    static std::vector<std::string> same_as_written(const audio::PassthroughCut &cut, const std::string &written,
                                                    const std::string *extracted, size_t frames) {
        const auto family = audio::frame_family(cut.kind);
        const auto units_of = [&]() -> std::optional<size_t> {
            if (!family) return std::nullopt;
            const auto map = audio::parse_frame_file(*family, written);
            return map ? std::optional(map->units()) : std::nullopt;
        };
        if (!extracted) {
            if (!family) return {};
            const auto units = units_of();
            if (units == frames) return {};
            return {std::format("{} frames in the file, {} units", frames, units.value_or(0))};
        }
        if (cut.kind == audio::PassthroughKind::Opus) {
            const auto ours = audio::read_ogg_opus(written), theirs = audio::read_ogg_opus(*extracted);
            if (!ours || !theirs || ours->packets != theirs->packets)
                return {"Opus packets differ from the written file"};
            return {};
        }
        if (cut.kind == audio::PassthroughKind::Pcm) {
            const auto ours = audio::read_wav_layout(written), theirs = audio::read_wav_layout(*extracted);
            if (!ours || !theirs || ours->data_bytes != theirs->data_bytes ||
                sum_of(written, ours->data_offset, ours->data_bytes) !=
                    sum_of(*extracted, theirs->data_offset, theirs->data_bytes))
                return {"PCM samples differ from the written file"};
            return {};
        }
        if (cut.kind == audio::PassthroughKind::Aac) {
            const auto ours = aac_payloads(written), theirs = aac_payloads(*extracted);
            if (!ours || ours != theirs) return {"AAC frames differ from the written file"};
            return {};
        }
        const auto ours = sum_of(written), theirs = sum_of(*extracted);
        if (!ours || ours != theirs) return {"the track is not byte-identical to the written file"};
        const auto units = units_of();
        if (units != frames) return {std::format("{} frames in the file, {} units written", frames, units.value_or(0))};
        return {};
    }

    // The first frame that is further than half a millisecond from its exact
    // time (the delay plus the samples before it).
    static std::optional<std::string> first_off_time(const audio::PassthroughCut &cut, const std::string &written,
                                                     const std::vector<__int128> &times) {
        const auto map = audio::parse_frame_file(*audio::frame_family(cut.kind), written);
        if (!map || map->rate <= 0) return "its frames could not be read to check their times";
        __int128 samples = 0;
        for (size_t i = 0; i < times.size() && i < map->samples.size(); ++i) {
            // t - (sync + samples * 1000 / rate), over the common denominator
            const __int128 exact_over_rate = static_cast<__int128>(cut.sync.value) * map->rate + samples * 1000;
            const __int128 apart = times[i] * map->rate - exact_over_rate * kPerMs;
            if ((apart < 0 ? -apart : apart) * 2 > static_cast<__int128>(kPerMs) * map->rate)
                return std::format("frame {} at {} ms, exact time {:.3f} ms", i, ms_text(times[i]),
                                   py::int_true_divide(exact_over_rate, map->rate));
            samples += map->samples[i].value;
        }
        return std::nullopt;
    }
};

} // namespace

void check_audio_passthrough(Check &c) {
    for (const std::string &entry : c.job.passthrough_cut_failures)
        c.report("Not cut by the app (mkvmerge --sync as before): " + entry);
    for (const std::string &entry : c.job.passthrough_warnings) c.report(entry);

    // (a cut is recorded only when it was made; a track whose FLAC was refused can carry one too)
    const auto cut_of = [&c](const std::string &label) -> const audio::PassthroughCut * {
        const audio::PassthroughCut *found = nullptr;
        for (const audio::TrackOutcome &result : c.job.audio_results)
            if (result.label == label && result.cut) found = &*result.cut;
        return found;
    };
    if (std::ranges::none_of(c.job.audio_results, [](const audio::TrackOutcome &r) { return r.cut.has_value(); })) {
        c.log("No tracks were cut in their codec.");
        return;
    }
    std::vector<const mux::PlanItem *> items;
    for (const mux::PlanItem &item : c.job.items)
        if (item.track.type == mux::TrackType::Audio) items.push_back(&item);
    std::vector<const json *> tracks;
    for (const json &track : list_at(&c.output_mkvmerge, "tracks"))
        if (text_or(&track, "type", "") == "audio") tracks.push_back(&track);
    if (items.size() != tracks.size()) {
        c.report(std::format("Audio track count mismatch ({} planned, {} in the file); passthrough check skipped",
                             items.size(), tracks.size()));
        return;
    }
    std::vector<CutTrack> cuts;
    for (size_t i = 0; i < items.size(); ++i) {
        const mux::PlanItem &item = *items[i];
        if (const audio::PassthroughCut *cut =
                cut_of(audio::track_label(item.track.source, item.track.id, item.is_preserved)))
            cuts.push_back(
                {&item, cut, tracks[i], std::format("{} ({})", name_or_track(item, item.track.id), item.track.source)});
    }
    if (cuts.empty()) return;

    // (times are stored rounded to the file's unit: a millisecond in a file with video)
    const json *scale = get(get(get(c.output_mkvmerge, "container"), "properties"), "timestamp_scale");
    const int64_t scale_ns = truthy(scale) && scale->is_number() ? scale->get<int64_t>() : 1'000'000;
    PassthroughCheck check{c, static_cast<__int128>(scale_ns) * 1000 / 2};
    if (c.job.verify_passthrough_frames)
        check.every_frame(cuts);
    else
        check.first_frames(cuts);
    if (c.issues.empty())
        c.log(c.job.verify_passthrough_frames ? "✅ Every passthrough cut is in the file exactly as written."
                                              : "✅ Every passthrough cut starts where planned.");
}

} // namespace vsg::audit
