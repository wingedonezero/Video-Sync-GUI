// A track's content as one checksum that does not depend on the file the
// track sits in: the same track read from its source, from the file a step
// made of it and from the merged output gives the same value when nothing
// in it was damaged or changed. Times are not part of it (a container keeps
// them beside the content), so a track that was only moved in time keeps its
// value.
//
// The forms, each measured on real files through mkvextract and mkvmerge:
// - bytes: the packets' bytes one after another. How they are cut into
//   packets does not count (a .sup file gives a PGS track's segments one by
//   one, a Matroska file several in a block).
// - NAL units (H.264, HEVC): each unit's bytes and its length. The parameter
//   sets count once each, wherever and however often they stand: mkvmerge
//   puts them again in front of the first key picture.
// - lines (ASS, SSA): each line without its place in the file and its times,
//   and the script's styles and picture size; in any order, since a file
//   keeps the lines as written and a Matroska file by their times.
//
// The checksum is MurmurHash3 (128 bits), as FFmpeg's libavutil has it. The
// first two forms are Disc-Remuxer's (its content_sum.c), so a track's value
// here is its value in that program's log.

#ifndef VSG_MEDIA_TRACK_CONTENT_H
#define VSG_MEDIA_TRACK_CONTENT_H

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "base/error.h"

namespace vsg::media {

struct TrackContent {
    int stream = 0;     // the stream's place in the file (mkvmerge's track id in a Matroska file)
    std::string kind;   // "video", "audio", "subtitles"
    std::string codec;  // FFmpeg's short name ("h264", "dts", "ass")
    std::string form;   // "bytes", "NAL units", "lines"
    std::string digest; // 32 hex digits
    int64_t bytes = 0;  // the content's bytes (a parameter set's once)
    int64_t units = 0;  // packets; NAL units other than parameter sets; lines
    // The data did not have its form (a block that is not whole NAL units, a
    // line without its fields): the checksum says nothing. `odd_why` in words.
    bool odd = false;
    std::string odd_why;

    // Two readings of one track hold the same content. (The count of units
    // is left out: it is how the bytes were cut for the "bytes" form.)
    bool same_as(const TrackContent &other) const {
        return !odd && !other.odd && form == other.form && bytes == other.bytes && digest == other.digest;
    }
};

// The content of a file's video, audio and subtitle streams, read to the
// file's end in one pass: those named in `streams`, or all of them when it
// is empty. A script file (.ass, .ssa) is read as text and gives one track
// in the "lines" form. Fails with MediaOpenFailed or TrackContentFailed, or
// with JobStopped as soon as `cancel` is set (a whole file can take minutes).
Result<std::vector<TrackContent>> track_contents(const std::string &path, const std::vector<int> &streams = {},
                                                 const std::atomic<bool> *cancel = nullptr);

} // namespace vsg::media

#endif
