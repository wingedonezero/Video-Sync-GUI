// Image subtitles: what a VobSub (.idx/.sub, from DVD) or PGS (.sup, from
// Blu-ray) track holds, one picture with its times per subtitle. The OCR
// reads the pictures; the bitmap timing checks read the times.
//
// Port of python/vsg_core/subtitles/ocr/parsers/base.py (SubtitleImage,
// ParseResult).
//
// One difference from the Python app, on purpose: a subtitle's picture is
// made when it is asked for (image()), not kept. The Python parsers hand on
// every subtitle of a track as a whole frame of RGBA at once (8 MB each at
// 1920x1080, which numpy only half fills in memory); here a subtitle keeps
// the few colour-numbered bitmaps it is made of, and lays them on the frame
// on demand. The picture's bytes are the same.

#ifndef VSG_SUBTITLES_IMAGE_SUBS_H
#define VSG_SUBTITLES_IMAGE_SUBS_H

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace vsg::subtitles {

using Rgba = std::array<uint8_t, 4>;

// A picture: rows from the top, four bytes a pixel (R, G, B, A).
struct RgbaImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;
};

// One bitmap a subtitle is made of: a colour number per pixel, the colours,
// and where its top left corner goes on the subtitle's picture.
struct ImagePart {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    std::vector<uint8_t> indices; // width * height
    std::vector<Rgba> colours;    // by number; a pixel whose colour has no alpha is not drawn
};

// A PGS object's place on the frame, for telling dialogue from signs.
struct PgsObject {
    int pgs_x = 0;
    int pgs_y = 0;
    int obj_w = 0;
    int obj_h = 0;
};

struct ImageSubtitle {
    int64_t index = 0;
    int64_t start_ms = 0;
    int64_t end_ms = 0;
    int x = 0; // the picture's top left corner on the frame
    int y = 0;
    int width = 0; // the picture's size
    int height = 0;
    int frame_width = 720;
    int frame_height = 480;
    bool is_forced = false;
    std::vector<Rgba> palette;          // VobSub: the track's 16 colours; PGS: none
    std::vector<PgsObject> pgs_objects; // PGS: the objects shown; VobSub: none
    std::vector<ImagePart> parts;

    // The picture, width x height: transparent black, with every part laid
    // on it in turn where the part is not transparent (what falls outside
    // is cut off).
    RgbaImage image() const;
};

// What a track's parser gives back.
struct ImageParse {
    std::vector<ImageSubtitle> subtitles;
    std::string format; // "VobSub" or "PGS"; empty when the file could not be read at all
    int frame_width = 0;
    int frame_height = 0;
    std::string language;                 // VobSub: the index file's "id:"
    int64_t entry_count = 0;              // VobSub: timestamp lines of the index; PGS: display sets
    int64_t normalize_total = 0;          // VobSub: pictures looked at for laying on the full frame,
    int64_t normalized_to_full_frame = 0; // those that were laid on it,
    int64_t normalize_clamped = 0;        // and of those the ones that had to be cut to fit
    std::vector<std::string> errors;
    std::vector<std::string> warnings;

    bool success() const { return errors.empty() && !subtitles.empty(); }
};

} // namespace vsg::subtitles

#endif
