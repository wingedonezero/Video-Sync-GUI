// Moving a track's lines when the audio it was timed to had pieces put in or
// taken out (stepping correction): each line takes the shift of the piece of
// the audio's edit list it falls into.
//
// Port of python/vsg_core/subtitles/operations/stepping.py. The Python file
// says of itself that the operation needs review and does not work in every
// case; it is ported as it is (docs/plans/native-rewrite.md).

#ifndef VSG_SUBTITLES_STEPPING_H
#define VSG_SUBTITLES_STEPPING_H

#include <string>
#include <vector>

#include "subtitles/data.h"

namespace vsg::subtitles {

// One entry of the audio's edit list: from start_s on, the delay is delay_raw.
struct StepSegment {
    double start_s = 0;
    double end_s = 0;
    int64_t delay_ms = 0;
    double delay_raw = 0; // the delay with its fraction: what a line is moved by
};

// Every line (comments too) is moved by how much the delay has changed, since
// the first entry, at the time the line is judged by: its start ("start",
// and any mode not known), its middle ("midpoint"), or the stretch of it
// that lasts longest ("majority").
OperationResult apply_stepping(Data &data, std::vector<StepSegment> segments, const std::string &boundary_mode,
                               std::vector<std::string> &log);

} // namespace vsg::subtitles

#endif
