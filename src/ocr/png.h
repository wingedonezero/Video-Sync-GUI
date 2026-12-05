// A picture written as a PNG file, for the OCR debug folder: 8 bits a
// channel; grey (1 channel), RGB (3) or RGBA (4). The Python app saves these
// with Pillow; the pixels in the file are the same, its bytes are not (how
// hard the data is packed is each writer's own).

#ifndef VSG_OCR_PNG_H
#define VSG_OCR_PNG_H

#include <cstdint>
#include <span>
#include <string>

#include "base/error.h"

namespace vsg::ocr {

// `pixels`: width * height * channels bytes, row after row from the top.
Result<void> write_png(const std::string &path, int width, int height, int channels, std::span<const uint8_t> pixels);

} // namespace vsg::ocr

#endif
