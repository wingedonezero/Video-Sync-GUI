#include "media/frames.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <optional>

#include <ffms.h>
#include <zimg.h>

extern "C" {
#include <libavutil/pixdesc.h>
#include <libavutil/pixfmt.h>
}

#include "media/ffms_source.h"

namespace vsg::media {

namespace {

// ---- the clip format, as the plugin works it out (vapoursource4.cpp) ----

// The pixel formats the plugin lets ffms2 choose among: every plane its own
// component, at least 8 bits, in this machine's byte order.
bool real_native_endian_planar(const AVPixFmtDescriptor &desc) {
    if (desc.flags &
        (AV_PIX_FMT_FLAG_PAL | AV_PIX_FMT_FLAG_BAYER | AV_PIX_FMT_FLAG_HWACCEL | AV_PIX_FMT_FLAG_BITSTREAM))
        return false;
    int used_planes = 0;
    for (int i = 0; i < desc.nb_components; i++)
        used_planes = std::max(used_planes, static_cast<int>(desc.comp[i].plane) + 1);
    if (used_planes != desc.nb_components || desc.comp[0].depth < 8) return false;
    if (desc.comp[0].depth == 8) return true;
    return AV_PIX_FMT_YUV420P10 == AV_PIX_FMT_YUV420P10BE ? !!(desc.flags & AV_PIX_FMT_FLAG_BE)
                                                          : !(desc.flags & AV_PIX_FMT_FLAG_BE);
}

std::vector<int> planar_formats() {
    std::vector<int> formats;
    for (int i = 0; av_get_pix_fmt_name(static_cast<AVPixelFormat>(i)); i++)
        if (real_native_endian_planar(*av_pix_fmt_desc_get(static_cast<AVPixelFormat>(i)))) formats.push_back(i);
    formats.push_back(AV_PIX_FMT_NONE);
    return formats;
}

enum class Family { Gray, Rgb, Yuv };

// A VapourSynth clip format (what queryVideoFormat accepts).
struct ClipFormat {
    Family family = Family::Yuv;
    bool is_float = false;
    int bits = 8;
    int bytes = 1;
    int subsample_w = 0;
    int subsample_h = 0;
    int planes = 3;
};

std::optional<ClipFormat> clip_format(const AVPixFmtDescriptor &desc) {
    ClipFormat f;
    f.family = desc.nb_components <= 2 ? Family::Gray : (desc.flags & AV_PIX_FMT_FLAG_RGB) ? Family::Rgb : Family::Yuv;
    f.is_float = !!(desc.flags & AV_PIX_FMT_FLAG_FLOAT);
    f.bits = desc.comp[0].depth;
    f.subsample_w = desc.log2_chroma_w;
    f.subsample_h = desc.log2_chroma_h;
    f.planes = f.family == Family::Gray ? 1 : 3;
    // VapourSynth's own limits on a format
    if (f.is_float ? (f.bits != 16 && f.bits != 32) : (f.bits < 8 || f.bits > 32)) return std::nullopt;
    if (f.family != Family::Yuv && (f.subsample_w || f.subsample_h)) return std::nullopt;
    if (f.subsample_w > 4 || f.subsample_h > 4) return std::nullopt;
    f.bytes = f.bits <= 8 ? 1 : f.bits <= 16 ? 2 : 4;
    return f;
}

// ---- buffers as VapourSynth's frames are: every row starts on 64 bytes ----

constexpr size_t kAlign = 64;

struct Aligned {
    uint8_t *data = nullptr;
    ptrdiff_t stride = 0;
    Aligned() = default;
    Aligned(const Aligned &) = delete;
    Aligned &operator=(const Aligned &) = delete;
    ~Aligned() { std::free(data); }
    void make(size_t row_bytes, size_t rows) {
        const size_t wanted = (row_bytes + kAlign - 1) / kAlign * kAlign;
        if (data && stride == static_cast<ptrdiff_t>(wanted) && rows_ == rows) return;
        std::free(data);
        data = static_cast<uint8_t *>(std::aligned_alloc(kAlign, std::max<size_t>(wanted * rows, kAlign)));
        if (!data) throw std::bad_alloc();
        stride = static_cast<ptrdiff_t>(wanted);
        rows_ = rows;
    }

