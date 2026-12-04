#include "SettingsLayout.h"

namespace {

const LayoutRow kPython[] = {
#include "settings_layout.inc"
};

const LayoutButton kButtons[] = {
#include "settings_buttons.inc"
};

const NativePlace kNative[] = {
    {"fonts.directory", "Storage & Tools", "Paths", "Fonts Directory:"},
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
