// mkvmerge's arguments for a merge plan: the track order, and for each track
// its language, name, delay and flags. Port of the Python app's
// MkvmergeOptionsBuilder (python/vsg_core/mux/options_builder.py); for the
// same plan and settings it gives the same tokens, checked against the Python
// app's own output (tests/test_mux_options.py).
//
// The output path is not part of the result: whoever runs mkvmerge puts
// "--output <file>" in front.

#ifndef VSG_MUX_OPTIONS_H
#define VSG_MUX_OPTIONS_H

#include <optional>
#include <string>
#include <vector>

#include "base/error.h"
#include "base/types.h"
#include "mux/plan.h"

namespace vsg::mux {

// The settings the builder reads (the "mux" settings group).
struct MuxSettings {
    bool apply_dialog_norm_gain = false;
    bool disable_track_statistics_tags = false;
    bool disable_header_compression = true;
};

// Why a track got the delay it got: one record per track in output order,
// for the audit trail and for anyone asking "where did this number come from".
struct TrackDelay {
    int index = 0; // position in the output file
    std::string source;
    TrackType type = TrackType::Video;
    int64_t track_id = 0;
    Ms delay{0};        // what mkvmerge is told (--sync)
    std::string reason; // which rule decided it
    // The unrounded delay the analysis had for this track's source, when it had one.
    std::optional<double> raw_delay_available_ms;
    bool stepping_adjusted = false;
    bool frame_adjusted = false;
    std::optional<std::string> sync_key; // the source whose delay applies
};

struct MkvmergeOptions {
    std::vector<std::string> tokens;
    std::vector<TrackDelay> track_delays;
};

// Fails when a plan item has no extracted file.
Result<MkvmergeOptions> build_mkvmerge_options(const MergePlan &plan, const MuxSettings &settings);

// The tokens as the options file mkvmerge is run with (mkvmerge @file): a
// JSON array of strings on one line, written exactly as the Python app
// writes it, so the two files can be compared byte for byte.
std::string options_file_text(const std::vector<std::string> &tokens);

} // namespace vsg::mux

#endif
