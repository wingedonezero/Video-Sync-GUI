// A line for the log that a function of this module gives back with its
// answer (nothing is logged from inside the module).

#ifndef VSG_OCR_NOTE_H
#define VSG_OCR_NOTE_H

#include <string>
#include <vector>

#include "base/log.h"
#include "base/msg.h"

namespace vsg::ocr {

struct Note {
    LogLevel level = LogLevel::Info;
    Msg code = Msg::None; // for a warning or an error
    std::string text;
};

using Notes = std::vector<Note>;

} // namespace vsg::ocr

#endif
