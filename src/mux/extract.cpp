#include "mux/extract.h"

#include <algorithm>
#include <format>

#include <sys/stat.h>

#include "base/log.h"
#include "base/pytext.h"
#include "media/mkv_info.h"

namespace vsg::mux {

namespace {

const std::string kRule(80, '=');

// The file extension a track is extracted with, by its Matroska codec id.
// The order of the tests matters ("A_EAC3" before "A_AC3", any other
// "V_MPEG..." after the two named ones).
std::string extension_for(const std::string &type, const std::string &codec_id) {
    const std::string cid = py::upper_ascii(codec_id);
    auto has = [&](const char *part) { return cid.find(part) != std::string::npos; };
    if (type == "video") {
        if (has("V_MPEGH/ISO/HEVC")) return "h265";
        if (has("V_MPEG4/ISO/AVC")) return "h264";
        if (has("V_MPEG")) return "mpg";
        if (has("V_VP9")) return "vp9";
        if (has("V_AV1")) return "av1";
        return "bin";
    }
    if (type == "audio") {
        if (has("A_TRUEHD")) return "thd";
        if (has("A_EAC3")) return "eac3";
        if (has("A_AC3")) return "ac3";
        if (has("A_DTS")) return "dts";
        if (has("A_AAC")) return "aac";
        if (has("A_FLAC")) return "flac";
        if (has("A_OPUS")) return "opus";
        if (has("A_VORBIS")) return "ogg";
        if (has("A_PCM")) return "wav";
        return "bin";
    }
    if (type == "subtitles") {
        if (has("S_TEXT/ASS")) return "ass";
        if (has("S_TEXT/SSA")) return "ssa";
        if (has("S_TEXT/UTF8")) return "srt";
        if (has("S_HDMV/PGS")) return "sup";
        return "sub"; // VobSub and anything else
    }
    return "bin";
}

// The PCM format ffmpeg decodes an A_MS/ACM track to, by its bit depth.
std::string pcm_codec_for(std::optional<int64_t> bit_depth) {
    const int64_t bits = bit_depth.value_or(16);
    if (bits >= 64) return "pcm_f64le";
    if (bits >= 32) return "pcm_s32le";
    if (bits >= 24) return "pcm_s24le";
    return "pcm_s16le";
}

// A file's size, or nothing when it does not exist.
std::optional<int64_t> file_size(const std::string &path) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) return std::nullopt;
    return static_cast<int64_t>(st.st_size);
}

std::string replace_all(std::string text, std::string_view from, std::string_view to) {
    for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
        text.replace(at, from.size(), to);
    return text;
}

struct Spec { // one track mkvextract is asked for
    int64_t id;
    std::string path;
};

struct AcmJob {          // one A_MS/ACM track ffmpeg takes out
    int64_t audio_index; // its place among the audio tracks, for ffmpeg's -map 0:a:N
    int64_t id;
    std::string out;
    std::string pcm;
    std::string name;
};

const ExtractedTrack *track_with_id(const std::vector<ExtractedTrack> &tracks, int64_t id) {
    for (const ExtractedTrack &t : tracks)
        if (t.id == id) return &t;
    return nullptr;
}

