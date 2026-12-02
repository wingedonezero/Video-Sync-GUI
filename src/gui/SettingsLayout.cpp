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
    for (const QString &name : native) {
        const qsizetype dot = name.indexOf(QLatin1Char('.'));
        const QString group = name.left(dot), key = name.mid(dot + 1);
        // the same name in any group ("dense_window_s", "output_folder"), or the group in front ("ocr_font_name",
        // "log_compact")
        if (key == python || group + QLatin1Char('_') + key == python) return name;
    }
    return {};
}
