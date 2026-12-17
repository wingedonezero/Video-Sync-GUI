#include "media/track_content.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <new>
#include <string_view>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>
#include <libavutil/murmur3.h>
}

namespace vsg::media {

namespace {

// A checksum fed in pieces. The library's routine is only handed whole
// 16-byte blocks, and what is left once at the end: given pieces of other
// sizes it does not always come to the same value for the same bytes, and
// the same track is summed here from pieces of several kinds.
class Sum {
  public:
    Sum() : context_(av_murmur3_alloc()) {
        if (!context_) throw std::bad_alloc();
        av_murmur3_init(context_);
    }
    ~Sum() { av_free(context_); }
    Sum(const Sum &) = delete;
    Sum &operator=(const Sum &) = delete;

    void restart() {
        av_murmur3_init(context_);
        held_ = 0;
    }
    void update(const uint8_t *data, size_t size) {
        if (held_) {
            const size_t take = std::min(hold_.size() - held_, size);
            std::memcpy(hold_.data() + held_, data, take);
            held_ += take;
            data += take;
            size -= take;
            if (held_ < hold_.size()) return;
            av_murmur3_update(context_, hold_.data(), hold_.size());
            held_ = 0;
        }
        const size_t whole = size & ~static_cast<size_t>(15);
        if (whole) av_murmur3_update(context_, data, whole);
        if (size - whole) {
            std::memcpy(hold_.data(), data + whole, size - whole);
            held_ = size - whole;
        }
    }
    void update_length(int64_t length) {
        std::array<uint8_t, 8> bytes;
        for (size_t i = 0; i < 8; i++) bytes[i] = static_cast<uint8_t>(length >> (8 * i));
        update(bytes.data(), bytes.size());
    }
    std::array<uint8_t, 16> finish() {
        if (held_) av_murmur3_update(context_, hold_.data(), held_);
        held_ = 0;
        std::array<uint8_t, 16> out;
        av_murmur3_final(context_, out.data());
        return out;
    }

  private:
    AVMurMur3 *context_;
    std::array<uint8_t, 16> hold_{};
    size_t held_ = 0;
};

std::string hex(const std::array<uint8_t, 16> &sum) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (uint8_t byte : sum) {
        out += digits[byte >> 4];
        out += digits[byte & 15];
    }
    return out;
}

// A piece that counts once, wherever it stands: its checksum and its length.
struct Piece {
    std::array<uint8_t, 16> sum;
    int64_t length = 0;
    auto operator<=>(const Piece &) const = default;
};

enum class Form { Bytes, Nal, Lines };

// One track being summed.
struct Track {
    TrackContent content;
    Form form = Form::Bytes;
    Sum sum;
    // NAL units: the codec's parameter sets, and how a block holds its units
    bool hevc = false;
    int length_size = 0; // bytes of a unit's length in a block; 0: a byte stream with start codes
    Sum piece;           // the parameter set or line in hand
    std::vector<Piece> pieces;
    bool repeats = false; // lines: a piece counts as often as it stands
    // a byte stream's state
    bool in_nal = false, in_set = false;
    int zeros = 0;
    int64_t nal_length = 0;

    void odd(std::string why) {
        if (content.odd) return;
        content.odd = true;
        content.odd_why = std::move(why);
    }

    void bytes(const uint8_t *data, size_t size) {
        if (!size) return;
        sum.update(data, size);
        content.bytes += static_cast<int64_t>(size);
    }