  private:
    size_t rows_ = 0;
};

struct GraphDeleter {
    void operator()(zimg_filter_graph *graph) const { zimg_filter_graph_free(graph); }
};

bool same_format(const zimg_image_format &a, const zimg_image_format &b) {
    // (the active region is never set here: it stays "the whole picture")
    return a.width == b.width && a.height == b.height && a.pixel_type == b.pixel_type &&
           a.subsample_w == b.subsample_w && a.subsample_h == b.subsample_h && a.color_family == b.color_family &&
           a.matrix_coefficients == b.matrix_coefficients && a.transfer_characteristics == b.transfer_characteristics &&
           a.color_primaries == b.color_primaries && a.depth == b.depth && a.pixel_range == b.pixel_range &&
           a.field_parity == b.field_parity && a.chroma_location == b.chroma_location;
}

// One built conversion, kept until a frame needs another (vsresize.cpp keeps
// one for whole pictures, one for top fields, one for bottom fields).
struct Graph {
    std::unique_ptr<zimg_filter_graph, GraphDeleter> graph;
    zimg_image_format src{};
    zimg_image_format dst{};
};

std::string zimg_error() {
    char text[512] = {};
    const zimg_error_code_e code = zimg_get_last_error(text, sizeof(text));
    return std::format("zimg error {}: {}", static_cast<int>(code), text);
}

// vsresize.cpp, translate_vsformat
zimg_image_format translate(const ClipFormat &f, int width, int height) {
    zimg_image_format z;
    zimg_image_format_default(&z, ZIMG_API_VERSION);
    z.width = static_cast<unsigned>(width);
    z.height = static_cast<unsigned>(height);
    switch (f.family) {
    case Family::Gray:
        z.color_family = ZIMG_COLOR_GREY;
        z.matrix_coefficients = ZIMG_MATRIX_UNSPECIFIED;
        break;
    case Family::Rgb:
        z.color_family = ZIMG_COLOR_RGB;
        z.matrix_coefficients = ZIMG_MATRIX_RGB;
        break;
    case Family::Yuv:
        z.color_family = ZIMG_COLOR_YUV;
        z.matrix_coefficients = ZIMG_MATRIX_UNSPECIFIED;
        break;
    }
    z.pixel_type = f.is_float ? (f.bytes == 2 ? ZIMG_PIXEL_HALF : ZIMG_PIXEL_FLOAT)
                              : (f.bytes == 1 ? ZIMG_PIXEL_BYTE : ZIMG_PIXEL_WORD);
    z.depth = static_cast<unsigned>(f.bits);
    z.subsample_w = static_cast<unsigned>(f.subsample_w);
    z.subsample_h = static_cast<unsigned>(f.subsample_h);
    z.pixel_range = z.color_family == ZIMG_COLOR_RGB ? ZIMG_RANGE_FULL : ZIMG_RANGE_LIMITED;
    z.field_parity = ZIMG_FIELD_PROGRESSIVE;
    z.chroma_location = (z.subsample_w || z.subsample_h) ? ZIMG_CHROMA_LEFT : ZIMG_CHROMA_CENTER;
    return z;
}

// The frame properties the plugin sets from an ffms2 frame (GetVSFrame).
FrameMarks marks_of(const FFMS_Frame &frame) {
    FrameMarks m;
    m.matrix = frame.ColorSpace;
    m.primaries = frame.ColorPrimaries;
    m.transfer = frame.TransferCharateristics;
    if (frame.ChromaLocation > 0) m.chroma_location = frame.ChromaLocation - 1;
    if (frame.ColorRange == FFMS_CR_MPEG)
        m.range = 1;
    else if (frame.ColorRange == FFMS_CR_JPEG)
        m.range = 0;
    m.field_based = frame.InterlacedFrame ? (frame.TopFieldFirst ? 2 : 1) : 0;
    return m;
}

} // namespace

struct FrameReader::Impl {
    std::string video;
    FrameIndex index;
    detail::SourcePtr source;
    ClipFormat format;
    std::string format_name;
    int width = 0;
    int height = 0;
    int64_t frames = 0;
    Rational fps;
    Graph graphs[3]; // whole pictures, top fields, bottom fields
    Aligned src[3];
    Aligned dst[3];
    Aligned tmp;
    size_t tmp_size = 0;

