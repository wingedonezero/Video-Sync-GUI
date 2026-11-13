// A merge plan as a JSON file: how a plan is handed to `vsg mux-options` by
// a person, a script or a test, and how the tests' reference plans (written
// from the Python app's own objects) reach the native code. Inside the app a
// plan is passed as the struct itself, never as JSON.
//
//   {
//     "chapters_xml": "path" or null,
//     "attachments": ["path", ...],
//     "delays": {"source_delays_ms": {"Source 2": 120}, "raw_source_delays_ms": {...}, "global_shift_ms": 0},
//     "subtitle_delays_ms": {"Source 2": 118.6},
//     "items": [{
//       "track": {"source": "Source 1", "id": 0, "type": "video" | "audio" | "subtitles",
//                 "codec_id": "V_MPEG4/ISO/AVC", "lang": "eng", "name": ""},
//       "extracted_path": "path" or null,
//       ... the other PlanItem fields by their names in mux/plan.h; each may be
//       left out and then has its default ...
//     }]
//   }
//
// A key the reader does not know is an error, so a misspelt field cannot be
// silently ignored.

#ifndef VSG_MUX_PLAN_JSON_H
#define VSG_MUX_PLAN_JSON_H

#include <string>

#include "base/error.h"
#include "mux/plan.h"

namespace vsg::mux {

Result<MergePlan> read_plan_json(const std::string &text);

} // namespace vsg::mux

#endif
