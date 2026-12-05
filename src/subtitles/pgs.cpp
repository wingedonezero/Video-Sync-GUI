#include "subtitles/pgs.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <span>

#include "base/file_map.h"

namespace vsg::subtitles {

namespace {

using Bytes = std::span<const uint8_t>;

constexpr uint8_t kPalette = 0x14, kObject = 0x15, kPresentation = 0x16, kWindow = 0x17, kEnd = 0x80;
constexpr uint8_t kEpochStart = 0x80;

struct PaletteEntry {
    uint8_t y = 0, cr = 0, cb = 0, alpha = 0;
};

struct CompositionObject {
    int object_id = 0;
    bool forced = false;
    bool cropped = false;
    int x = 0, y = 0;
    int crop_x = 0, crop_y = 0, crop_width = 0, crop_height = 0;
};

struct ObjectDefinition {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rle;
    bool is_complete = false;
};

struct DisplaySet {
    double pts_ms = 0;
    uint8_t composition_state = 0;
    bool palette_update_only = false;
    int palette_id = 0;
    std::vector<CompositionObject> composition_objects;
    std::vector<PaletteEntry> palette = std::vector<PaletteEntry>(256);
    std::map<int, ObjectDefinition> objects; // by object id
    int video_width = 1920;
    int video_height = 1080;
};

int be16(Bytes data, size_t at) {
    return data[at] << 8 | data[at + 1];
}

// _parse_pcs. Nothing when the segment is too short to be one.
std::optional<DisplaySet> parse_presentation(Bytes payload, double pts_ms) {
    if (payload.size() < 11) return std::nullopt;
    DisplaySet ds;
    ds.pts_ms = pts_ms;
    ds.video_width = be16(payload, 0);
    ds.video_height = be16(payload, 2);
    ds.composition_state = payload[7];
    ds.palette_update_only = (payload[8] & 0x80) != 0;
    ds.palette_id = payload[9];
    const int count = payload[10];
    size_t offset = 11;
    for (int i = 0; i < count; i++) {
        if (offset + 8 > payload.size()) break;
        CompositionObject co;
        co.object_id = be16(payload, offset);
        const uint8_t flags = payload[offset + 3];
        co.cropped = (flags & 0x80) != 0;
        co.forced = (flags & 0x40) != 0;
        co.x = be16(payload, offset + 4);
        co.y = be16(payload, offset + 6);
        offset += 8;
        if (co.cropped && offset + 8 <= payload.size()) {
            co.crop_x = be16(payload, offset);
            co.crop_y = be16(payload, offset + 2);
            co.crop_width = be16(payload, offset + 4);
            co.crop_height = be16(payload, offset + 6);
            offset += 8;
        }
        ds.composition_objects.push_back(co);
    }
    return ds;
}

// _parse_pds: entries of five bytes, each a colour's number and its Y, Cr, Cb and alpha
void parse_palette(Bytes payload, DisplaySet &ds) {
    if (payload.size() < 2) return;
    for (size_t offset = 2; offset + 5 <= payload.size(); offset += 5)
        ds.palette[payload[offset]] = {payload[offset + 1], payload[offset + 2], payload[offset + 3],
                                       payload[offset + 4]};
}

// _parse_ods: an object's picture, which may come in several segments
void parse_object(Bytes payload, DisplaySet &ds) {
    if (payload.size() < 4) return;
    const int object_id = be16(payload, 0);
    const uint8_t sequence = payload[3];
    const bool is_first = (sequence & 0x80) != 0;
    const bool is_last = (sequence & 0x40) != 0;
    if (is_first) {
        if (payload.size() < 11) return;
        const int64_t data_length = payload[4] << 16 | payload[5] << 8 | payload[6];
        ObjectDefinition object;
        object.width = be16(payload, 7);
        object.height = be16(payload, 9);
        object.rle.assign(payload.begin() + 11, payload.end());
        // (the length counts the four bytes of width and height)
        object.is_complete = is_last || static_cast<int64_t>(object.rle.size()) >= data_length - 4;
        ds.objects[object_id] = std::move(object);
    } else {
        const auto found = ds.objects.find(object_id);
        if (found == ds.objects.end()) return; // more of an object that never began
        found->second.rle.insert(found->second.rle.end(), payload.begin() + 4, payload.end());
        if (is_last) found->second.is_complete = true;
    }
}

// _build_rgba_palette: BT.709, the values cut (not rounded) to whole numbers.
// Colour 255 and every colour with an alpha under 14 are nothing at all.
std::vector<Rgba> rgba_palette(const std::vector<PaletteEntry> &palette) {
    std::vector<Rgba> out(256, Rgba{0, 0, 0, 0});
    const auto cut = [](double value) { return static_cast<uint8_t>(std::clamp(value, 0.0, 255.0)); };
    for (size_t i = 0; i < 255; i++) {
        const PaletteEntry &entry = palette[i];
        if (entry.alpha < 14) continue;
        const double y = entry.y;
        const double cr = entry.cr - 128;
        const double cb = entry.cb - 128;
        out[i] = {cut(y + 1.5748 * cr), cut(y - 0.1873 * cb - 0.4681 * cr), cut(y + 1.8556 * cb), entry.alpha};
    }
    return out;
}

// _decode_rle: rows of runs, each row ended by 00 00.
//   CC             one pixel of colour CC (not 0)
//   00 LL          LL pixels of colour 0 (LL 01 to 3F)
//   00 4L LL       up to 16,383 pixels of colour 0
//   00 8L CC       L pixels of colour CC
//   00 CL LL CC    up to 16,383 pixels of colour CC
std::vector<uint8_t> decode_rle(Bytes data, int width, int height) {
    std::vector<uint8_t> bitmap(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
    size_t pos = 0;
    int64_t x = 0;
    int64_t y = 0;
    const auto fill = [&](int64_t run, uint8_t colour) {
        if (run > 0 && x < width) {
            const int64_t end = std::min<int64_t>(x + run, width);
            std::fill(bitmap.begin() + y * width + x, bitmap.begin() + y * width + end, colour);
        }
        x += run;
    };
    while (pos < data.size() && y < height) {
        const uint8_t byte = data[pos++];
        if (byte != 0) {
            if (x < width) bitmap[static_cast<size_t>(y * width + x)] = byte;
            x++;
            continue;
        }
        if (pos >= data.size()) break;
        const uint8_t second = data[pos++];
        if (second == 0) {
            x = 0;
            y++;
        } else if (second < 0x40) {
            x += second;
        } else if (second < 0x80) {
            if (pos >= data.size()) break;
            x += (second - 0x40) << 8 | data[pos++];
        } else if (second < 0xC0) {
            if (pos >= data.size()) break;
            fill(second - 0x80, data[pos++]);
        } else {
            if (pos + 1 >= data.size()) break;
            const int64_t run = (second - 0xC0) << 8 | data[pos];
            fill(run, data[pos + 1]);
            pos += 2;
        }
    }
    return bitmap;
}

// _parse_segments: the file's display sets, each with the palette and the
// objects it can use.
std::vector<DisplaySet> parse_segments(Bytes file) {
    std::vector<DisplaySet> sets;
    std::optional<DisplaySet> current;
    std::map<int, std::vector<PaletteEntry>> epoch_palettes;
    std::map<int, ObjectDefinition> epoch_objects;
    size_t at = 0;
    while (at < file.size()) {
        if (file.size() - at < 13) break;
        const Bytes header = file.subspan(at, 13);
        at += 13;
        if (!(header[0] == 'P' && header[1] == 'G')) {
            // _resync: back one byte, then on to the next "PG" that leaves room for a header
            if (at > 0) at--;
            bool found = false;
            while (at + 13 < file.size()) {
                if (file[at++] != 'P') continue;
                if (at >= file.size()) break;
                if (file[at++] == 'G') {
                    at -= 2;
                    found = true;
                    break;
                }
            }
            if (!found) break;
            continue;
        }
        const uint32_t pts = static_cast<uint32_t>(header[2]) << 24 | static_cast<uint32_t>(header[3]) << 16 |
                             static_cast<uint32_t>(header[4]) << 8 | header[5];
        const uint8_t type = header[10];
        const size_t size = static_cast<size_t>(header[11]) << 8 | header[12];
        const double pts_ms = static_cast<double>(pts) / 90.0;
        if (file.size() - at < size) break; // a segment cut off
        const Bytes payload = file.subspan(at, size);
        at += size;

        if (type == kPresentation) {
            if (current) sets.push_back(std::move(*current));
            current = parse_presentation(payload, pts_ms);
            if (!current) continue;
            if (current->composition_state == kEpochStart) {
                epoch_palettes.clear();
                epoch_objects.clear();
            } else {
                // what the epoch has so far: the palette of this set's number, and every object
                if (const auto kept = epoch_palettes.find(current->palette_id); kept != epoch_palettes.end())
                    current->palette = kept->second;
                current->objects = epoch_objects;
            }
        } else if (type == kWindow) {
            // the windows are read by the Python parser and used by nothing
        } else if (type == kPalette) {
            if (current) {
                parse_palette(payload, *current);
                epoch_palettes[current->palette_id] = current->palette;
            }
        } else if (type == kObject) {
            if (current) {
                parse_object(payload, *current);
                for (const auto &[id, object] : current->objects)
                    if (object.is_complete) epoch_objects[id] = object;
            }
        } else if (type == kEnd) {
            if (current) {
                sets.push_back(std::move(*current));
                current.reset();
            }
        }
        // a segment of any other kind is passed over
    }
    if (current) sets.push_back(std::move(*current));
    return sets;
}

} // namespace

ImageParse parse_pgs(const std::string &path) {
    ImageParse result;
    std::error_code ignored;
    if (!std::filesystem::exists(path, ignored)) {
        result.errors.push_back(std::format("SUP file not found: {}", path));
        return result;
    }
    const auto file = MappedFile::open(path);
    if (!file) {
        result.errors.push_back(std::format("Failed to parse PGS: {}", file.error().text));
        return result;
    }
    const std::vector<DisplaySet> sets = parse_segments(file->bytes());
    if (sets.empty()) {
        result.warnings.push_back("No display sets found in SUP file");
        return result;
    }
    const int video_w = sets[0].video_width;
    const int video_h = sets[0].video_height;
    result.format = "PGS";
    result.frame_width = video_w;
    result.frame_height = video_h;
    result.entry_count = static_cast<int64_t>(sets.size());

    for (size_t i = 0; i < sets.size(); i++) {
        const DisplaySet &ds = sets[i];
        if (ds.composition_objects.empty() || ds.palette_update_only) continue;

        // _render_display_set: every object that is whole, in its colours, cut to its crop
        const std::vector<Rgba> colours = rgba_palette(ds.palette);
        ImageSubtitle sub;
        for (const CompositionObject &co : ds.composition_objects) {
            const auto found = ds.objects.find(co.object_id);
            if (found == ds.objects.end() || !found->second.is_complete) continue;
            const ObjectDefinition &object = found->second;
            if (object.width <= 0 || object.height <= 0) continue;
            ImagePart part;
            part.width = object.width;
            part.height = object.height;
            part.indices = decode_rle(object.rle, object.width, object.height);
            if (co.cropped) {
                const int cx = co.crop_x;
                const int cy = co.crop_y;
                const int cw = std::min(co.crop_width, part.width - cx);
                const int ch = std::min(co.crop_height, part.height - cy);
                if (cw > 0 && ch > 0) {
                    std::vector<uint8_t> cut(static_cast<size_t>(cw) * static_cast<size_t>(ch));
                    for (int r = 0; r < ch; r++)
                        std::copy_n(part.indices.begin() + (cy + r) * part.width + cx, cw, cut.begin() + r * cw);
                    part.indices = std::move(cut);
                    part.width = cw;
                    part.height = ch;
                }
            }
            part.x = co.x;
            part.y = co.y;
            part.colours = colours;
            sub.is_forced = sub.is_forced || co.forced;
            sub.parts.push_back(std::move(part));
        }
        if (sub.parts.empty()) continue;

        // _find_end_time: the next display set that comes later; five seconds when none does
        double end_ms = ds.pts_ms + 5000.0;
        for (size_t next = i + 1; next < sets.size(); next++)
            if (sets[next].pts_ms > ds.pts_ms) {
                end_ms = sets[next].pts_ms;
                break;
            }
        // where each object shown sits, for telling dialogue from signs
        for (const CompositionObject &co : ds.composition_objects) {
            const auto found = ds.objects.find(co.object_id);
            if (found != ds.objects.end() && found->second.is_complete)
                sub.pgs_objects.push_back({co.x, co.y, found->second.width, found->second.height});
        }
        sub.index = static_cast<int64_t>(result.subtitles.size());
        sub.start_ms = static_cast<int64_t>(ds.pts_ms);
        sub.end_ms = static_cast<int64_t>(end_ms);
        sub.width = video_w;
        sub.height = video_h;
        sub.frame_width = video_w;
        sub.frame_height = video_h;
        result.subtitles.push_back(std::move(sub));
    }
    return result;
}

} // namespace vsg::subtitles