// The report for a failed mkvextract run: which files are there, which are
// not, and what to try. The Python app's text, word for word.
std::string extraction_failed_report(const std::string &mkv, const std::string &temp_dir, const std::string &role,
                                     const std::vector<Spec> &specs, const std::vector<ExtractedTrack> &tracks) {
    std::vector<std::string> failed, successful;
    for (const Spec &spec : specs) {
        const ExtractedTrack *track = track_with_id(tracks, spec.id);
        if (!track) continue;
        const std::string name = !track->name.empty() ? track->name : std::format("Track {}", spec.id);
        const std::string kind = py::capitalize_ascii(track->type);
        const auto size = file_size(spec.path);
        if (size && *size > 0) {
            successful.push_back(std::format("  ✓ {} (ID {}, {}, {}, {}) [{:.1f} MB]", name, spec.id, kind, track->lang,
                                             track->codec_id, static_cast<double>(*size) / (1024.0 * 1024.0)));
        } else {
            failed.push_back(std::format("  ✗ {} (ID {}, {}, {}, {}) - {}", name, spec.id, kind, track->lang,
                                         track->codec_id, size ? "empty (0 bytes)" : "not created"));
        }
    }

    auto joined = [](const std::vector<std::string> &lines) {
        std::string out;
        for (size_t i = 0; i < lines.size(); i++) out += (i ? "\n" : "") + lines[i];
        return out;
    };

    std::string msg = "\n" + kRule + "\n";
    msg += "EXTRACTION FAILED\n";
    msg += kRule + "\n";
    msg += std::format("Source: {}\n", role);
    msg += std::format("File: {}\n", py::path_name(mkv));
    msg += std::format("Full Path: {}\n", mkv);
    msg += kRule + "\n\n";
    if (!successful.empty()) {
        msg += std::format("Successfully extracted ({} tracks):\n", successful.size());
        msg += joined(successful) + "\n\n";
    }
    if (!failed.empty()) {
        msg += std::format("❌ FAILED to extract ({} tracks):\n", failed.size());
        msg += joined(failed) + "\n\n";
        msg += "⚠️  The track(s) marked with ✗ above failed to extract.\n";
        msg += "    These specific tracks have issues and need investigation.\n\n";
    } else {
        msg += "⚠️  All tracks appear extracted, but mkvextract returned an error.\n";
        msg += "    This may indicate a warning or non-fatal issue.\n\n";
    }
    msg += "Possible causes:\n";
    msg += "  • Corrupted track data in the source file\n";
    msg += "  • Insufficient disk space in temp directory\n";
    msg += "  • Insufficient read/write permissions\n";
    msg += "  • Unsupported codec or malformed stream data\n";
    msg += "  • Hardware/storage errors (bad sectors)\n";
    msg += "  • File system issues (FAT32 4GB limit, etc.)\n\n";
    msg += "Troubleshooting:\n";
    msg += std::format("  1. Verify source integrity: mkvmerge -i \"{}\"\n\n", mkv);
    msg += "  2. Try extracting failed track(s) manually:\n";
    for (size_t i = 0; i < failed.size() && i < 3; i++) {
        // The Python app reads the id back out of its own line: the text
        // after the first "ID " up to the next "ID " or the first comma. A
        // track name that itself holds "ID " changes what that finds; kept.
        std::string id = failed[i];
        const size_t first = id.find("ID ");
        id = id.substr(first + 3);
        if (const size_t next = id.find("ID "); next != std::string::npos) id.resize(next);
        if (const size_t comma = id.find(','); comma != std::string::npos) id.resize(comma);
        msg += std::format("     mkvextract \"{}\" tracks {}:test_track_{}.bin\n", mkv, id, id);
    }
    msg += std::format("\n  3. Check disk space in: {}\n\n", temp_dir);
    msg += "  4. Try playing source file to check for corruption\n\n";
    msg += "  5. Check log file for detailed mkvextract error messages\n";
    msg += kRule + "\n";
    return msg;
}

} // namespace

