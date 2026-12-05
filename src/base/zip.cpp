#include "base/zip.h"

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>

#include <sys/stat.h>

#include <zlib.h>

namespace vsg {

namespace {

namespace fs = std::filesystem;

void put16(std::string &out, uint32_t value) {
    out.push_back(static_cast<char>(value & 0xFF));
    out.push_back(static_cast<char>((value >> 8) & 0xFF));
}

void put32(std::string &out, uint32_t value) {
    put16(out, value & 0xFFFF);
    put16(out, value >> 16);
}

// The bytes as a raw deflate stream (no zlib header: what a zip entry holds).
Result<std::string> deflated(const std::string &data) {
    z_stream stream{};
    if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        return fail(Msg::ZipWriteFailed, "the compressor could not be started");
    std::string out(deflateBound(&stream, static_cast<uLong>(data.size())), '\0');
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.data()));
    stream.avail_in = static_cast<uInt>(data.size());
    stream.next_out = reinterpret_cast<Bytef *>(out.data());
    stream.avail_out = static_cast<uInt>(out.size());
    const int ended = deflate(&stream, Z_FINISH);
    out.resize(stream.total_out);
    deflateEnd(&stream);
    if (ended != Z_STREAM_END) return fail(Msg::ZipWriteFailed, "the data could not be compressed");
    return out;
}

// A file's time of last change as a zip keeps it (local time, two-second
// steps, from 1980 on).
std::pair<uint16_t, uint16_t> dos_time(const std::string &path) {
    struct stat info{};
    std::tm when{};
    const std::time_t changed = ::stat(path.c_str(), &info) == 0 ? info.st_mtime : std::time(nullptr);
    ::localtime_r(&changed, &when);
    if (when.tm_year < 80) return {0, static_cast<uint16_t>((1 << 5) | 1)}; // 1980-01-01
    return {static_cast<uint16_t>((when.tm_hour << 11) | (when.tm_min << 5) | (when.tm_sec / 2)),
            static_cast<uint16_t>(((when.tm_year - 80) << 9) | ((when.tm_mon + 1) << 5) | when.tm_mday)};
}

} // namespace

Result<void> write_zip(const std::string &zip_path, const std::vector<ZipEntry> &entries) {
    if (entries.size() > 0xFFFF)
        return fail(Msg::ZipWriteFailed, std::format("{}: too many files for a zip", zip_path));
    const std::string part = zip_path + ".part";
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    std::string directory;
    uint64_t offset = 0;
    const auto give_up = [&](std::string why) -> Result<void> {
        out.close();
        std::error_code ignored;
        fs::remove(part, ignored);
        return fail(Msg::ZipWriteFailed, std::move(why));
    };
    for (const ZipEntry &entry : entries) {
        std::ifstream file(entry.path, std::ios::binary);
        if (!file) return give_up(std::format("{} cannot be read", entry.path));
        const std::string data((std::istreambuf_iterator<char>(file)), {});
        const auto packed = deflated(data);
        if (!packed) return give_up(std::format("{}: {}", entry.path, packed.error().text));
        if (data.size() >= 0xFFFFFFFFull || offset + packed->size() >= 0xFFFFFFFFull || entry.name.size() > 0xFFFF)
            return give_up(std::format("{} is too large for a zip", entry.path));
        const uint32_t sum = static_cast<uint32_t>(
            crc32(crc32(0L, Z_NULL, 0), reinterpret_cast<const Bytef *>(data.data()), static_cast<uInt>(data.size())));
        const auto [time, date] = dos_time(entry.path);
        // what both headers hold of the entry (0x0800: the name is UTF-8; method 8: deflate)
        std::string facts;
        put16(facts, 20), put16(facts, 0x0800), put16(facts, 8), put16(facts, time), put16(facts, date);
        put32(facts, sum), put32(facts, static_cast<uint32_t>(packed->size())),
            put32(facts, static_cast<uint32_t>(data.size()));
        put16(facts, static_cast<uint32_t>(entry.name.size())), put16(facts, 0);

        std::string local;
        put32(local, 0x04034b50);
        local += facts + entry.name;
        out << local << *packed;

        put32(directory, 0x02014b50);
        put16(directory, (3 << 8) | 20); // made on Unix
        directory += facts;
        put16(directory, 0), put16(directory, 0), put16(directory, 0); // no comment, disk 0, no internal attributes
        put32(directory, 0100644u << 16);                              // a plain file, rw-r--r--
        put32(directory, static_cast<uint32_t>(offset));
        directory += entry.name;
        offset += local.size() + packed->size();
    }
    if (offset + directory.size() >= 0xFFFFFFFFull) return give_up(std::format("{}: too large for a zip", zip_path));
    std::string end;
    put32(end, 0x06054b50), put16(end, 0), put16(end, 0);
    put16(end, static_cast<uint32_t>(entries.size())), put16(end, static_cast<uint32_t>(entries.size()));
    put32(end, static_cast<uint32_t>(directory.size())), put32(end, static_cast<uint32_t>(offset)), put16(end, 0);
    out << directory << end;
    out.close();
    if (!out) return give_up(std::format("{} cannot be written", zip_path));
    std::error_code failed;
    fs::rename(part, zip_path, failed);
    if (failed) return give_up(std::format("{} cannot be written: {}", zip_path, failed.message()));
    return {};
}

Result<void> read_gzip(const std::string &path, const std::function<bool(std::string_view)> &on_bytes) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return fail(Msg::GzipUnreadable, std::format("{} cannot be opened", path));
    z_stream stream{};
    // (16 + MAX_WBITS: a gzip header and trailer, not zlib's)
    if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK)
        return fail(Msg::GzipUnreadable, "the unpacker could not be made");
    std::vector<char> packed(64 * 1024), plain(256 * 1024);
    bool in_member = false; // a member was begun and has not ended
    Result<void> result;
    for (bool more = true; more && result;) {
        in.read(packed.data(), static_cast<std::streamsize>(packed.size()));
        const std::streamsize got = in.gcount();
        if (got <= 0) break;
        stream.next_in = reinterpret_cast<Bytef *>(packed.data());
        stream.avail_in = static_cast<uInt>(got);
        while (stream.avail_in > 0) {
            if (!in_member) {
                // between two members and after the last, zero bytes count for nothing
                if (*stream.next_in == 0) {
                    ++stream.next_in;
                    --stream.avail_in;
                    continue;
                }
                inflateReset(&stream);
                in_member = true;
            }
            stream.next_out = reinterpret_cast<Bytef *>(plain.data());
            stream.avail_out = static_cast<uInt>(plain.size());
            const int status = inflate(&stream, Z_NO_FLUSH);
            if (status != Z_OK && status != Z_STREAM_END) {
                result = fail(Msg::GzipUnreadable, std::format("{} is no gzip file, or a damaged one ({})", path,
                                                               stream.msg ? stream.msg : "it cannot be unpacked"));
                break;
            }
            if (status == Z_STREAM_END) in_member = false;
            const size_t made = plain.size() - stream.avail_out;
            if (made > 0 && !on_bytes(std::string_view(plain.data(), made))) {
                more = false;
                in_member = false;
                break;
            }
        }
    }
    inflateEnd(&stream);
    if (result && in_member) return fail(Msg::GzipUnreadable, std::format("{} ends before its end mark", path));
    return result;
}

} // namespace vsg
