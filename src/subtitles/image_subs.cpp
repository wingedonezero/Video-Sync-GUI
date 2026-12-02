#include "subtitles/image_subs.h"

#include <algorithm>

namespace vsg::subtitles {

RgbaImage ImageSubtitle::image() const {
    RgbaImage out;
    out.width = width;
    out.height = height;
    if (width <= 0 || height <= 0) return out;
    out.pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0);
    for (const ImagePart &part : parts) {
        // the part's rows and columns that fall on the picture
        const int rows = std::min(part.height, height - part.y);
        const int columns = std::min(part.width, width - part.x);
        if (part.x < 0 || part.y < 0 || rows <= 0 || columns <= 0) continue;
        for (int r = 0; r < rows; r++) {
            const uint8_t *from = part.indices.data() + static_cast<size_t>(r) * static_cast<size_t>(part.width);
            uint8_t *to =
                out.pixels.data() +
                (static_cast<size_t>(part.y + r) * static_cast<size_t>(width) + static_cast<size_t>(part.x)) * 4;
            for (int c = 0; c < columns; c++) {
                const uint8_t number = from[c];
                if (number >= part.colours.size()) continue;
                const Rgba &colour = part.colours[number];
                if (colour[3] == 0) continue;
                std::copy(colour.begin(), colour.end(), to + static_cast<size_t>(c) * 4);
            }
        }
    }
    return out;
}

} // namespace vsg::subtitles