Result<std::vector<ExtractedTrack>> extract_tracks(const std::string &mkv, const std::string &temp_dir,
                                                   const ExtractTools &tools, const std::string &role,
                                                   const std::optional<std::vector<int64_t>> &specific_tracks,
                                                   const media::ToolLogOptions &log, const std::atomic<bool> *cancel) {
    auto info = media::read_mkv_info(tools.mkvmerge, mkv, log, cancel);
    if (!info)
        return fail(Msg::ExtractNoStreamInfo, std::format("Could not get stream info for extraction from {}", mkv));

    std::vector<ExtractedTrack> tracks;
    std::vector<Spec> specs;
    std::vector<AcmJob> acm_jobs;
    const std::string safe_role = replace_all(role, " ", "_");
    const std::string stem = py::path_stem(mkv);
    int64_t audio_index = -1;

    for (const media::MkvTrack &track : info->tracks) {
        // The track's place among ALL the file's audio tracks, which is what
        // ffmpeg's -map 0:a:N counts. Counted before the chosen-tracks test
        // on purpose. The Python app counts after it, so with an earlier
        // audio track left out it points ffmpeg at a different track: on a
        // real file with audio ids 1 to 4, choosing only id 4 extracted the
        // audio of id 1 (docs/plans/native-rewrite.md, "Fixed here").
        if (track.type == "audio") audio_index++;
        if (specific_tracks &&
            std::find(specific_tracks->begin(), specific_tracks->end(), track.id) == specific_tracks->end())
            continue;

        std::string path = py::path_join(temp_dir, std::format("{}_track_{}_{}.{}", safe_role, stem, track.id,
                                                               extension_for(track.type, track.codec_id)));
        ExtractedTrack record{track.id, track.type, track.language, track.track_name, path, track.codec_id, role};

        if (track.type == "audio" && py::upper_ascii(track.codec_id).find("A_MS/ACM") != std::string::npos) {
            record.path = py::path_with_suffix(path, ".wav");
            // The first of the two that is there and not zero.
            std::optional<int64_t> bits = track.audio_bits_per_sample;
            if (!bits || *bits == 0) bits = track.bit_depth;
            acm_jobs.push_back({audio_index, track.id, record.path, pcm_codec_for(bits), track.track_name});
        } else {
            specs.push_back({track.id, path});
        }
        tracks.push_back(std::move(record));
    }

    if (!specs.empty()) {
        log_text(LogLevel::Info, "[{}] Extracting {} track(s) with mkvextract...", role, specs.size());
        std::vector<std::string> command = {tools.mkvextract, mkv, "tracks"};
        for (const Spec &spec : specs) command.push_back(std::format("{}:{}", spec.id, spec.path));

        if (!media::run_tool(command, log, cancel)) {
            log_text(LogLevel::Error, "[{}] [ERROR] mkvextract command failed!", role);
            return fail(Msg::ExtractFailed, extraction_failed_report(mkv, temp_dir, role, specs, tracks));
        }
        log_text(LogLevel::Ok, "[{}] ✓ Successfully extracted {} track(s)", role, specs.size());

        // mkvextract said it worked: every file must be there and not empty.
        std::vector<std::string> missing;
        for (const Spec &spec : specs) {
            const ExtractedTrack *track = track_with_id(tracks, spec.id);
            const std::string name = track ? track->name : std::format("Track {}", spec.id);
            const auto size = file_size(spec.path);
            if (!size)
                missing.push_back(std::format("  • {} (ID {}): File not created", name, spec.id));
            else if (*size == 0)
                missing.push_back(std::format("  • {} (ID {}): File is empty (0 bytes)", name, spec.id));
        }
        if (!missing.empty()) {
            std::string msg = "\n" + kRule + "\n";
            msg += "POST-EXTRACTION VERIFICATION FAILED\n";
            msg += kRule + "\n";
            msg += std::format("Source: {}\n", role);
            msg += std::format("File: {}\n", py::path_name(mkv));
            msg += kRule + "\n\n";
            msg += "Tracks failed verification:\n";
            for (size_t i = 0; i < missing.size(); i++) msg += (i ? "\n" : "") + missing[i];
            msg += "\n\nmkvextract reported success but some files are missing/empty.\n";
            msg += "This may indicate:\n";
            msg += "  • A bug in mkvextract\n";
            msg += "  • Filesystem issues (delayed writes, caching)\n";
            msg += "  • Antivirus interference\n";
            msg += "  • Disk I/O errors\n";
            msg += kRule + "\n";
            return fail(Msg::ExtractVerificationFailed, msg);
        }
    }

    for (const AcmJob &job : acm_jobs) {
        const std::string name = !job.name.empty() ? job.name : std::format("Track {}", job.id);
        log_text(LogLevel::Info, "[{}] Extracting A_MS/ACM track '{}' (ID {})...", role, name, job.id);
        const std::string map = std::format("0:a:{}", job.audio_index);
        const std::vector<std::string> copy = {tools.ffmpeg, "-y", "-v",  "error", "-nostdin", "-i",   mkv,
                                               "-map",       map,  "-vn", "-sn",   "-c:a",     "copy", job.out};
        if (media::run_tool(copy, log, cancel)) {
            log_text(LogLevel::Ok, "[{}] ✓ Extracted successfully", role);
            continue;
        }
        log_text(LogLevel::Info, "[{}] Stream copy refused. Falling back to PCM ({})...", role, job.pcm);
        const std::vector<std::string> decode = {tools.ffmpeg, "-y", "-v",  "error", "-nostdin", "-i",    mkv,
                                                 "-map",       map,  "-vn", "-sn",   "-acodec",  job.pcm, job.out};
        if (!media::run_tool(decode, log, cancel)) {
            std::string msg = "\n" + kRule + "\n";
            msg += "A_MS/ACM AUDIO EXTRACTION FAILED\n";
            msg += kRule + "\n";
            msg += std::format("Source: {}\n", role);
            msg += std::format("File: {}\n", py::path_name(mkv));
            msg += std::format("Track: {} (ID {})\n", name, job.id);
            msg += "Codec: A_MS/ACM\n";
            msg += kRule + "\n\n";
            msg += "Both stream copy and PCM conversion failed.\n\n";
            msg += "This track may:\n";
            msg += "  • Use an unsupported ACM codec variant\n";
            msg += "  • Be corrupted or have malformed headers\n";
            msg += "  • Require specific codec drivers\n\n";
            msg += "Troubleshooting:\n";
            msg += "  1. Try playing this audio track in VLC\n";
            msg += std::format("  2. Try: mkvextract \"{}\" tracks {}:test.wav\n", mkv, job.id);
            msg += "  3. Consider remuxing the source file\n";
            msg += kRule + "\n";
            return fail(Msg::ExtractAcmFailed, msg);
        }
        log_text(LogLevel::Ok, "[{}] ✓ Converted to {}", role, job.pcm);
    }
    return tracks;
}

