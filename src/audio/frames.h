// mkvmerge's packet rules for raw audio streams. Port of the Python app's
// python/vsg_core/audio_processing/frames.py.
//
// A track that keeps its codec can only be cut where mkvmerge will see a
// packet boundary when it muxes the file. Each parser here walks a raw file
// (as mkvextract writes it) the way MKVToolNix 103.0's reader and packetizer
// do, and gives mkvmerge's packets ("units"): where each starts, its size,
// how many samples it lasts on the packetizer's clock, and whether a decoder
// can start on it. Anything mkvmerge would skip, resync over or time wrongly
// is reported as a problem, never guessed around: a map with problems is not
// cut.
//
// Sources (MKVToolNix 103.0, the same in MKVToolNix-Mod): common/ac3.cpp,
// output/p_ac3.cpp, common/truehd.cpp, output/p_truehd.cpp, common/dts.cpp,
// output/p_dts.cpp, common/aac.cpp, output/p_aac.cpp, common/mp3.cpp,
// output/p_mp3.cpp.

#ifndef VSG_AUDIO_FRAMES_H
#define VSG_AUDIO_FRAMES_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "base/types.h"

namespace vsg::audio {

// The codec families cut by bytes, one parser each.
enum class FrameFamily { Ac3, TrueHd, Dts, Aac, Mpa };

const char *family_name(FrameFamily family); // "ac3", "truehd", "dts", "aac", "mpa"
std::optional<FrameFamily> family_from_name(std::string_view name);

// mkvmerge's packets of one raw stream. Unit i covers bytes pos[i] to
// pos[i] + size[i] and lasts samples[i] samples at rate. entry[i] is 1 when a
// decoder can start on it (and mkvmerge times a file that starts there
// correctly).
struct FrameMap {
    FrameFamily family = FrameFamily::Ac3;
    int64_t rate = 0;
    std::vector<int64_t> pos;
    std::vector<int64_t> size;
    std::vector<Samples> samples;
    std::vector<uint8_t> entry;
    std::vector<std::string> problems;
    int64_t file_size = 0;

    size_t units() const { return pos.size(); }
    // The byte one past the last complete unit.
    int64_t end() const { return pos.empty() ? 0 : pos.back() + size.back(); }
};

// The fields of an AC-3 / E-AC-3 sync frame header a cut needs.
struct Ac3Header {
    int64_t size = 0;
    int64_t samples = 0;
    int64_t rate = 0;
    int frame_type = 0; // 0 independent, 1 dependent, 2 converted from AC-3
    int substream_id = 0;
    bool is_eac3 = false;
};

// The header at pos as mkvmerge reads it; empty when it is not one.
std::optional<Ac3Header> ac3_header(std::span<const uint8_t> data, size_t pos);

FrameMap parse_frames(FrameFamily family, std::span<const uint8_t> data);

// Parses a raw file without reading it into memory. An empty file gives a map
// whose one problem says so.
Result<FrameMap> parse_frame_file(FrameFamily family, const std::string &path);

} // namespace vsg::audio

#endif
