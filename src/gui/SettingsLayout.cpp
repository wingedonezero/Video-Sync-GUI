#include "SettingsLayout.h"

namespace {

const LayoutRow kPython[] = {
#include "settings_layout.inc"
};

const LayoutButton kButtons[] = {
#include "settings_buttons.inc"
};

// Controls of the Python window that are not shown here, and why.
const char *const kLeftOut[] = {
    // set here under another name
    "ffmpeg_dir",     // tools.ffmpeg and tools.ffprobe, a path each
    "videodiff_path", // the comparison is built in (analysis.videodiff_*)
    "logs_folder",    // the app's folders are fixed (vsg folders)
    // always so here: one OCR engine is ported, and GPU work always runs in the worker program
    "ocr_engine_vobsub",
    "ocr_engine_pgs",
    "correlation_run_in_subprocess",
    "video_verified_run_in_subprocess",
    // read by nothing in the Python app either: a row's own "Perform OCR" tick decides
    "ocr_enabled",
    // read by nothing in the Python app either: drift is always looked for and logged
    "log_audio_drift",
    // stored by the Python app and never read: a user's own words are the OCR folder's user dictionary and names
    "ocr_custom_wordlist_path",
    // not used by a job, there or here: a track is read in its own language, and what OCR makes of it is ASS
    "ocr_language",
    "ocr_output_format",
    // read by nothing in the Python app either
    "stepping_triage_std_dev_ms",
    // always so here: the pictures are described in the worker program
    "stepping_frame_refinement_run_in_subprocess",
    // the drift corrections' resampler, which nothing runs (drift is found and reported, not corrected)
    "segment_resample_engine",
    "segment_rb_pitch_correct",
    "segment_rb_transients",
    "segment_rb_smoother",
    "segment_rb_pitchq",
};

const NativePlace kNative[] = {
    {"fonts.directory", "Storage & Tools", "Paths", "Fonts Directory:"},
    {"fonts.add_from_jobs", "Storage & Tools", "Paths", "Keep Fonts Found by Jobs"},
    {"ocr.config_dir", "Storage & Tools", "Paths", "OCR Rules and Word Lists:"},
    {"analysis.stepping_seam_placement", "Stepping Correction", "Boundary Refinement",
     "Find Each Edit's Place by the Seam"},
    {"mux.verify_track_content", "Merge Behavior", "Post-Merge Finalization",
     "Hold every track's content against what went in"},
    {"video_verified.picture_map", "Subtitles", "Video-Verified Settings (Sliding-Window Matcher)",
     "Picture Map for Interlaced Sources (experimental)"},
    {"video_verified.picture_map_shift_first", "Subtitles", "Video-Verified Settings (Sliding-Window Matcher)",
     "Picture Map: One Shift, Then Each Time on Its Frame"},
    {"tools.mkvmerge", "Storage & Tools", "Tools", "mkvmerge:"},
    {"tools.mkvextract", "Storage & Tools", "Tools", "mkvextract:"},
    {"tools.mkvpropedit", "Storage & Tools", "Tools", "mkvpropedit:"},
    {"tools.ffmpeg", "Storage & Tools", "Tools", "ffmpeg:"},
    {"tools.ffprobe", "Storage & Tools", "Tools", "ffprobe:"},
    {"tools.mediainfo", "Storage & Tools", "Tools", "mediainfo:"},
    {"ocr.model_dir", "Storage & Tools", "Models", "OCR Model Folder:"},
    {"video_verified.model_dir", "Storage & Tools", "Models", "Frame Model Folder (video-verified):"},
    {"gpu.device", "Storage & Tools", "GPU", "GPU Device:"},
    {"gpu.memory_share", "Storage & Tools", "GPU", "Share of GPU Memory:"},
    {"analysis.source_separation_timeout", "Analysis", "Step 1: Audio Pre-Processing", "Separation Timeout (s):"},
    {"analysis.min_accepted_pct", "Analysis", "Step 2: Core Analysis Engine", "Minimum Accepted Windows (%):"},
    {"analysis.videodiff_sample_fps", "Analysis", "VideoDiff", "Sample Rate (fps):"},
    {"analysis.videodiff_match_threshold", "Analysis", "VideoDiff", "Match Threshold:"},
    {"analysis.videodiff_min_matches", "Analysis", "VideoDiff", "Minimum Matches:"},
    {"analysis.videodiff_inlier_threshold_ms", "Analysis", "VideoDiff", "Inlier Threshold (ms):"},
    {"ocr.spell_checker", "OCR", "Post-Processing", "Look for unknown words with the spell checker"},
    {"ocr.font_name_sd", "OCR", "Output", "SD Font (Source 1 under 1080p):"},
    {"log.level", "Logging", "Log Output", "Lines Shown:"},
    {"log.tail_lines", "Logging", "Log Output", "Tail Lines on Success:"},
    {"log.archive_logs", "Logging", "Log Output", "Archive a batch's logs to a zip file when it has finished"},
};

} // namespace