namespace {

// Whether an attachment is a font, by its MIME type or its file name. The
// Python app's list of tests, in its order; some overlap, and all are kept.
bool is_font(const std::string &content_type, const std::string &file_name) {
    const std::string mime = py::lower_ascii(content_type), name = py::lower_ascii(file_name);
    auto mime_is = [&](std::initializer_list<const char *> values) {
        return std::any_of(values.begin(), values.end(), [&](const char *v) { return mime == v; });
    };
    auto name_ends = [&](std::initializer_list<const char *> endings) {
        return std::any_of(endings.begin(), endings.end(), [&](const char *e) { return name.ends_with(e); });
    };
    return mime.starts_with("font/") || mime.starts_with("application/font") ||
           mime.starts_with("application/x-font") ||
           mime_is({"application/x-truetype-font", "application/truetype", "font/ttf"}) ||
           mime_is({"application/vnd.ms-opentype", "application/opentype", "font/otf"}) ||
           mime_is({"application/font-woff", "font/woff", "font/woff2"}) ||
           mime_is({"application/postscript", "application/x-font-type1"}) ||
           (mime_is({"application/octet-stream", "binary/octet-stream"}) &&
            name_ends({".ttf", ".otf", ".ttc", ".woff", ".woff2"})) ||
           mime.find("font") != std::string::npos || mime.find("truetype") != std::string::npos ||
           mime.find("opentype") != std::string::npos ||
           name_ends({".ttf", ".otf", ".ttc", ".woff", ".woff2", ".eot", ".fon", ".fnt", ".pfb", ".pfa"});
}

} // namespace

Result<std::vector<std::string>> extract_attachments(const std::string &mkv, const std::string &temp_dir,
                                                     const ExtractTools &tools, const std::string &role,
                                                     const media::ToolLogOptions &log,
                                                     const std::atomic<bool> *cancel) {
    std::vector<std::string> files;
    auto info = media::read_mkv_info(tools.mkvmerge, mkv, log, cancel);
    if (!info) return files; // nothing readable: no attachments, as the Python app answers

    std::vector<std::string> specs;
    for (const media::MkvAttachment &attachment : info->attachments) {
        if (!is_font(attachment.content_type, attachment.file_name)) continue;
        // The role goes into the name as it is, spaces included.
        std::string path =
            py::path_join(temp_dir, std::format("{}_att_{}_{}", role, attachment.id, attachment.file_name));
        specs.push_back(std::format("{}:{}", attachment.id, path));
        files.push_back(std::move(path));
    }

    if (specs.empty()) {
        log_text(LogLevel::Info, "[Attachments] Found {} attachments, but none were identified as fonts.",
                 info->attachments.size());
        return files;
    }
    log_text(LogLevel::Info, "[Attachments] Found {} attachments, extracting {} font file(s)...",
             info->attachments.size(), specs.size());
    std::vector<std::string> command = {tools.mkvextract, mkv, "attachments"};
    command.insert(command.end(), specs.begin(), specs.end());
    // The result is not looked at here either: a font that did not come out
    // is found (or missed) by whoever uses the paths.
    (void)media::run_tool(command, log, cancel);
    return files;
}

} // namespace vsg::mux
