// PGS (.sup): a Blu-ray's subtitle pictures and their times.
//
// The file is a run of segments, each stamped with a time on a 90 kHz clock.
// A presentation segment opens a display set and says which objects are
// shown and where; palette, object and window segments fill it in; an end
// segment closes it. Objects and palettes are kept from one display set to
// the next until a set marked as the start of an epoch throws them away. A
// subtitle is shown until the next display set's time (PGS has no end
// times), and for five seconds when there is none.
//
// Port of the Python app's python/vsg_core/subtitles/ocr/parsers/pgs.py
// (PGSParser). The objects' own pictures kept there for debugging
// (pgs_raw_images) are not kept here: an ImageSubtitle's parts are those
// objects.

#ifndef VSG_SUBTITLES_PGS_H
#define VSG_SUBTITLES_PGS_H

#include <string>

#include "subtitles/image_subs.h"

namespace vsg::subtitles {

// Reads a .sup file. What cannot be read is told in the result's errors and
// warnings, as the Python parser tells it.
ImageParse parse_pgs(const std::string &path);

} // namespace vsg::subtitles

#endif