std::span<const LayoutRow> pythonLayout() {
    return kPython;
}

std::span<const NativePlace> nativePlaces() {
    return kNative;
}

std::span<const LayoutButton> pythonButtons() {
    return kButtons;
}

QString noteUnderHeading(const QString &heading) {
    static const std::pair<const char *, const char *> notes[] = {
        {"Detection Settings", "How timing clusters are detected from dense correlation data"},
        {"Quality Validation", "Which detected timing clusters are considered valid"},
        {"Boundary Refinement", "How splice points are placed at each transition zone"},
        {"Quality Assurance", "Post-correction verification via fresh dense correlation"},
    };
    for (const auto &[name, note] : notes)
        if (heading == QLatin1String(name)) return QString::fromUtf8(note);
    return {};
}

QString noteBefore(const QString &python) {
    static const std::pair<const char *, const char *> notes[] = {
        {"stepping_min_cluster_percentage", "Custom Quality Thresholds (for 'custom' mode):"},
        {"stepping_transient_detection_enabled", "Transient Detection (click prevention):"},
        {"stepping_snap_to_video_frames", "Video Keyframe Snapping (optional):"},
        {"stepping_frame_refinement_enabled", "Frame-Precision Refinement (optional):"},
    };
    for (const auto &[name, note] : notes)
        if (python == QLatin1String(name)) return QString::fromUtf8(note);
    return {};
}

QStringList numberList(const QString &python) {
    if (python == QLatin1String("video_verified_hash_size"))
        return {QStringLiteral("8"), QStringLiteral("16"), QStringLiteral("32"), QStringLiteral("64")};
    return {};
}

bool leftOut(const QString &python) {
    for (const char *name : kLeftOut)
        if (python == QLatin1String(name)) return true;
    return false;
}

int leftOutCount() {
    return static_cast<int>(std::size(kLeftOut));
}

QString nativeFor(const QString &python, const QStringList &native) {
    // the group in front ("ocr_font_name", "log_compact", "subtitle_sync_mode") ...
    for (const QString &name : native)
        if (QString(name).replace(QLatin1Char('.'), QLatin1Char('_')) == python) return name;
    // ... or the same name in any group ("dense_window_s", "output_folder"), unless that setting is another
    // Python setting's by its group ("subtitle.sync_mode" is "subtitle_sync_mode", not the audio's "sync_mode")
    for (const QString &name : native) {
        const QString key = name.mid(name.indexOf(QLatin1Char('.')) + 1);
        if (key != python) continue;
        const QString whole = QString(name).replace(QLatin1Char('.'), QLatin1Char('_'));
        bool anothers = false;
        for (const LayoutRow &row : kPython) anothers = anothers || whole == QLatin1String(row.python);
        if (!anothers) return name;
    }
    return {};
}
