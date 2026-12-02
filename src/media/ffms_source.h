// A video opened through ffms2: its index read or built, and the video source
// kept open. Shared by frame_index.cpp (which only wants the index) and
// frames.cpp (which reads pictures). Not for other modules: it shows ffms2's
// own types.

#ifndef VSG_MEDIA_FFMS_SOURCE_H
#define VSG_MEDIA_FFMS_SOURCE_H

#include <atomic>
#include <memory>
#include <string>

#include <ffms.h>

#include "base/error.h"
#include "media/frame_index.h"

namespace vsg::media::detail {

struct ErrorText {
    char buffer[1024] = {};
    FFMS_ErrorInfo info{FFMS_ERROR_SUCCESS, FFMS_ERROR_SUCCESS, sizeof(buffer), buffer};
};

struct SourceDeleter {
    void operator()(FFMS_VideoSource *source) const { FFMS_DestroyVideoSource(source); }
};
using SourcePtr = std::unique_ptr<FFMS_VideoSource, SourceDeleter>;

struct OpenedVideo {
    FrameIndex index;
    SourcePtr source;
};

// What the VapourSynth plugin's Source() does up to the open video: the index
// file read, or the video indexed and the file written; the first video
// track; the video opened with that many decoding threads (0: ffms2 chooses).
// An index file that proves of no use is removed and the whole tried once
// more. Fails with FrameIndexFailed or FrameIndexCancelled.
Result<OpenedVideo> open_indexed_video(const std::string &video, const std::string &index_path,
                                       const std::atomic<bool> *cancel, int threads);

} // namespace vsg::media::detail

#endif
