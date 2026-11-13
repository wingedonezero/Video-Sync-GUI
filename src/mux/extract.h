// Taking tracks and attachments out of a Matroska file with mkvextract. Port
// of the Python app's extract_tracks and extract_attachments
// (python/vsg_core/extraction/tracks.py, attachments.py): the same file
// names, the same commands, the same log lines and the same failure reports.

#ifndef VSG_MUX_EXTRACT_H
#define VSG_MUX_EXTRACT_H

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/error.h"
#include "media/run_tool.h"

namespace vsg::mux {

// The programs extraction runs: paths, or names to look up on PATH.
struct ExtractTools {
    std::string mkvmerge = "mkvmerge";
    std::string mkvextract = "mkvextract";
    std::string ffmpeg = "ffmpeg";
};

struct ExtractedTrack {
    int64_t id = 0;
    std::string type; // as mkvmerge names it
    std::string lang;
    std::string name;
    std::string path; // the file the track was written to
    std::string codec_id;
    std::string source; // the role it was extracted for ("Source 2")
};

// Extracts the file's tracks (all of them, or only the ids in
// specific_tracks) into temp_dir as
//     <role with _ for spaces>_track_<file's stem>_<id>.<extension by codec>
// A_MS/ACM audio cannot be extracted by mkvextract: ffmpeg copies it into a
// .wav, or failing that decodes it to PCM. Every file is checked afterwards.
//
// The error's text is the whole report for the user (which tracks failed,
// likely causes, what to try), as the Python app writes it.
Result<std::vector<ExtractedTrack>> extract_tracks(const std::string &mkv, const std::string &temp_dir,
                                                   const ExtractTools &tools, const std::string &role,
                                                   const std::optional<std::vector<int64_t>> &specific_tracks,
                                                   const media::ToolLogOptions &log,
                                                   const std::atomic<bool> *cancel = nullptr);

// Extracts the file's font attachments into temp_dir as
// <role>_att_<id>_<file name> and returns their paths. Which attachments are
// fonts is decided by MIME type and file extension. As in the Python app, a
// failing mkvextract is logged but not an error here: the paths are returned
// either way.
Result<std::vector<std::string>> extract_attachments(const std::string &mkv, const std::string &temp_dir,
                                                     const ExtractTools &tools, const std::string &role,
                                                     const media::ToolLogOptions &log,
                                                     const std::atomic<bool> *cancel = nullptr);

} // namespace vsg::mux

#endif
