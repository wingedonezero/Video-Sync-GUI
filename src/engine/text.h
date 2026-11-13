// An event as the text lines a person reads: the one wording both front ends
// show (the command line prints it, the GUI puts it in its log view), so the
// two never drift apart.

#ifndef VSG_ENGINE_TEXT_H
#define VSG_ENGINE_TEXT_H

#include <string>

#include "engine/events.h"

namespace vsg {

// One or more lines without a final newline; empty when the event shows
// nothing as text (a progress step).
std::string event_text(const Event &event);

std::string_view status_name(Status status);

} // namespace vsg

#endif
