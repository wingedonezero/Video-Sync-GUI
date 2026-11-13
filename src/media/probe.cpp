#include "media/probe.h"

#include <memory>
#include <mutex>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/log.h>
}

#include "base/log.h"

namespace vsg::media {

namespace {

// FFmpeg's own log lines into ours, named as its lines. Its errors while
// reading a file are warnings here: whether the read failed is decided by
// what the call returns, not by what it printed.
void ffmpeg_log(void *context, int level, const char *format, va_list args) {
    if (level > AV_LOG_INFO) return;
    char line[1024];
    int print_prefix = 1;
    av_log_format_line2(context, level, format, args, line, static_cast<int>(sizeof(line)), &print_prefix);
    std::string text(line);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    if (text.empty()) return;
    log_line({level <= AV_LOG_ERROR ? LogLevel::Warning : LogLevel::Detail, Msg::None, "ffmpeg", std::move(text),
              false});
}

void route_ffmpeg_log() {
    static std::once_flag once;
    std::call_once(once, [] { av_log_set_callback(ffmpeg_log); });
}

std::string error_text(int code) {
    char text[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, text, sizeof(text));
    return text;
}

std::string tag(const AVDictionary *metadata, const char *key) {
    const AVDictionaryEntry *entry = av_dict_get(metadata, key, nullptr, 0);
    return entry && entry->value ? entry->value : "";
}

StreamKind kind_of(AVMediaType type) {
    switch (type) {
    case AVMEDIA_TYPE_VIDEO: return StreamKind::Video;
    case AVMEDIA_TYPE_AUDIO: return StreamKind::Audio;
    case AVMEDIA_TYPE_SUBTITLE: return StreamKind::Subtitle;
    case AVMEDIA_TYPE_ATTACHMENT: return StreamKind::Attachment;
    case AVMEDIA_TYPE_DATA: return StreamKind::Data;
    default: return StreamKind::Unknown;
    }
}

struct CloseInput {
    void operator()(AVFormatContext *context) const { avformat_close_input(&context); }
};

} // namespace

std::string_view kind_name(StreamKind kind) {
    switch (kind) {
    case StreamKind::Video: return "video";
    case StreamKind::Audio: return "audio";
    case StreamKind::Subtitle: return "subtitle";
    case StreamKind::Attachment: return "attachment";
    case StreamKind::Data: return "data";
    case StreamKind::Unknown: return "unknown";
    }
    return "unknown";
}

Result<FileInfo> probe_file(const std::string &path) {
    route_ffmpeg_log();

    AVFormatContext *raw = nullptr;
    int rc = avformat_open_input(&raw, path.c_str(), nullptr, nullptr);
    if (rc < 0) return fail(Msg::MediaOpenFailed, std::format("cannot open {}: {}", path, error_text(rc)));
    std::unique_ptr<AVFormatContext, CloseInput> context(raw);

    rc = avformat_find_stream_info(context.get(), nullptr);
    if (rc < 0)
        return fail(Msg::MediaNoStreamInfo, std::format("cannot read the streams of {}: {}", path, error_text(rc)));

    FileInfo info;
    info.path = path;
    info.format = context->iformat && context->iformat->name ? context->iformat->name : "";
    if (context->duration != AV_NOPTS_VALUE && context->duration >= 0) {
        // The container's duration is in microseconds (AV_TIME_BASE).
        static_assert(AV_TIME_BASE == 1'000'000);
        info.duration = Ns(context->duration * 1000);
    }

    for (unsigned i = 0; i < context->nb_streams; i++) {
        const AVStream *stream = context->streams[i];
        const AVCodecParameters *par = stream->codecpar;
        StreamInfo s;
        s.index = static_cast<int>(i);
        s.kind = kind_of(par->codec_type);
        s.codec = avcodec_get_name(par->codec_id);
        s.language = tag(stream->metadata, "language");
        s.title = tag(stream->metadata, "title");
        s.is_default = (stream->disposition & AV_DISPOSITION_DEFAULT) != 0;
        s.forced = (stream->disposition & AV_DISPOSITION_FORCED) != 0;
        if (s.kind == StreamKind::Video) {
            s.width = par->width;
            s.height = par->height;
            if (stream->avg_frame_rate.den > 0 && stream->avg_frame_rate.num > 0)
                s.frame_rate = Rational(stream->avg_frame_rate.num, stream->avg_frame_rate.den);
        } else if (s.kind == StreamKind::Audio) {
            s.channels = par->ch_layout.nb_channels;
            s.sample_rate = par->sample_rate;
        }
        info.streams.push_back(std::move(s));
    }
    return info;
}

} // namespace vsg::media