    // ---- NAL units ----
    // A parameter set (ITU-T H.264 table 7-1: 7, 8, 13, 15; H.265 table 7-1:
    // 32, 33, 34). A stream repeats them, and a muxer may put them once more
    // in front of a key picture: how often and where one stands is not the
    // track's content, which sets there are is.
    //
    // HEVC also: an encoder's note of itself (a prefix SEI unit, type 39,
    // that holds user data, payload 5). A Matroska file may keep it in the
    // track's configuration, where mkvextract takes it from and writes it
    // into the stream; mkvmerge then leaves it in front of the first picture
    // (measured on an x265 encode).
    bool parameter_set(const uint8_t *data, size_t size) const {
        if (hevc) {
            const int type = (data[0] >> 1) & 0x3f;
            return (type >= 32 && type <= 34) || (type == 39 && size > 2 && data[2] == 5);
        }
        const int type = data[0] & 0x1f;
        return type == 7 || type == 8 || type == 13 || type == 15;
    }
    void nal_bytes(const uint8_t *data, size_t size) {
        if (!size) return;
        if (!nal_length && (in_set = parameter_set(data, size))) piece.restart();
        if (in_set)
            piece.update(data, size);
        else
            bytes(data, size);
        nal_length += static_cast<int64_t>(size);
    }
    // The unit in hand ends: its length follows its bytes into the sum, so
    // the same bytes cut into other units give another value.
    void nal_end() {
        if (in_nal && nal_length > 0) {
            if (in_set) {
                const Piece set{piece.finish(), nal_length};
                if (std::ranges::find(pieces, set) == pieces.end()) pieces.push_back(set);
            } else {
                sum.update_length(nal_length);
                content.units++;
            }
        }
        nal_length = 0;
        in_set = false;
    }
    void nal_unit(const uint8_t *data, size_t size) {
        if (!size) return;
        in_nal = true;
        nal_bytes(data, size);
        nal_end();
    }
    // A block of a Matroska or MP4 file: units, each after its length.
    void nal_block(const uint8_t *data, size_t size) {
        size_t at = 0;
        while (at + static_cast<size_t>(length_size) <= size) {
            size_t length = 0;
            for (int i = 0; i < length_size; i++) length = length << 8 | data[at + static_cast<size_t>(i)];
            at += static_cast<size_t>(length_size);
            if (length > size - at) return odd("a block that is not whole NAL units");
            nal_unit(data + at, length);
            at += length;
        }
        if (at != size) odd("a block that is not whole NAL units");
    }
    // A byte stream (annex B): a unit lies between two start codes (00 00
    // 01); the zero bytes before a start code are not the unit's. Zero bytes
    // are held back until what follows them says whose they are.
    void nal_stream(const uint8_t *data, size_t size) {
        static const uint8_t kZero[4] = {0, 0, 0, 0};
        size_t i = 0;
        while (i < size) {
            if (data[i] == 0) {
                zeros++;
                i++;
                continue;
            }
            if (data[i] == 1 && zeros >= 2) {
                nal_end();
                in_nal = true;
                zeros = 0;
                i++;
                continue;
            }
            if (!in_nal) {
                odd("bytes before the first start code");
                zeros = 0;
                i++;
                continue;
            }
            while (zeros > 0) {
                const int k = std::min(zeros, 4);
                nal_bytes(kZero, static_cast<size_t>(k));
                zeros -= k;
            }
            const void *zero = std::memchr(data + i, 0, size - i);
            const size_t length =
                zero ? static_cast<size_t>(static_cast<const uint8_t *>(zero) - (data + i)) : size - i;
            nal_bytes(data + i, length);
            i += length;
        }
    }

    // ---- lines ----
    void line(std::string_view text) {
        piece.restart();
        piece.update(reinterpret_cast<const uint8_t *>(text.data()), text.size());
        pieces.push_back({piece.finish(), static_cast<int64_t>(text.size())});
    }

    void packet(const uint8_t *data, size_t size) {
        switch (form) {
        case Form::Bytes:
            bytes(data, size);
            content.units++;
            break;
        case Form::Nal:
            if (length_size)
                nal_block(data, size);
            else
                nal_stream(data, size);
            break;
        case Form::Lines: {
            // a script's line in a Matroska block: its place in the file, then its fields
            const std::string_view text(reinterpret_cast<const char *>(data), size);
            const size_t comma = text.find(',');
            if (comma == std::string_view::npos) {
                odd("a line without its fields");
                break;
            }
            line(std::string("D:") + std::string(text.substr(comma + 1)));
            content.units++;
            break;
        }
        }
    }

