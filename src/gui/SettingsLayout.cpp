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
