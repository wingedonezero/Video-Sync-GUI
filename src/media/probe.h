// What is in a media file: its container and its streams, read with FFmpeg's
// libraries directly (no ffprobe process, no JSON to parse). This is the
// plain-data view the rest of the app works with; nothing of FFmpeg's own
// types leaves this module.

#ifndef VSG_MEDIA_PROBE_H
#define VSG_MEDIA_PROBE_H

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "base/types.h"

namespace vsg::media {

enum class StreamKind { Video, Audio, Subtitle, Attachment, Data, Unknown };

std::string_view kind_name(StreamKind kind);

struct StreamInfo {
    int index = 0;
    StreamKind kind = StreamKind::Unknown;
    std::string codec;    // FFmpeg's short codec name ("h264", "ac3", "ass")
    std::string language; // the container's language tag, empty when none
    std::string title;
    bool is_default = false;
    bool forced = false;
    // video
    int width = 0, height = 0;
    Rational frame_rate; // the container's average frame rate; 0/1 when it gives none
    // audio
    int channels = 0;
    int sample_rate = 0;
};

struct FileInfo {
    std::string path;
    std::string format;         // FFmpeg's container name ("matroska,webm")
    std::optional<Ns> duration; // the container's duration, when it states one
    std::vector<StreamInfo> streams;
};

Result<FileInfo> probe_file(const std::string &path);

} // namespace vsg::media

#endif