    // The end of the track: the pieces that count apart from their place
    // follow into the sum, in the order of their checksums.
    void finish() {
        if (form == Form::Nal && !length_size) nal_end();
        std::ranges::sort(pieces);
        for (const Piece &one : pieces) {
            sum.update(one.sum.data(), one.sum.size());
            sum.update_length(one.length);
            content.bytes += one.length;
        }
        content.digest = hex(sum.finish());
    }
};

std::string_view trimmed_end(std::string_view text) {
    while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ' || text.back() == '\t'))
        text.remove_suffix(1);
    return text;
}

bool starts_with_word(std::string_view line, std::string_view word) {
    if (line.size() < word.size()) return false;
    for (size_t i = 0; i < word.size(); i++)
        if (std::tolower(static_cast<unsigned char>(line[i])) != std::tolower(static_cast<unsigned char>(word[i])))
            return false;
    return true;
}

// The lines of a script's header that say how its text is drawn: the styles
// and the picture the script was made for. The rest of a header (a title,
// an editor's notes) is not held against anything.
void header_lines(Track &track, std::string_view header) {
    static constexpr std::string_view kKept[] = {"Style:",
                                                 "PlayResX:",
                                                 "PlayResY:",
                                                 "LayoutResX:",
                                                 "LayoutResY:",
                                                 "WrapStyle:",
                                                 "ScaledBorderAndShadow:",
                                                 "YCbCr Matrix:",
                                                 "Kerning:",
                                                 "ScriptType:"};
    while (!header.empty()) {
        const size_t end = header.find('\n');
        std::string_view line = trimmed_end(header.substr(0, end));
        header.remove_prefix(end == std::string_view::npos ? header.size() : end + 1);
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        for (std::string_view kept : kKept)
            if (starts_with_word(line, kept)) {
                track.line(std::string("H:") + std::string(line));
                break;
            }
    }
}

bool is_script(const std::string &path) {
    const size_t dot = path.rfind('.');
    if (dot == std::string::npos) return false;
    std::string ext = path.substr(dot);
    std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".ass" || ext == ".ssa";
}

// A script file as text: its "Dialogue:" lines as a Matroska file would hold
// them (the layer, then the fields after the two times), and its header.
Result<std::vector<TrackContent>> script_content(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return fail(Msg::MediaOpenFailed, std::format("cannot open {}", path));
    const std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string_view text(all);
    Track track;
    track.form = Form::Lines;
    track.content.kind = "subtitles";
    track.content.codec = "ass";
    track.content.form = "lines";
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    if (text.starts_with("\xFF\xFE") || text.starts_with("\xFE\xFF")) track.odd("the file is not UTF-8");
    std::string header;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.remove_suffix(1);
        if (!starts_with_word(line, "Dialogue:")) {
            if (!starts_with_word(line, "Comment:")) header.append(line).push_back('\n');
            continue;
        }
        line.remove_prefix(std::string_view("Dialogue:").size());
        while (!line.empty() && line.front() == ' ') line.remove_prefix(1);
        // Layer, Start, End, then the rest
        const size_t first = line.find(',');
        const size_t second = first == std::string_view::npos ? first : line.find(',', first + 1);
        const size_t third = second == std::string_view::npos ? second : line.find(',', second + 1);
        if (third == std::string_view::npos) {
            track.odd("a line without its fields");
            continue;
        }
        track.line(std::string("D:") + std::string(line.substr(0, first)) + std::string(line.substr(third)));
        track.content.units++;
    }
    header_lines(track, header);
    track.finish();
    return std::vector<TrackContent>{std::move(track.content)};
}

std::string error_text(int code) {
    char text[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, text, sizeof(text));
    return text;
}

struct CloseInput {
    void operator()(AVFormatContext *context) const { avformat_close_input(&context); }
};
struct FreePacket {
    void operator()(AVPacket *packet) const { av_packet_free(&packet); }
};

} // namespace

