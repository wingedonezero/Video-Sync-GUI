#include "base/folders.h"

#include <filesystem>

namespace vsg {

std::string default_settings_file(const std::string &program_dir) {
    return program_dir + "/.config/vsg.toml";
}

Folders resolve_folders(const Settings &settings, const std::string &program_dir, const std::string &settings_file) {
    namespace fs = std::filesystem;
    const auto set_or = [&](const char *name, const std::string &otherwise) {
        const std::string &value = settings.get_text(name);
        return value.empty() ? otherwise : value;
    };
    Folders f;
    f.programs = program_dir;
    f.config = program_dir + "/.config";
    std::error_code ec;
    f.logs = (fs::absolute(settings_file, ec).parent_path() / "logs").string();
    f.output = set_or("paths.output_folder", program_dir + "/sync_output");
    f.temp = set_or("paths.temp_root", program_dir + "/temp_work");
    f.ocr = set_or("ocr.config_dir", f.config + "/ocr");
    // a fonts folder that is named and not there counts as not named (the Python app's rule)
    const std::string &fonts = settings.get_text("fonts.directory");
    f.fonts = !fonts.empty() && fs::exists(fonts, ec) ? fonts : f.config + "/fonts";
    f.ocr_model = set_or("ocr.model_dir", f.config + "/models/ocr/PaddleOCR-VL-1.5-transformers");
    f.separation_models = set_or("analysis.source_separation_model_dir", f.config + "/models/separation");
    f.frame_models = set_or("video_verified.model_dir", f.config + "/models/sscd");
    f.speech_model = f.config + "/models/silero_vad";
    return f;
}

std::vector<Folder> Folders::all() const {
    return {
        {"programs", programs, "the programs", false},
        {"config", config, "what the app is set up with", true},
        {"logs", logs, "the app's own log files", true},
        {"output", output, "what jobs write", true},
        {"temp", temp, "work files, and the layouts of the jobs in the queue", true},
        {"ocr", ocr, "the OCR rules and word lists", true},
        {"fonts", fonts, "fonts", true},
        {"ocr_model", ocr_model, "the OCR model", false},
        {"separation_models", separation_models, "the source separation models", false},
        {"frame_models", frame_models, "the model that describes pictures (video-verified sync)", false},
        {"speech_model", speech_model, "the model that hears speech (stepping correction)", false},
    };
}

} // namespace vsg
