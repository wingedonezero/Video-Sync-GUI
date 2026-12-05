// The global shift: when no track may have a negative delay, every delay is
// moved up by the most negative one. Port of the Python app's
// python/vsg_core/analysis/global_shift.py.

#ifndef VSG_ANALYSIS_GLOBAL_SHIFT_H
#define VSG_ANALYSIS_GLOBAL_SHIFT_H

#include <map>
#include <string>
#include <vector>

#include "analysis/note.h"
#include "analysis/tracks.h"
#include "base/types.h"

namespace vsg::analysis {

// One track of the layout the user chose: where it comes from and what it is.
struct LayoutItem {
    std::string source; // "Source 1", "Source 2", "External"
    std::string type;   // "video", "audio", "subtitles"
};

struct GlobalShift {
    Ms shift{0};                     // applied to every track
    double raw_shift_ms = 0;         // the same unrounded
    Ms most_negative{0};             // the most negative delay before the shift
    double most_negative_raw_ms = 0; // the same unrounded
    bool applied = false;
    std::vector<Note> log;
};

// The delays looked at are those of the sources that give an audio track to
// the layout, and Source 1's audio container delays when any is not 0.
// container: Source 1's, or null.
GlobalShift calculate_global_shift(const std::map<std::string, Ms> &source_delays,
                                   const std::map<std::string, double> &raw_source_delays,
                                   const std::vector<LayoutItem> &layout, const ContainerDelayInfo *container,
                                   bool global_shift_required);

struct ShiftedDelays {
    std::map<std::string, Ms> delays;
    std::map<std::string, double> raw_delays;
    std::vector<Note> log;
};
// Every source's delay with the shift added; unchanged when none is applied.
ShiftedDelays apply_global_shift_to_delays(const std::map<std::string, Ms> &source_delays,
                                           const std::map<std::string, double> &raw_source_delays,
                                           const GlobalShift &shift);

} // namespace vsg::analysis

#endif
