// The folders the app keeps things in, in one place. Next to the programs:
//
//   .config/            what the app is set up with
//     vsg.toml          the settings
//     logs/             the app's own log files
//     ocr/              the OCR rules and word lists
//     fonts/            fonts
//     models/           the models (ocr, separation, sscd)
//   sync_output/        what jobs write, unless a setting says elsewhere
//   temp_work/          work files, unless a setting says elsewhere
//
// As the Python app has them (its .config, sync_output and temp_work), but
// for the settings file, which is inside .config here, and the models, which
// are all under .config/models. A setting moves one folder; the logs are
// always beside the settings file in use, so a second settings file (a
// test, another set-up) has its own logs.

#ifndef VSG_BASE_FOLDERS_H
#define VSG_BASE_FOLDERS_H

#include <string>
#include <vector>

#include "base/settings.h"

namespace vsg {

struct Folder {
    std::string name; // "config", "logs", "output", ...
    std::string path;
    std::string use;   // what it is for, in a few words
    bool made = false; // made when the app starts with a window (the others when first needed)
};

struct Folders {
    std::string programs;          // where the programs are
    std::string config;            // .config next to them
    std::string logs;              // the app's logs: beside the settings file
    std::string output;            // paths.output_folder
    std::string temp;              // paths.temp_root
    std::string ocr;               // ocr.config_dir
    std::string fonts;             // fonts.directory
    std::string ocr_model;         // ocr.model_dir
    std::string separation_models; // analysis.source_separation_model_dir
    std::string frame_models;      // video_verified.model_dir
    std::string speech_model;      // the speech detector's (stepping correction); no setting names it

    std::vector<Folder> all() const;
};

// The settings file when none is named: .config/vsg.toml next to the programs.
std::string default_settings_file(const std::string &program_dir);

// Every folder, from the settings in effect.
Folders resolve_folders(const Settings &settings, const std::string &program_dir, const std::string &settings_file);

} // namespace vsg

#endif