Result<std::vector<TrackContent>> track_contents(const std::string &path, const std::vector<int> &streams,
                                                 const std::atomic<bool> *cancel) {
    if (is_script(path)) return script_content(path);

    AVFormatContext *raw = nullptr;
    int rc = avformat_open_input(&raw, path.c_str(), nullptr, nullptr);
    if (rc < 0) return fail(Msg::MediaOpenFailed, std::format("cannot open {}: {}", path, error_text(rc)));
    std::unique_ptr<AVFormatContext, CloseInput> context(raw);

    std::vector<std::unique_ptr<Track>> tracks(context->nb_streams);
    for (unsigned i = 0; i < context->nb_streams; i++) {
        AVStream *stream = context->streams[i];
        const AVCodecParameters *par = stream->codecpar;
        const bool known = par->codec_type == AVMEDIA_TYPE_VIDEO || par->codec_type == AVMEDIA_TYPE_AUDIO ||
                           par->codec_type == AVMEDIA_TYPE_SUBTITLE;
        const bool wanted = streams.empty() ? known : std::ranges::find(streams, static_cast<int>(i)) != streams.end();
        // (a cover picture is a stream of a Matroska file too: it is no track)
        if (!wanted || !known || (stream->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
            stream->discard = AVDISCARD_ALL;
            continue;
        }
        auto track = std::make_unique<Track>();
        TrackContent &content = track->content;
        content.stream = static_cast<int>(i);
        content.kind = par->codec_type == AVMEDIA_TYPE_VIDEO   ? "video"
                       : par->codec_type == AVMEDIA_TYPE_AUDIO ? "audio"
                                                               : "subtitles";
        content.codec = avcodec_get_name(par->codec_id);
        content.form = "bytes";
        const std::span<const uint8_t> extra(par->extradata, static_cast<size_t>(std::max(par->extradata_size, 0)));
        if (par->codec_id == AV_CODEC_ID_H264 || par->codec_id == AV_CODEC_ID_HEVC) {
            track->form = Form::Nal;
            track->hevc = par->codec_id == AV_CODEC_ID_HEVC;
            content.form = "NAL units";
            // a configuration record (ISO/IEC 14496-15) says how long a unit's length is; without one the
            // stream has start codes
            if (!track->hevc && extra.size() >= 7 && extra[0] == 1)
                track->length_size = (extra[4] & 3) + 1;
            else if (track->hevc && extra.size() >= 23 && extra[0] == 1) {
                track->length_size = (extra[21] & 3) + 1;
                // the units the configuration holds are the track's too (ISO/IEC 14496-15, 8.3.3.1: arrays
                // of units, each after its length)
                size_t at = 23;
                for (int arrays = extra[22]; arrays > 0 && at + 3 <= extra.size(); arrays--) {
                    int count = extra[at + 1] << 8 | extra[at + 2];
                    at += 3;
                    for (; count > 0 && at + 2 <= extra.size(); count--) {
                        const size_t length = static_cast<size_t>(extra[at] << 8 | extra[at + 1]);
                        at += 2;
                        if (length > extra.size() - at) break;
                        track->nal_unit(extra.data() + at, length);
                        at += length;
                    }
                }
            }
        } else if (par->codec_id == AV_CODEC_ID_ASS || par->codec_id == AV_CODEC_ID_SSA) {
            track->form = Form::Lines;
            content.form = "lines";
            header_lines(*track, std::string_view(reinterpret_cast<const char *>(extra.data()), extra.size()));
        }
        tracks[i] = std::move(track);
    }

    std::unique_ptr<AVPacket, FreePacket> packet(av_packet_alloc());
    if (!packet) throw std::bad_alloc();
    for (;;) {
        if (cancel && cancel->load()) return fail(Msg::JobStopped, std::format("the reading of {} was stopped", path));
        rc = av_read_frame(context.get(), packet.get());
        if (rc == AVERROR_EOF) break;
        if (rc < 0)
            return fail(Msg::TrackContentFailed, std::format("{} cannot be read to its end: {}", path, error_text(rc)));
        const int index = packet->stream_index;
        if (index >= 0 && static_cast<size_t>(index) < tracks.size() && tracks[static_cast<size_t>(index)] &&
            packet->size > 0)
            tracks[static_cast<size_t>(index)]->packet(packet->data, static_cast<size_t>(packet->size));
        av_packet_unref(packet.get());
    }

    std::vector<TrackContent> out;
    for (auto &track : tracks) {
        if (!track) continue;
        track->finish();
        out.push_back(std::move(track->content));
    }
    return out;
}

} // namespace vsg::media