    Result<void> convert(const zimg_image_format &src_format, const zimg_image_format &dst_format,
                         zimg_field_parity_e parity);
};

FrameReader::FrameReader(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
FrameReader::FrameReader(FrameReader &&) noexcept = default;
FrameReader &FrameReader::operator=(FrameReader &&) noexcept = default;
FrameReader::~FrameReader() = default;

const FrameIndex &FrameReader::index() const {
    return impl_->index;
}
int64_t FrameReader::frames() const {
    return impl_->frames;
}
int FrameReader::width() const {
    return impl_->width;
}
int FrameReader::height() const {
    return impl_->height;
}
Rational FrameReader::fps() const {
    return impl_->fps;
}
const std::string &FrameReader::pixel_format() const {
    return impl_->format_name;
}
bool FrameReader::yuv() const {
    return impl_->format.family == Family::Yuv;
}

Result<void> FrameReader::read_first_plane(int64_t n, PlaneFrame &out) {
    Impl &impl = *impl_;
    if (n < 0 || n >= impl.frames) return fail(Msg::FrameReadFailed, std::format("{} has no frame {}", impl.video, n));
    detail::ErrorText e;
    const FFMS_Frame *frame = FFMS_GetFrame(impl.source.get(), static_cast<int>(n), &e.info);
    if (!frame)
        return fail(Msg::FrameReadFailed, std::format("frame {} of {} cannot be decoded: {}", n, impl.video, e.buffer));
    // (the plugin's OutputFrame: a planar RGB picture is G, B, R in FFmpeg and R, G, B in the clip)
    const int from = impl.format.family == Family::Rgb ? 2 : 0;
    out.width = impl.width;
    out.height = impl.height;
    out.bytes = impl.format.bytes;
    const size_t row_bytes = static_cast<size_t>(impl.width) * static_cast<size_t>(impl.format.bytes);
    out.data.resize(row_bytes * static_cast<size_t>(impl.height));
    for (int y = 0; y < impl.height; y++)
        std::memcpy(out.data.data() + static_cast<size_t>(y) * row_bytes,
                    frame->Data[from] + static_cast<ptrdiff_t>(y) * frame->Linesize[from], row_bytes);
    return {};
}

double FrameReader::time_s(int64_t n) const {
    // the plugin's own line: ((double(Num) / 1000) * PTS) / Den
    const FrameIndex &index = impl_->index;
    return ((static_cast<double>(index.time_base_num) / 1000) *
            static_cast<double>(index.pts[static_cast<size_t>(n)])) /
           static_cast<double>(index.time_base_den);
}

Result<FrameReader> FrameReader::open(const std::string &video, const std::string &index_path,
                                      const std::atomic<bool> *cancel) {
    // (0 threads: ffms2 chooses, the plugin's default)
    Result<detail::OpenedVideo> opened = detail::open_indexed_video(video, index_path, cancel, 0);
    if (!opened) return std::unexpected(opened.error());
    auto impl = std::make_unique<Impl>();
    impl->video = video;
    impl->index = std::move(opened->index);
    impl->source = std::move(opened->source);
    FFMS_VideoSource *source = impl->source.get();

    // InitOutputFormat: the first picture decoded; ffms2 asked for the best
    // planar format at the picture's own size; then for that format alone.
    detail::ErrorText e;
    const FFMS_Frame *first = FFMS_GetFrame(source, 0, &e.info);
    if (!first)
        return fail(Msg::FrameReadFailed,
                    std::format("the first picture of {} cannot be decoded: {}", video, e.buffer));
    const int encoded_width = first->EncodedWidth;
    const int encoded_height = first->EncodedHeight;
    const std::vector<int> all = planar_formats();
    if (FFMS_SetOutputFormatV2(source, all.data(), encoded_width, encoded_height, FFMS_RESIZER_BICUBIC, &e.info))
        return fail(Msg::FrameReadFailed, std::format("{}: no planar pixel format suits its pictures", video));
    first = FFMS_GetFrame(source, 0, &e.info);
    if (!first)
        return fail(Msg::FrameReadFailed,
                    std::format("the first picture of {} cannot be decoded: {}", video, e.buffer));
    const int chosen[2] = {first->ConvertedPixelFormat, -1};
    if (FFMS_SetOutputFormatV2(source, chosen, encoded_width, encoded_height, FFMS_RESIZER_BICUBIC, &e.info))
        return fail(Msg::FrameReadFailed, std::format("{}: no planar pixel format suits its pictures", video));
    first = FFMS_GetFrame(source, 0, &e.info);
    if (!first)
        return fail(Msg::FrameReadFailed,
                    std::format("the first picture of {} cannot be decoded: {}", video, e.buffer));

    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(first->ConvertedPixelFormat));
    const std::optional<ClipFormat> format = desc ? clip_format(*desc) : std::nullopt;
    if (!format)
        return fail(Msg::FrameReadFailed,
                    std::format("{}: its pixel format ({}) cannot be read", video, desc ? desc->name : "unknown"));
    impl->format = *format;
    impl->format_name = desc->name;
    // "Crop to obey subsampling width/height requirements"
    impl->width = first->ScaledWidth - first->ScaledWidth % (1 << format->subsample_w);
    impl->height = first->ScaledHeight - first->ScaledHeight % (1 << format->subsample_h);

    const FFMS_VideoProperties *properties = FFMS_GetVideoProperties(source);
    impl->frames = properties->NumFrames;
    impl->fps = Rational(properties->FPSNumerator, properties->FPSDenominator);
    return FrameReader(std::move(impl));
}

// One zimg run over the source planes into the RGB planes: the whole picture,
// or one of its two fields (every second row, from row 0 or row 1).
Result<void> FrameReader::Impl::convert(const zimg_image_format &src_format, const zimg_image_format &dst_format,
                                        zimg_field_parity_e parity) {
    Graph &kept = graphs[parity == ZIMG_FIELD_TOP ? 1 : parity == ZIMG_FIELD_BOTTOM ? 2 : 0];
    if (!kept.graph || !same_format(kept.src, src_format) || !same_format(kept.dst, dst_format)) {
        // the settings VapourSynth's resize.Bicubic builds when it is given
        // nothing but a format and matrix_in
        zimg_graph_builder_params params;
        zimg_graph_builder_params_default(&params, ZIMG_API_VERSION);
        params.cpu_type = ZIMG_CPU_AUTO_64B;
        params.allow_approximate_gamma = 1;
        params.resample_filter = ZIMG_RESIZE_BICUBIC;
        params.resample_filter_uv = params.resample_filter;
        params.filter_param_a_uv = params.filter_param_a;
        params.filter_param_b_uv = params.filter_param_b;
        kept.graph.reset(zimg_filter_graph_build(&src_format, &dst_format, &params));
        if (!kept.graph) return fail(Msg::FrameReadFailed, zimg_error());
        kept.src = src_format;
        kept.dst = dst_format;
    }
    size_t needed = 0;
    if (zimg_filter_graph_get_tmp_size(kept.graph.get(), &needed)) return fail(Msg::FrameReadFailed, zimg_error());
    if (needed > tmp_size) {
        tmp.make(needed, 1);
        tmp_size = needed;
    }
    const ptrdiff_t first_row = parity == ZIMG_FIELD_BOTTOM ? 1 : 0;
    const ptrdiff_t step = parity == ZIMG_FIELD_PROGRESSIVE ? 1 : 2;
    zimg_image_buffer_const from{};
    zimg_image_buffer to{};
    from.version = to.version = ZIMG_API_VERSION;
    for (int p = 0; p < format.planes; p++) {
        from.plane[p].data = src[p].data + first_row * src[p].stride;
        from.plane[p].stride = src[p].stride * step;
        from.plane[p].mask = ZIMG_BUFFER_MAX;
    }
    for (int p = 0; p < 3; p++) {
        to.plane[p].data = dst[p].data + first_row * dst[p].stride;
        to.plane[p].stride = dst[p].stride * step;
        to.plane[p].mask = ZIMG_BUFFER_MAX;
    }
    if (zimg_filter_graph_process(kept.graph.get(), &from, &to, tmp.data, nullptr, nullptr, nullptr, nullptr))
        return fail(Msg::FrameReadFailed, zimg_error());
    return {};
}

Result<FrameMarks> FrameReader::read_rgb(int64_t n, RgbFrame &out) {
    Impl &impl = *impl_;
    if (n < 0 || n >= impl.frames) return fail(Msg::FrameReadFailed, std::format("{} has no frame {}", impl.video, n));
    detail::ErrorText e;
    const FFMS_Frame *frame = FFMS_GetFrame(impl.source.get(), static_cast<int>(n), &e.info);
    if (!frame)
        return fail(Msg::FrameReadFailed, std::format("frame {} of {} cannot be decoded: {}", n, impl.video, e.buffer));
    const FrameMarks marks = marks_of(*frame);
    const ClipFormat &format = impl.format;
    const int width = impl.width;
    const int height = impl.height;

    // The plugin's OutputFrame: the planes copied into the clip's frame. A
    // planar RGB picture is G, B, R in FFmpeg and R, G, B in VapourSynth.
    static constexpr int kRgbOrder[3] = {2, 0, 1};
    for (int p = 0; p < format.planes; p++) {
        const int from = format.family == Family::Rgb ? kRgbOrder[p] : p;
        const int plane_width = p == 0 ? width : width >> format.subsample_w;
        const int plane_height = p == 0 ? height : height >> format.subsample_h;
        const size_t row_bytes = static_cast<size_t>(plane_width) * static_cast<size_t>(format.bytes);
        impl.src[p].make(row_bytes, static_cast<size_t>(plane_height));
        for (int y = 0; y < plane_height; y++)
            std::memcpy(impl.src[p].data + y * impl.src[p].stride,
                        frame->Data[from] + static_cast<ptrdiff_t>(y) * frame->Linesize[from], row_bytes);
    }
    for (Aligned &plane : impl.dst) plane.make(static_cast<size_t>(width), static_cast<size_t>(height));

    // real_get_frame of vsresize.cpp, for resize.Bicubic(format=RGB24, matrix_in_s="170m")
    zimg_image_format src_format = translate(format, width, height);
    zimg_image_format dst_format = translate(ClipFormat{.family = Family::Rgb}, width, height);

    // matrix_in is where the source's description starts...
    src_format.matrix_coefficients = ZIMG_MATRIX_ST170_M;
    // ...and what the frame itself says takes its place (import_frame_props)
    if (marks.chroma_location >= 0)
        src_format.chroma_location = static_cast<zimg_chroma_location_e>(marks.chroma_location);
    if (marks.range == 0)
        src_format.pixel_range = ZIMG_RANGE_FULL;
    else if (marks.range == 1)
        src_format.pixel_range = ZIMG_RANGE_LIMITED;
    if (marks.matrix != ZIMG_MATRIX_UNSPECIFIED)
        src_format.matrix_coefficients = static_cast<zimg_matrix_coefficients_e>(marks.matrix);
    if (marks.transfer != ZIMG_TRANSFER_UNSPECIFIED)
        src_format.transfer_characteristics = static_cast<zimg_transfer_characteristics_e>(marks.transfer);
    if (marks.primaries != ZIMG_PRIMARIES_UNSPECIFIED)
        src_format.color_primaries = static_cast<zimg_color_primaries_e>(marks.primaries);
    const bool interlaced = marks.field_based == 1 || marks.field_based == 2;

    // set_dst_colorspace: RGB out keeps its matrix; transfer and primaries are
    // the source's, so neither is converted; range is only carried over
    // between two pictures of the same family
    dst_format.transfer_characteristics = src_format.transfer_characteristics;
    dst_format.color_primaries = src_format.color_primaries;
    if (dst_format.color_family == src_format.color_family) dst_format.pixel_range = src_format.pixel_range;

    out.width = width;
    out.height = height;
    out.planes.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 3);

