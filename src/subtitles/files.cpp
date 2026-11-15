#include "subtitles/files.h"

#include <cerrno>
#include <cstring>
#include <format>
#include <fstream>

#include "base/file_map.h"
#include "subtitles/internal.h"

namespace vsg::subtitles {

Result<Data> read_file(const std::string &path) {
    const std::string ending = internal::suffix_lower(path);
    if (ending != ".ass" && ending != ".ssa" && ending != ".srt" && ending != ".vtt")
        return fail(Msg::SubtitleFormatUnsupported, std::format("Unsupported subtitle format: {}", ending));
    auto mapped = MappedFile::open(path);
    if (!mapped) return std::unexpected(mapped.error());
    const std::string_view bytes(reinterpret_cast<const char *>(mapped->bytes().data()), mapped->bytes().size());
    if (ending == ".srt") return read_srt(bytes, path);
    if (ending == ".vtt") return read_vtt(bytes, path);
    return read_ass(bytes, path);
}

Result<void> write_file(const Data &data, const std::string &path, const std::optional<std::string> &rounding, const FrameGrid *grid,
                        SurgicalStats *stats) {
    const std::string ending = internal::suffix_lower(path);
    // save(): without a rounding (or with an empty one) it is "floor", for SRT too
    const std::string mode = rounding && !rounding->empty() ? *rounding : "floor";
    Result<std::string> bytes = ending == ".ass" || ending == ".ssa" ? ass_bytes(data, mode, grid, stats)
                                : ending == ".srt"                    ? srt_bytes(data, mode, grid, stats)
                                                                      : fail(Msg::SubtitleFormatUnsupported,
                                                                             std::format("Unsupported output format: {}", ending));
    if (!bytes) return std::unexpected(bytes.error());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bytes->data(), static_cast<std::streamsize>(bytes->size()));
    out.close();
    if (!out) return fail(Msg::SubtitleWriteFailed, std::format("cannot write {}: {}", path, std::strerror(errno)));
    return {};
}

} // namespace vsg::subtitles
