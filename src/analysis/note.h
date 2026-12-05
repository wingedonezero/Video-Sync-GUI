// A line for the log that a function of this module gives back with its
// answer (nothing is logged from inside the module).

#ifndef VSG_ANALYSIS_NOTE_H
#define VSG_ANALYSIS_NOTE_H

#include <string>

#include "base/log.h"
#include "base/msg.h"

namespace vsg::analysis {

struct Note {
    LogLevel level = LogLevel::Info;
    Msg code = Msg::None; // for a warning or an error
    std::string text;
};

} // namespace vsg::analysis

#endif