    if (same_format(src_format, dst_format)) {
        // 8-bit RGB already, described the same way: the frame is handed on as it is
        for (int p = 0; p < 3; p++)
            for (int y = 0; y < height; y++)
                std::memcpy(out.planes.data() +
                                (static_cast<size_t>(p) * static_cast<size_t>(height) + static_cast<size_t>(y)) *
                                    static_cast<size_t>(width),
                            impl.src[p].data + y * impl.src[p].stride, static_cast<size_t>(width));
        return marks;
    }

    if (interlaced) {
        zimg_image_format src_field = src_format;
        zimg_image_format dst_field = dst_format;
        src_field.height /= 2;
        dst_field.height /= 2;
        src_field.field_parity = dst_field.field_parity = ZIMG_FIELD_BOTTOM;
        if (auto done = impl.convert(src_field, dst_field, ZIMG_FIELD_BOTTOM); !done)
            return std::unexpected(done.error());
        src_field.field_parity = dst_field.field_parity = ZIMG_FIELD_TOP;
        if (auto done = impl.convert(src_field, dst_field, ZIMG_FIELD_TOP); !done) return std::unexpected(done.error());
        // Two fields of half the height leave the last row of an odd height
        // unwritten. VapourSynth hands on whatever its memory held there; here
        // the row is black, so a frame is the same every time it is read.
        if (height % 2)
            for (Aligned &plane : impl.dst)
                std::memset(plane.data + (height - 1) * plane.stride, 0, static_cast<size_t>(width));
    } else {
        if (auto done = impl.convert(src_format, dst_format, ZIMG_FIELD_PROGRESSIVE); !done)
            return std::unexpected(done.error());
    }
    for (int p = 0; p < 3; p++)
        for (int y = 0; y < height; y++)
            std::memcpy(out.planes.data() +
                            (static_cast<size_t>(p) * static_cast<size_t>(height) + static_cast<size_t>(y)) *
                                static_cast<size_t>(width),
                        impl.dst[p].data + y * impl.dst[p].stride, static_cast<size_t>(width));
    return marks;
}

} // namespace vsg::media
