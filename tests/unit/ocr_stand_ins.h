// What the OCR reference scripts put in place of the model and of the
// fix-ups, the same here: pictures made of rectangles, the model's answers
// as the reference file holds them, and three small rules for the fix-ups
// ("teh" becomes "the", two spaces become one, a word starting with "Zz" is
// unknown; a text with BOOM in it fails). Defined in ocr_cases.cpp.

#ifndef VSG_UNIT_OCR_STAND_INS_H
#define VSG_UNIT_OCR_STAND_INS_H

#include <string>

#include <json.hpp>

#include "base/error.h"
#include "ocr/reading.h"
#include "subtitles/image_subs.h"

namespace unit {

// rects: [x1, y1, x2, y2, r, g, b, a] each
vsg::subtitles::RgbaImage picture(int width, int height, const nlohmann::json &rects);
// `calls`: when given, every call is noted there (text, confidence, timestamp)
vsg::ocr::TextProcessor stand_in_fixups(nlohmann::json *calls);
// "!raise" or null: the model could not be asked
vsg::Result<std::string> canned_answer(const nlohmann::json &answer);

} // namespace unit

#endif
