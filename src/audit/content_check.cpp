// Track content: every track of the output read back as one checksum and
// held against what went in (media/track_content.h). Not a check of the
// Python app's.
//
// A track the job did not change is held against the same track in its
// source file: that covers the extraction, the steps and the merge at once.
// A track the job changed (audio made a FLAC or cut, a script edited, a
// signs track made of another's lines) cannot equal its source, and is held
// against the file the step wrote and mkvmerge was given. Times are not part
// of a track's content, so a track that was only moved still equals its
// source; the checks of delays and frames are the ones that look at times.
//
// A codec counts only once it has been tried on real files through
// mkvextract and mkvmerge (the lists below). One that has not is still
// read, and its result is said with a warning that is no finding, so that
// it can be tried and added.

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <map>
#include <string_view>

#include "audit/check.h"
#include "base/pytext.h"
#include "media/track_content.h"

namespace vsg::audit {

namespace {

// Tried from a Matroska source through mkvextract and mkvmerge (2026-12-06:
// Blu-ray, DVD and web files; the forms are in media/track_content.h).
constexpr std::array<std::string_view, 15> kTried = {
    "h264",      "hevc",       "mpeg2video",        "av1",          "ac3", "aac", "opus", "dts", "flac", "pcm_s16le",
    "pcm_s24le", "pcm_bluray", "hdmv_pgs_subtitle", "dvd_subtitle", "ass"};
// Tried as the file a step writes, read by itself, against the track muxed
// from it. (An .aac file has a header on every frame that a Matroska track
// has not: no form for it yet.)
constexpr std::array<std::string_view, 9> kTriedAsFile = {
    "flac", "ac3", "dts", "opus", "pcm_s16le", "pcm_s24le", "hdmv_pgs_subtitle", "dvd_subtitle", "ass"};

bool among(std::span<const std::string_view> list, const std::string &codec) {
    return std::ranges::find(list, codec) != list.end();
}

std::string facts(const media::TrackContent &t) {
    return std::format("{} bytes, {} {}, {}", with_commas(t.bytes), with_commas(t.units),
                       t.form == "bytes" ? "packets" : t.form, t.digest);
}

std::string lower_extension(const std::string &path) {
    const size_t dot = path.rfind('.');
    return dot == std::string::npos ? "" : py::lower_ascii(path.substr(dot));
}

} // namespace

void check_track_content(Check &c) {
    const auto started = std::chrono::steady_clock::now();
    c.log("  Each track's content is read from the output and held against what went in (times are not part of it).");

    const std::atomic<bool> *stop = c.metadata.tools().cancel;
    const auto output = media::track_contents(c.output, {}, stop);
    if (c.metadata.stopped()) return; // (Stop pressed: the job ends as stopped, nothing found)
    if (!output) {
        c.report(std::format("The output could not be read for its tracks' content: {}", output.error().text), true);
        return;
    }
    if (output->size() != c.job.items.size()) {
        c.report(std::format("Track count mismatch ({} planned, {} read from the file); content check skipped",
                             c.job.items.size(), output->size()));
        return;
    }

    // which tracks are held against their source: one read of each source file for all of them
    const auto from_source = [&](const mux::PlanItem &item) -> const std::string * {
        if (item.track.source == "External" || item.is_generated || item.perform_ocr) return nullptr;
        if (item.track.type == mux::TrackType::Audio &&
            (item.original_extracted_path || item.flac_converted || item.is_corrected || item.dialnorm_removed))
            return nullptr;
        return c.source_file(item.track.source);
    };
    std::map<std::string, std::vector<int>> wanted; // by source file
    for (const mux::PlanItem &item : c.job.items)
        if (const std::string *file = from_source(item)) wanted[*file].push_back(static_cast<int>(item.track.id));
    std::map<std::string, Result<std::vector<media::TrackContent>>> sources;
    for (const auto &[file, streams] : wanted) {
        sources.emplace(file, media::track_contents(file, streams, stop));
        if (c.metadata.stopped()) return;
    }

    size_t compared = 0, not_counted = 0;
    const size_t issues_before = c.issues.size();
    for (size_t i = 0; i < c.job.items.size(); i++) {
        const mux::PlanItem &item = c.job.items[i];
        const media::TrackContent &got = (*output)[i];
        const std::string label = std::format("Track {} ({} of {}, {})", i, mux::track_type_name(item.track.type),
                                              item.track.source, got.codec);
        if (got.odd) {
            c.report(
                std::format("{}: its content is not in the form of its codec ({}); not compared", label, got.odd_why));
            continue;
        }
        // mkvmerge was told to take the dialogue normalization out of this track: its frames are not the source's
        if (c.job.mkvmerge_removes_dialnorm && item.track.type == mux::TrackType::Audio && !item.dialnorm_removed &&
            !item.keep_dialnorm && py::upper_ascii(item.track.codec_id).find("AC3") != std::string::npos) {
            c.log(std::format("  - {}: not compared (mkvmerge removed its dialogue normalization) - {}", label,
                              facts(got)));
            continue;
        }

        // against the source
        std::string source_note;
        if (const std::string *file = from_source(item)) {
            const auto &read = sources.at(*file);
            const media::TrackContent *want = nullptr;
            if (read)
                for (const media::TrackContent &one : *read)
                    if (one.stream == item.track.id) want = &one;
            const std::string whose = std::format("{} track {}", item.track.source, item.track.id);
            if (!read || !want) {
                c.report(std::format("{}: {} could not be read to hold it against ({})", label, whose,
                                     read ? "no such track" : read.error().text));
                continue;
            }
            if (got.same_as(*want)) {
                if (among(kTried, got.codec)) {
                    c.log(std::format("  ✓ {}: {} - the same as {}", label, facts(got), whose));
                    compared++;
                } else {
                    c.remark(std::format("[WARNING] {}: {} - the same as {}, but the codec '{}' has not been tried "
                                         "with this check yet, so this does not count. Worth a trial on this file.",
                                         label, facts(got), whose, got.codec));
                    not_counted++;
                }
                continue;
            }
            // a subtitle track may have been changed by the job (styles, a rescale, lines left out): the file
            // the step wrote says. Any other track must equal its source.
            if (item.track.type != mux::TrackType::Subtitles) {
                if (!among(kTried, got.codec)) {
                    c.remark(std::format("[WARNING] {}: differs from {}, but the codec '{}' has not been tried with "
                                         "this check yet, so this does not count. Worth a trial on this file.\n"
                                         "      output: {}\n      source: {}",
                                         label, whose, got.codec, facts(got), facts(*want)));
                    not_counted++;
                    continue;
                }
                c.damaged++;
                c.report(std::format("{}: DIFFERENT from {}\n      output: {}\n      source: {}", label, whose,
                                     facts(got), facts(*want)),
                         true);
                continue;
            }
            source_note = std::format("; differs from {}, which the job changed", whose);
        }

        // against the file the step wrote
        if (!item.extracted_path) {
            c.log(std::format("  - {}: not compared (no file to hold it against) - {}", label, facts(got)));
            continue;
        }
        const std::string extension = lower_extension(*item.extracted_path);
        const bool readable =
            among(kTriedAsFile, got.codec) && (got.codec != "ass" || extension == ".ass" || extension == ".ssa");
        if (!readable) {
            c.remark(std::format("[WARNING] {}: not compared - a '{}' file ({}) has no form for this check yet{}. "
                                 "Worth a trial on this file. {}",
                                 label, got.codec, extension, source_note, facts(got)));
            not_counted++;
            continue;
        }
        // (a VobSub track is two files, and the plan names the pictures': the index beside it is the one read)
        const auto file = media::track_contents(
            extension == ".sub" ? py::path_with_suffix(*item.extracted_path, ".idx") : *item.extracted_path, {}, stop);
        if (c.metadata.stopped()) return;
        if (!file || file->empty()) {
            c.report(std::format("{}: the file it was merged from could not be read ({})", label,
                                 file ? "no track in it" : file.error().text));
            continue;
        }
        const char *step = item.track.type == mux::TrackType::Audio ? "audio" : "subtitle";
        if (got.same_as(file->front())) {
            c.log(std::format("  ✓ {}: {} - the same as the file the {} step wrote{}", label, facts(got), step,
                              source_note));
            compared++;
        } else {
            c.damaged++;
            c.report(std::format("{}: DIFFERENT from the file the {} step wrote ({})\n      output: {}\n      "
                                 "file:   {}",
                                 label, step, py::path_name(*item.extracted_path), facts(got), facts(file->front())),
                     true);
        }
    }

    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    if (c.issues.size() == issues_before)
        c.log(std::format("✅ {} of {} track(s) hold what went in{} ({:.0f} s).", compared, c.job.items.size(),
                          not_counted ? std::format("; {} not counted, see above", not_counted) : "", seconds));
}

} // namespace vsg::audit
