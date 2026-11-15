// A track as a JSON document: everything the track holds that an ASS or SRT
// file cannot (what sync did to each line, the operations applied), written
// beside the output for looking into a job afterwards.
//
// Port of SubtitleData.save_json and the to_dict methods of
// python/vsg_core/subtitles/data.py. The text is the Python app's own
// (json.dump with indent=2 and ensure_ascii=False), key for key and digit
// for digit, with one difference: a number the Python app happens to hold as
// a whole number where the field is a decimal one (a font size patched to
// 60) is written "60" there and "60.0" here.
//
// The OCR records (a line's and the document's) come with the OCR piece.

#ifndef VSG_SUBTITLES_JSON_FORM_H
#define VSG_SUBTITLES_JSON_FORM_H

#include <string>

#include "base/error.h"
#include "subtitles/data.h"

namespace vsg::subtitles {

std::string json_text(const Data &data);

// Writes that text to a file (UTF-8, no byte order mark).
Result<void> save_json(const Data &data, const std::string &path);

} // namespace vsg::subtitles

#endif
