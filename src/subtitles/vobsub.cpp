#include "subtitles/vobsub.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <optional>
#include <set>
#include <span>

#include "base/file_map.h"
#include "base/pytext.h"

namespace vsg::subtitles {

namespace {

using Bytes = std::span<const uint8_t>;
using Text = std::u32string_view;

// ---- the index file's lines, read as Python's re.match reads them ----

// A place in a line, moved along as pieces of a pattern are found.
struct Scan {
    Text text;
    size_t at = 0;

    bool literal(Text word) {
        if (text.substr(at, word.size()) != word) return false;
        at += word.size();
        return true;
    }
    // \s*
    void spaces() {
        while (at < text.size() && py::is_space(text[at])) at++;
    }
    // (\d+), as int() then reads it: digits of any script. Nothing when there is none.
    std::optional<int64_t> number() {
        const size_t from = at;
        int64_t value = 0;
        while (at < text.size() && py::decimal_digit(text[at]) >= 0) {
            // (a number too long for 64 bits is no frame size or time: it stays at the largest)
            if (value <= (INT64_MAX - 9) / 10) value = value * 10 + py::decimal_digit(text[at]);
            at++;
        }
        return at > from ? std::optional(value) : std::nullopt;
    }
    // ([0-9a-fA-F]+)
    std::optional<int64_t> hex() {
        const size_t from = at;
        uint64_t value = 0;
        for (; at < text.size(); at++) {
            const char32_t c = text[at];
            const int digit = c >= U'0' && c <= U'9'   ? static_cast<int>(c - U'0')
                              : c >= U'a' && c <= U'f' ? static_cast<int>(c - U'a') + 10
                              : c >= U'A' && c <= U'F' ? static_cast<int>(c - U'A') + 10
                                                       : -1;
            if (digit < 0) break;
            value = value * 16 + static_cast<uint64_t>(digit);
        }
        return at > from ? std::optional(static_cast<int64_t>(value)) : std::nullopt;
    }
    // (\w+): letters and numbers of any script, and the underscore
    std::optional<std::u32string> word() {
        const size_t from = at;
        while (at < text.size() && (py::is_alnum(text[at]) || text[at] == U'_')) at++;
        return at > from ? std::optional(std::u32string(text.substr(from, at - from))) : std::nullopt;
    }
};

Text stripped(Text text) {
    size_t from = 0;
    size_t to = text.size();
    while (from < to && py::is_space(text[from])) from++;
    while (to > from && py::is_space(text[to - 1])) to--;
    return text.substr(from, to - from);
}

// int(text, 16) of one colour of the palette line, as far as its low 24 bits
// go (all that is used): an optional sign, an optional "0x", hex digits with
// single underscores between them. Nothing where Python raises ValueError.
std::optional<uint64_t> python_hex(Text text) {
    text = stripped(text);
    size_t at = 0;
    bool negative = false;
    if (at < text.size() && (text[at] == U'+' || text[at] == U'-')) negative = text[at++] == U'-';
    bool underscore_allowed = false;
    if (at + 1 < text.size() && text[at] == U'0' && (text[at + 1] == U'x' || text[at + 1] == U'X')) {
        at += 2;
        underscore_allowed = true; // "0x_ff" is a number
    }
    uint64_t value = 0;
    bool any = false;
    bool last_was_digit = false;
    for (; at < text.size(); at++) {
        const char32_t c = text[at];
        if (c == U'_') {
            if (!(last_was_digit || (underscore_allowed && !any))) return std::nullopt;
            last_was_digit = false;
            underscore_allowed = false;
            continue;
        }
        int digit = py::decimal_digit(c);
        if (digit < 0)
            digit = c >= U'a' && c <= U'f'   ? static_cast<int>(c - U'a') + 10
                    : c >= U'A' && c <= U'F' ? static_cast<int>(c - U'A') + 10
                                             : -1;
        if (digit < 0) return std::nullopt;
        value = value * 16 + static_cast<uint64_t>(digit);
        any = true;
        last_was_digit = true;
    }
    if (!any || !last_was_digit) return std::nullopt;
    return negative ? ~value + 1 : value; // two's complement: the low bits are Python's
}

struct IdxEntry {
    int64_t timestamp_ms = 0;
    int64_t file_position = 0;
};

struct Header {
    int size_x = 720;
    int size_y = 480;
    std::vector<std::array<uint8_t, 3>> palette;
    std::string language = "en";
};

// _parse_idx
void parse_idx(Bytes bytes, Header &header, std::vector<IdxEntry> &entries) {
    // the default palette: 16 greys
    for (int i = 0; i < 16; i++)
        header.palette.push_back(
            {static_cast<uint8_t>(i * 17), static_cast<uint8_t>(i * 17), static_cast<uint8_t>(i * 17)});
    // text mode: UTF-8 with bad bytes replaced; a line ends at "\n", "\r\n" or "\r"
    const std::u32string all = py::code_points(
        py::decode_utf8_replace(std::string_view(reinterpret_cast<const char *>(bytes.data()), bytes.size())));
    size_t line_start = 0;
    while (line_start < all.size()) {
        size_t line_end = line_start;
        while (line_end < all.size() && all[line_end] != U'\n' && all[line_end] != U'\r') line_end++;
        const Text line = stripped(Text(all).substr(line_start, line_end - line_start));
        line_start =
            line_end + (line_end + 1 < all.size() && all[line_end] == U'\r' && all[line_end + 1] == U'\n' ? 2 : 1);

        Scan s{line};
        if (line.starts_with(U"size:")) {
            // size:\s*(\d+)x(\d+)
            s.literal(U"size:");
            s.spaces();
            const auto x = s.number();
            if (x && s.literal(U"x")) {
                if (const auto y = s.number()) {
                    header.size_x = static_cast<int>(std::min<int64_t>(*x, INT32_MAX));
                    header.size_y = static_cast<int>(std::min<int64_t>(*y, INT32_MAX));
                }
            }
        } else if (line.starts_with(U"org:")) {
            // the origin is read by the Python parser and used by nothing
        } else if (line.starts_with(U"palette:")) {
            header.palette.clear();
            Text rest = stripped(line.substr(8));
            // rest.split(",")[:16]
            for (int n = 0; n < 16; n++) {
                const size_t comma = rest.find(U',');
                const Text colour = stripped(rest.substr(0, comma));
                if (!colour.empty()) {
                    if (const auto rgb = python_hex(colour))
                        header.palette.push_back({static_cast<uint8_t>(*rgb >> 16), static_cast<uint8_t>(*rgb >> 8),
                                                  static_cast<uint8_t>(*rgb)});
                    else
                        header.palette.push_back({128, 128, 128});
                }
                if (comma == Text::npos) break;
                rest = rest.substr(comma + 1);
            }
            while (header.palette.size() < 16) header.palette.push_back({128, 128, 128});
        } else if (line.starts_with(U"id:")) {
            // id:\s*(\w+),\s*index:\s*(\d+)
            s.literal(U"id:");
            s.spaces();
            const auto language = s.word();
            if (language && s.literal(U",")) {
                s.spaces();
                if (s.literal(U"index:")) {
                    s.spaces();
                    if (s.number()) header.language = py::utf8(*language);
                }
            }
        } else if (line.starts_with(U"timestamp:")) {
            // timestamp:\s*(\d+):(\d+):(\d+):(\d+),\s*filepos:\s*([0-9a-fA-F]+)
            s.literal(U"timestamp:");
            s.spaces();
            const auto hours = s.number();
            if (!hours || !s.literal(U":")) continue;
            const auto minutes = s.number();
            if (!minutes || !s.literal(U":")) continue;
            const auto seconds = s.number();
            if (!seconds || !s.literal(U":")) continue;
            const auto ms = s.number();
            if (!ms || !s.literal(U",")) continue;
            s.spaces();
            if (!s.literal(U"filepos:")) continue;
            s.spaces();
            const auto filepos = s.hex();
            if (!filepos) continue;
            entries.push_back({*hours * 3600000 + *minutes * 60000 + *seconds * 1000 + *ms, *filepos});
        }
    }
}

// ---- the .sub file ----

// _read_pes_packets: from a subtitle's place in the file, the payloads of
// the subtitle packets that follow, one after the other. (It does not stop
// at the subtitle's own end: it goes on through the packets after it, up to
// about 640 KB, and what is decoded is the first subtitle in what it took.)
std::vector<uint8_t> read_pes_packets(Bytes file, int64_t position) {
    std::vector<uint8_t> data;
    size_t at =
        position < 0 || static_cast<uint64_t>(position) > file.size() ? file.size() : static_cast<size_t>(position);
    // f.read(n): what is there, up to n bytes
    const auto read = [&](size_t n) {
        const size_t got = std::min(n, file.size() - at);
        const Bytes out = file.subspan(at, got);
        at += got;
        return out;
    };
    const int64_t max_read = 65536 * 10;
    int64_t bytes_read = 0;
    while (bytes_read < max_read) {
        const Bytes start = read(4);
        if (start.size() < 4) break;
        if (start[0] == 0 && start[1] == 0 && start[2] == 1 && start[3] == 0xBA) {
            // a pack header: 10 more bytes, then as many stuffing bytes as its last three bits say
            const Bytes pack = read(10);
            if (pack.size() < 10) break;
            const size_t stuffing = pack[9] & 0x07;
            if (stuffing > 0) read(stuffing);
            bytes_read += 14 + static_cast<int64_t>(stuffing);
            continue;
        }
        if (!(start[0] == 0 && start[1] == 0 && start[2] == 1)) break; // no start code: the subtitle data is over
        const uint8_t stream_id = start[3];
        const Bytes length = read(2);
        if (length.size() < 2) break;
        const size_t packet_length = static_cast<size_t>(length[0]) << 8 | length[1];
        bytes_read += 6;
        if (packet_length == 0) break;
        const Bytes packet = read(packet_length);
        if (packet.size() < packet_length) break;
        bytes_read += static_cast<int64_t>(packet_length);
        // private stream 1 carries the subtitles
        if (stream_id == 0xBD && packet.size() >= 3) {
            const size_t payload_start = 3 + static_cast<size_t>(packet[2]);
            if (payload_start < packet.size()) {
                const uint8_t substream = packet[payload_start];
                if (substream >= 0x20 && substream <= 0x3F)
                    data.insert(data.end(), packet.begin() + static_cast<ptrdiff_t>(payload_start) + 1, packet.end());
            }
        }
        if (stream_id == 0xB9) break; // the programme's end code
    }
    return data;
}

uint16_t be16(Bytes data, size_t at) {
    return static_cast<uint16_t>(data[at] << 8 | data[at + 1]);
}

// What a subtitle's control sequences say.
struct Control {
    int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    std::array<int, 4> colour_numbers{0, 1, 2, 3}; // which of the 16 colours each of the 4 is
    std::array<int, 4> alphas{0, 15, 15, 15};      // 0 see-through to 15 solid
    size_t top_field = 4;                          // where the even rows' run lengths start
    size_t bottom_field = 4;
    bool forced = false;
    int64_t duration_ms = 0; // from the stop command; 0 when there is none
};

// _parse_control_sequence. Nothing when the Python code would raise (a
// sequence cut off in the middle of its header).
std::optional<Control> parse_control_sequence(Bytes data, size_t offset, const Header &header) {
    Control c;
    c.x2 = header.size_x - 1;
    c.y2 = header.size_y - 1;
    // the first area command wins: a later sequence must not move the picture
    bool area_set = false;
    size_t pos = offset;
    // a chain of sequences that leads back into itself would never end
    std::set<size_t> visited;
    while (pos + 3 < data.size()) {
        if (visited.contains(offset)) break;
        visited.insert(offset);
        // the delay before this sequence's commands, in units of 1024/90000 s
        const int64_t delay_ticks = be16(data, pos);
        pos += 2;
        if (pos + 2 > data.size()) break;
        const size_t next = be16(data, pos);
        pos += 2;
        while (pos < data.size()) {
            const uint8_t command = data[pos++];
            if (command == 0x00) {
                c.forced = true;
            } else if (command == 0x01) {
                // start display
            } else if (command == 0x02) {
                // stop display: the delay says when. int((ticks * 1024) / 90)
                c.duration_ms = static_cast<int64_t>(static_cast<double>(delay_ticks * 1024) / 90);
            } else if (command == 0x03) {
                // the four colours, the last nibble first
                if (pos + 2 <= data.size()) {
                    const uint8_t b1 = data[pos], b2 = data[pos + 1];
                    c.colour_numbers = {b2 & 0x0F, (b2 >> 4) & 0x0F, b1 & 0x0F, (b1 >> 4) & 0x0F};
                    pos += 2;
                }
            } else if (command == 0x04) {
                if (pos + 2 <= data.size()) {
                    const uint8_t b1 = data[pos], b2 = data[pos + 1];
                    c.alphas = {b2 & 0x0F, (b2 >> 4) & 0x0F, b1 & 0x0F, (b1 >> 4) & 0x0F};
                    pos += 2;
                }
            } else if (command == 0x05) {
                // the picture's area on the frame
                if (pos + 6 <= data.size()) {
                    if (!area_set) {
                        c.x1 = data[pos] << 4 | ((data[pos + 1] >> 4) & 0x0F);
                        c.x2 = (data[pos + 1] & 0x0F) << 8 | data[pos + 2];
                        c.y1 = data[pos + 3] << 4 | ((data[pos + 4] >> 4) & 0x0F);
                        c.y2 = (data[pos + 4] & 0x0F) << 8 | data[pos + 5];
                        area_set = true;
                    }
                    pos += 6;
                }
            } else if (command == 0x06) {
                // where the two fields' run lengths start
                if (pos + 4 <= data.size()) {
                    c.top_field = be16(data, pos);
                    c.bottom_field = be16(data, pos + 2);
                    pos += 4;
                }
            } else if (command == 0x07) {
                // a colour and contrast change, of a length not decoded: its
                // bytes are no commands, so this sequence's commands end here
                break;
            } else if (command == 0xFF) {
                break;
            }
            // any other byte is skipped
        }
        if (next == offset) break;
        offset = next;
        pos = offset;
    }
    return c;
}

// _decode_rle: one run. `only_half`: the run starts in the middle of a byte.
struct Run {
    size_t advance = 0; // bytes to move on by
    int length = 0;
    int colour = 0;
    bool only_half = false;
    bool rest_of_line = false;
};

Run decode_run(Bytes data, size_t index, bool only_half) {
    if (index + 2 >= data.size()) return {0, 0, 0, only_half, true};
    int b1 = data[index];
    int b2 = data[index + 1];
    if (only_half) {
        const int b3 = data[index + 2];
        b1 = ((b1 & 0x0F) << 4) | ((b2 & 0xF0) >> 4);
        b2 = ((b2 & 0x0F) << 4) | ((b3 & 0xF0) >> 4);
    }
    // 16 bits: 000000nnnnnnnncc
    if (b1 >> 2 == 0) {
        const int length = (b1 << 6) | (b2 >> 2);
        const int colour = b2 & 0x03;
        if (length == 0) {
            // to the end of the line
            if (only_half) return {3, length, colour, false, true};
            return {2, length, colour, only_half, true};
        }
        return {2, length, colour, only_half, false};
    }
    // 12 bits: 0000nnnnnncc
    if (b1 >> 4 == 0) {
        const int length = (b1 << 2) | (b2 >> 6);
        const int colour = (b2 & 0x30) >> 4;
        if (only_half) return {2, length, colour, false, false};
        return {1, length, colour, true, false};
    }
    // 8 bits: 00nnnncc
    if (b1 >> 6 == 0) return {1, b1 >> 2, b1 & 0x03, only_half, false};
    // 4 bits: nncc
    const int length = b1 >> 6;
    const int colour = (b1 & 0x30) >> 4;
    if (only_half) return {1, length, colour, false, false};
    return {0, length, colour, true, false};
}

// _decode_rle_field: every second row from start_line. A pixel whose colour
// is see-through is not drawn; what is never reached stays "nothing".
void decode_field(Bytes data, size_t offset, ImagePart &part, int start_line, int width, int height) {
    if (offset >= data.size()) return;
    size_t index = offset;
    bool only_half = false;
    int x = 0;
    int y = start_line;
    while (y < height && index + 2 < data.size()) {
        const Run run = decode_run(data, index, only_half);
        only_half = run.only_half;
        index += run.advance;
        const int length = run.rest_of_line ? width - x : run.length;
        for (int n = 0; n < length; n++) {
            if (x >= width) {
                // the row is full: the next one starts on a whole byte
                if (only_half) {
                    only_half = false;
                    index++;
                }
                x = 0;
                y += 2;
                break;
            }
            if (y < height && part.colours[static_cast<size_t>(run.colour)][3] > 0)
                part.indices[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] =
                    static_cast<uint8_t>(run.colour);
            x++;
        }
        if (x >= width) {
            if (only_half) {
                only_half = false;
                index++;
            }
            x = 0;
            y += 2;
        }
    }
}

constexpr uint8_t kNothing = 4; // a pixel no run reached: no colour

struct Decoded {
    ImagePart part;
    bool forced = false;
    int64_t duration_ms = 0;
};

// _decode_subtitle_packet, with RawVobSubParser's picture
std::optional<Decoded> decode_packet(Bytes data, const Header &header) {
    if (data.size() < 4) return std::nullopt;
    const size_t control_offset = be16(data, 2);
    if (control_offset >= data.size()) return std::nullopt;
    const std::optional<Control> control = parse_control_sequence(data, control_offset, header);
    if (!control) return std::nullopt;
    const int width = control->x2 - control->x1 + 1;
    const int height = control->y2 - control->y1 + 1;
    if (width <= 0 || height <= 0 || width > 2000 || height > 2000) return std::nullopt;

    Decoded out;
    out.forced = control->forced;
    out.duration_ms = control->duration_ms;
    ImagePart &part = out.part;
    part.x = control->x1;
    part.y = control->y1;
    part.width = width;
    part.height = height;
    // the four colours: the disc's own, with the alpha stretched to 0..255
    for (int i = 0; i < 4; i++) {
        const size_t number = static_cast<size_t>(control->colour_numbers[static_cast<size_t>(i)]);
        const std::array<uint8_t, 3> rgb =
            number < header.palette.size() ? header.palette[number] : std::array<uint8_t, 3>{0, 0, 0};
        // int(alpha * 255 / 15)
        const uint8_t alpha =
            static_cast<uint8_t>(static_cast<double>(control->alphas[static_cast<size_t>(i)] * 255) / 15);
        part.colours.push_back({rgb[0], rgb[1], rgb[2], alpha});
    }
    part.colours.push_back({0, 0, 0, 0});
    part.indices.assign(static_cast<size_t>(width) * static_cast<size_t>(height), kNothing);
    decode_field(data, control->top_field, part, 0, width, height);
    decode_field(data, control->bottom_field, part, 1, width, height);
    return out;
}

std::string lowered_suffix(const std::string &path) {
    const std::string name = py::path_name(path);
    return py::lower_ascii(name.substr(py::path_stem(path).size()));
}

} // namespace

ImageParse parse_vobsub(const std::string &path) {
    ImageParse result;
    const bool is_sub = lowered_suffix(path) == ".sub";
    const std::string idx_path = is_sub ? py::path_with_suffix(path, ".idx") : path;
    const std::string sub_path = is_sub ? path : py::path_with_suffix(path, ".sub");
    std::error_code ignored;
    if (!std::filesystem::exists(idx_path, ignored)) {
        result.errors.push_back(std::format("IDX file not found: {}", idx_path));
        return result;
    }
    if (!std::filesystem::exists(sub_path, ignored)) {
        result.errors.push_back(std::format("SUB file not found: {}", sub_path));
        return result;
    }
    const auto idx_file = MappedFile::open(idx_path);
    if (!idx_file) {
        result.errors.push_back(std::format("Failed to parse VobSub: {}", idx_file.error().text));
        return result;
    }
    Header header;
    std::vector<IdxEntry> entries;
    parse_idx(idx_file->bytes(), header, entries);
    result.format = "VobSub";
    result.frame_width = header.size_x;
    result.frame_height = header.size_y;
    result.language = header.language;
    result.entry_count = static_cast<int64_t>(entries.size());
    if (entries.empty()) {
        result.warnings.push_back("No subtitle entries found in IDX file");
        return result;
    }
    const auto sub_file = MappedFile::open(sub_path);
    if (!sub_file) {
        result.errors.push_back(std::format("Failed to parse VobSub: {}", sub_file.error().text));
        return result;
    }

    for (size_t i = 0; i < entries.size(); i++) {
        const IdxEntry &entry = entries[i];
        const std::vector<uint8_t> data = read_pes_packets(sub_file->bytes(), entry.file_position);
        if (data.size() < 4) continue;
        std::optional<Decoded> decoded = decode_packet(data, header);
        if (!decoded) continue;

        // The end: the disc's own stop time when the subtitle has one; else
        // just before the next subtitle; else three seconds for the last one.
        const bool has_duration = decoded->duration_ms > 0;
        const bool has_next = i + 1 < entries.size();
        int64_t end_ms = has_duration ? entry.timestamp_ms + decoded->duration_ms
                         : has_next   ? entries[i + 1].timestamp_ms - kVobSubMinGapMs
                                      : entry.timestamp_ms + kVobSubLastDurationMs;
        const int64_t duration = end_ms - entry.timestamp_ms;
        if (duration > kVobSubMaxDurationMs) end_ms = entry.timestamp_ms + kVobSubMaxDurationMs;
        // a stop time of the disc's own is trusted however short; a made-up one is at least a second
        if (!has_duration && duration < kVobSubMinDurationMs)
            end_ms = has_next ? std::min(entry.timestamp_ms + kVobSubMinDurationMs,
                                         entries[i + 1].timestamp_ms - kVobSubMinGapMs)
                              : entry.timestamp_ms + kVobSubMinDurationMs;

        ImageSubtitle sub;
        sub.index = static_cast<int64_t>(i);
        sub.start_ms = entry.timestamp_ms;
        sub.end_ms = end_ms;
        sub.frame_width = header.size_x;
        sub.frame_height = header.size_y;
        sub.is_forced = decoded->forced;
        for (const auto &rgb : header.palette) sub.palette.push_back({rgb[0], rgb[1], rgb[2], 255});

        // _lay_on_full_frame: a picture smaller than the frame is laid on a
        // frame-sized one at its place (as the PGS pictures are), so that all
        // that follows works in frame coordinates. One that spans the frame
        // already is left as it is, at its own place.
        ImagePart &part = decoded->part;
        result.normalize_total++;
        const int frame_w = header.size_x;
        const int frame_h = header.size_y;
        const int px = std::max(0, std::min(part.x, frame_w - 1));
        const int py_ = std::max(0, std::min(part.y, frame_h - 1));
        const int pw = std::min(part.width, frame_w - px);
        const int ph = std::min(part.height, frame_h - py_);
        const bool spans = part.width >= frame_w && part.height >= frame_h;
        if (frame_w <= 0 || frame_h <= 0 || spans || pw <= 0 || ph <= 0) {
            sub.x = part.x;
            sub.y = part.y;
            sub.width = part.width;
            sub.height = part.height;
            part.x = part.y = 0;
        } else {
            if (pw != part.width || ph != part.height) result.normalize_clamped++;
            result.normalized_to_full_frame++;
            sub.x = sub.y = 0;
            sub.width = frame_w;
            sub.height = frame_h;
            part.x = px;
            part.y = py_;
        }
        sub.parts.push_back(std::move(part));
        result.subtitles.push_back(std::move(sub));
    }
    return result;
}

} // namespace vsg::subtitles
