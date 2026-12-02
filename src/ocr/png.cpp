#include "ocr/png.h"

#include <fstream>
#include <vector>

#include <zlib.h>

namespace vsg::ocr {
namespace {

void put32(std::string &out, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) out += static_cast<char>((v >> shift) & 0xFF);
}

// A chunk: its length, its four-letter name, its data, and the check sum over name and data.
void chunk(std::string &file, const char *name, const std::string &data) {
    put32(file, static_cast<uint32_t>(data.size()));
    const std::string body = std::string(name, 4) + data;
    file += body;
    put32(file, static_cast<uint32_t>(
                    crc32(0L, reinterpret_cast<const Bytef *>(body.data()), static_cast<uInt>(body.size()))));
}

} // namespace

Result<void> write_png(const std::string &path, int width, int height, int channels, std::span<const uint8_t> pixels) {
    const size_t row = static_cast<size_t>(width) * static_cast<size_t>(channels);
    if (width <= 0 || height <= 0 || (channels != 1 && channels != 3 && channels != 4) ||
        pixels.size() != row * static_cast<size_t>(height))
        return fail(Msg::OcrDebugNotWritten, "a picture of " + std::to_string(width) + "x" + std::to_string(height) +
                                                 " with " + std::to_string(channels) +
                                                 " channels cannot be written as PNG: " + path);
    // every row behind a 0 ("stored as it is"), then all of it packed
    std::vector<uint8_t> raw;
    raw.reserve((row + 1) * static_cast<size_t>(height));
    for (size_t y = 0; y < static_cast<size_t>(height); ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), pixels.begin() + static_cast<std::ptrdiff_t>(y * row),
                   pixels.begin() + static_cast<std::ptrdiff_t>((y + 1) * row));
    }
    uLongf packed_size = compressBound(static_cast<uLong>(raw.size()));
    std::string packed(packed_size, '\0');
    if (compress2(reinterpret_cast<Bytef *>(packed.data()), &packed_size, raw.data(), static_cast<uLong>(raw.size()),
                  6) != Z_OK)
        return fail(Msg::OcrDebugNotWritten, "the picture could not be packed: " + path);
    packed.resize(packed_size);

    std::string file = "\x89PNG\r\n\x1a\n";
    std::string header;
    put32(header, static_cast<uint32_t>(width));
    put32(header, static_cast<uint32_t>(height));
    header += '\x08';                                                       // bits a channel
    header += static_cast<char>(channels == 1 ? 0 : channels == 3 ? 2 : 6); // grey, RGB, RGBA
    header += std::string(3, '\0'); // the standard's packing and filtering, not interlaced
    chunk(file, "IHDR", header);
    chunk(file, "IDAT", packed);
    chunk(file, "IEND", "");

    std::ofstream out(path, std::ios::binary);
    out.write(file.data(), static_cast<std::streamsize>(file.size()));
    out.close();
    if (!out) return fail(Msg::OcrDebugNotWritten, "the picture could not be written: " + path);
    return {};
}

} // namespace vsg::ocr
