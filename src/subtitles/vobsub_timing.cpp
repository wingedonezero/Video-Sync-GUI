#include "subtitles/vobsub_timing.h"

#include <algorithm>
#include <format>
#include <set>

#include "base/pytext.h"

namespace vsg::subtitles {

namespace {

constexpr int64_t kMinGapMs = 24;
constexpr int64_t kDefaultLastDurationMs = 3000;

// The text as Python's regular expressions see it when it was read as
// Latin-1: a byte is a character; \s is Python's white space, \d a digit 0-9.
bool space(char c) {
    return py::is_space(static_cast<unsigned char>(c));
}
bool digit(char c) {
    return c >= '0' && c <= '9';
}
bool hex_digit(char c) {
    return digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
bool line_start(std::string_view s, size_t p) {
    return p == 0 || s[p - 1] == '\n';
}

struct Cursor {
    std::string_view s;
    size_t at;

    void spaces() {
        while (at < s.size() && space(s[at])) at++;
    }
    bool literal(std::string_view word) {
        if (s.substr(at, word.size()) != word) return false;
        at += word.size();
        return true;
    }
    // \d+ as int() reads it
    std::optional<int64_t> number() {
        const size_t from = at;
        int64_t value = 0;
        while (at < s.size() && digit(s[at])) {
            if (value <= (INT64_MAX - 9) / 10) value = value * 10 + (s[at] - '0');
            at++;
        }
        return at > from ? std::optional(value) : std::nullopt;
    }
};

// ^(\s*timestamp:\s*)(\d+):(\d+):(\d+):(\d+)(\s*,\s*filepos:\s*)([0-9a-fA-F]+)(.*)$   (re.MULTILINE)
std::optional<IdxTimestamp> timestamp_at(std::string_view s, size_t p) {
    Cursor c{s, p};
    c.spaces();
    if (!c.literal("timestamp:")) return std::nullopt;
    c.spaces();
    int64_t parts[4] = {};
    for (int i = 0; i < 4; i++) {
        const auto value = c.number();
        if (!value || (i < 3 && !c.literal(":"))) return std::nullopt;
        parts[i] = *value;
    }
    c.spaces();
    if (!c.literal(",")) return std::nullopt;
    c.spaces();
    if (!c.literal("filepos:")) return std::nullopt;
    c.spaces();
    const size_t hex_from = c.at;
    uint64_t filepos = 0;
    while (c.at < s.size() && hex_digit(s[c.at])) {
        const char h = s[c.at++];
        filepos = filepos * 16 + static_cast<uint64_t>(digit(h) ? h - '0' : (h | 0x20) - 'a' + 10);
    }
    if (c.at == hex_from) return std::nullopt;
    // (.*)$: the rest of the line
    while (c.at < s.size() && s[c.at] != '\n') c.at++;
    IdxTimestamp out;
    out.timestamp_ms = parts[0] * 3600000 + parts[1] * 60000 + parts[2] * 1000 + parts[3];
    out.filepos = static_cast<int64_t>(filepos);
    out.line_start = p;
    out.line_end = c.at;
    return out;
}

// ^\s*delay:\s*[-+]?\d+:\d+:\d+:\d+\s*$   (re.MULTILINE): the end of a match at p, when there is one
std::optional<size_t> delay_line_at(std::string_view s, size_t p) {
    Cursor c{s, p};
    c.spaces();
    if (!c.literal("delay:")) return std::nullopt;
    c.spaces();
    if (c.at < s.size() && (s[c.at] == '-' || s[c.at] == '+')) c.at++;
    for (int i = 0; i < 4; i++)
        if (!c.number() || (i < 3 && !c.literal(":"))) return std::nullopt;
    // \s*$: as much white space as leaves the match ending at a line's end
    size_t run_end = c.at;
    while (run_end < s.size() && space(s[run_end])) run_end++;
    if (run_end == s.size()) return run_end;
    for (size_t k = run_end; k > c.at; k--)
        if (s[k - 1] == '\n') return k - 1;
    return std::nullopt;
}

// HH:MM:SS:mmm
std::string idx_timestamp(int64_t ms) {
    return std::format("{:02d}:{:02d}:{:02d}:{:03d}", ms / 3600000, ms / 60000 % 60, ms / 1000 % 60, ms % 1000);
}

uint16_t be16(std::span<const uint8_t> data, size_t at) {
    return static_cast<uint16_t>(data[at] << 8 | data[at + 1]);
}

} // namespace

std::vector<IdxTimestamp> parse_idx_timestamps(std::string_view idx_text) {
    std::vector<IdxTimestamp> entries;
    for (size_t p = 0; p < idx_text.size();) {
        if (line_start(idx_text, p)) {
            if (auto found = timestamp_at(idx_text, p)) {
                found->index = static_cast<int64_t>(entries.size());
                p = found->line_end;
                entries.push_back(*found);
                continue;
            }
        }
        p++;
    }
    return entries;
}

std::vector<uint8_t> read_spu_at(std::span<const uint8_t> sub, int64_t filepos, int64_t max_read) {
    std::vector<uint8_t> out;
    if (filepos < 0) return out;
    size_t pos = static_cast<size_t>(filepos);
    int64_t read = 0;
    const size_t n = sub.size();
    while (read < max_read && pos + 4 <= n) {
        if (sub[pos] == 0 && sub[pos + 1] == 0 && sub[pos + 2] == 1 && sub[pos + 3] == 0xBA) {
            if (pos + 14 > n) break;
            const size_t stuffing = sub[pos + 13] & 0x07;
            pos += 14 + stuffing;
            read += 14 + static_cast<int64_t>(stuffing);
            continue;
        }
        if (!(sub[pos] == 0 && sub[pos + 1] == 0 && sub[pos + 2] == 1)) break;
        const uint8_t stream_id = sub[pos + 3];
        if (pos + 6 > n) break;
        const size_t packet_length = be16(sub, pos + 4);
        if (packet_length == 0) break;
        const size_t data_start = pos + 6;
        const size_t data_end = data_start + packet_length;
        if (data_end > n) break;
        const std::span<const uint8_t> packet = sub.subspan(data_start, packet_length);
        pos = data_end;
        read += 6 + static_cast<int64_t>(packet_length);
        if (stream_id == 0xB9) break;
        if (stream_id != 0xBD || packet.size() < 3) continue;
        const size_t payload_start = 3 + static_cast<size_t>(packet[2]);
        if (payload_start >= packet.size()) continue;
        const uint8_t substream = packet[payload_start];
        if (!(substream >= 0x20 && substream <= 0x3F)) continue;
        out.insert(out.end(), packet.begin() + static_cast<ptrdiff_t>(payload_start) + 1, packet.end());
        // the subtitle's first two bytes are its own length: stop when it is all there
        if (out.size() >= 2 && out.size() >= be16(out, 0)) break;
    }
    return out;
}

int64_t stop_display_delay_ms(std::span<const uint8_t> spu) {
    if (spu.size() < 4) return 0;
    const size_t first = be16(spu, 2);
    if (first >= spu.size()) return 0;
    size_t pos = first;
    std::set<size_t> seen;
    while (pos + 4 <= spu.size()) {
        if (seen.contains(pos)) break;
        seen.insert(pos);
        const int64_t delay_ticks = be16(spu, pos);
        const size_t next = be16(spu, pos + 2);
        size_t at = pos + 4;
        while (at < spu.size()) {
            const uint8_t command = spu[at++];
            if (command == 0xFF) break;
            if (command == 0x00 || command == 0x01) continue; // forced, start: nothing follows them
            if (command == 0x02) return static_cast<int64_t>(static_cast<double>(delay_ticks * 1024) / 90);
            if (command == 0x03 || command == 0x04) {
                at += 2;
            } else if (command == 0x05) {
                at += 6;
            } else if (command == 0x06) {
                at += 4;
            } else if (command == 0x07) {
                // a colour and contrast change gives its own length
                if (at + 2 > spu.size()) break;
                at += be16(spu, at);
            } else {
                break;
            }
        }
        if (next <= pos) break;
        pos = next;
    }
    return 0;
}

IdxEndTimes infer_idx_end_times(std::span<const IdxTimestamp> entries,
                                std::optional<std::span<const uint8_t>> sub_data) {
    IdxEndTimes out;
    for (size_t i = 0; i < entries.size(); i++) {
        int64_t duration = 0;
        if (sub_data) {
            const std::vector<uint8_t> spu = read_spu_at(*sub_data, entries[i].filepos);
            if (!spu.empty()) duration = stop_display_delay_ms(spu);
        }
        if (duration > 0) {
            out.end_ms.push_back(entries[i].timestamp_ms + duration);
            out.source.emplace_back("spu");
        } else if (i + 1 < entries.size()) {
            out.end_ms.push_back(entries[i + 1].timestamp_ms - kMinGapMs);
            out.source.emplace_back("next_idx");
        } else {
            out.end_ms.push_back(entries[i].timestamp_ms + kDefaultLastDurationMs);
            out.source.emplace_back("default");
        }
    }
    return out;
}

VobSubShift shift_vobsub(std::string_view idx_text, std::optional<std::span<const uint8_t>> sub_data, double delay_ms,
                         const FrameMapping *mapping, bool frame_alignment_audit, bool drop_negative,
                         std::vector<std::string> *log) {
    const auto say = [log](std::string line) {
        if (log) log->push_back(std::move(line));
    };
    VobSubShift result;
    result.requested_delay_ms = delay_ms;
    const std::vector<IdxTimestamp> entries = parse_idx_timestamps(idx_text);
    if (entries.empty()) {
        result.idx_text = std::string(idx_text);
        return result;
    }
    result.entries_total = static_cast<int64_t>(entries.size());
    result.earliest_timestamp_ms = entries[0].timestamp_ms;
    result.latest_timestamp_ms = entries[0].timestamp_ms;
    for (const IdxTimestamp &e : entries) {
        result.earliest_timestamp_ms = std::min(result.earliest_timestamp_ms, e.timestamp_ms);
        result.latest_timestamp_ms = std::max(result.latest_timestamp_ms, e.timestamp_ms);
    }

    IdxEndTimes ends;
    int64_t applied_ms = py::round_half_even(delay_ms);
    if (mapping) {
        ends = infer_idx_end_times(entries, sub_data);
        std::vector<double> endpoints;
        for (const IdxTimestamp &e : entries) endpoints.push_back(static_cast<double>(e.timestamp_ms));
        for (const int64_t end : ends.end_ms) endpoints.push_back(static_cast<double>(end));
        result.delay_choice = choose_uniform_delay(endpoints, delay_ms, *mapping);
        applied_ms = result.delay_choice->applied_ms;
        say(describe_delay_choice("VobSubTiming", *result.delay_choice));
    }
    result.applied_delay_ms = applied_ms;
    result.end_time_sources = ends.source;

    std::vector<bool> dropped(entries.size(), false);
    if (applied_ms < 0 && drop_negative)
        for (size_t i = 0; i < entries.size(); i++)
            if (entries[i].timestamp_ms + applied_ms < 0) {
                dropped[i] = true;
                result.entries_dropped++;
                say(std::format("[VobSubTiming] dropping entry @ {} ms (would shift to {} ms)", entries[i].timestamp_ms,
                                entries[i].timestamp_ms + applied_ms));
            }

    if (frame_alignment_audit && mapping) {
        Tier2FrameAlignment tier2;
        tier2.frame_period_ms = mapping->target->frame_duration_ms();
        tier2.target_fps = 1000.0 / tier2.frame_period_ms;
        tier2.frame_shift = mapping->nominal_shift(delay_ms);
        tier2.grid_label = mapping->target->label();
        for (size_t i = 0; i < entries.size(); i++) {
            if (dropped[i]) continue;
            const int64_t shifted_start = entries[i].timestamp_ms + applied_ms;
            const EndpointAudit start =
                audit_endpoint("start", entries[i].index, static_cast<double>(entries[i].timestamp_ms),
                               static_cast<double>(shifted_start), shifted_start, delay_ms, *mapping);
            tier2.starts_total++;
            if (start.on_target)
                tier2.starts_on_target++;
            else
                tier2.max_start_drift_ms = std::max(tier2.max_start_drift_ms, std::abs(start.would_be_correction_ms));
            tier2.endpoints.push_back(start);

            const int64_t shifted_end = ends.end_ms[i] + applied_ms;
            const EndpointAudit end = audit_endpoint("end", entries[i].index, static_cast<double>(ends.end_ms[i]),
                                                     static_cast<double>(shifted_end), shifted_end, delay_ms, *mapping);
            tier2.ends_total++;
            if (end.on_target)
                tier2.ends_on_target++;
            else
                tier2.max_end_drift_ms = std::max(tier2.max_end_drift_ms, std::abs(end.would_be_correction_ms));
            tier2.endpoints.push_back(end);
        }
        tier2.starts_drifted = tier2.starts_total - tier2.starts_on_target;
        tier2.ends_drifted = tier2.ends_total - tier2.ends_on_target;
        result.tier2 = std::move(tier2);
    }

    // the text again, every timestamp line replaced and every other byte kept
    std::string out;
    size_t cursor = 0;
    for (size_t i = 0; i < entries.size(); i++) {
        out += idx_text.substr(cursor, entries[i].line_start - cursor);
        cursor = entries[i].line_end;
        if (dropped[i]) {
            if (cursor < idx_text.size() && idx_text[cursor] == '\n') cursor++;
            continue;
        }
        const int64_t new_ms = std::max<int64_t>(entries[i].timestamp_ms + applied_ms, 0);
        out += std::format("timestamp: {}, filepos: {:09x}", idx_timestamp(new_ms), entries[i].filepos);
        result.entries_shifted++;
    }
    out += idx_text.substr(cursor);

    // A "delay:" line would be added on top of the new times by whoever reads
    // the file: such lines go, and the blank lines they leave are closed up.
    std::string without;
    size_t kept_from = 0;
    for (size_t p = 0; p < out.size();) {
        if (line_start(out, p)) {
            if (const auto end = delay_line_at(out, p)) {
                without += std::string_view(out).substr(kept_from, p - kept_from);
                kept_from = *end;
                result.delay_lines_stripped++;
                p = *end > p ? *end : p + 1;
                continue;
            }
        }
        p++;
    }
    if (result.delay_lines_stripped > 0) {
        without += std::string_view(out).substr(kept_from);
        // re.sub(r"\n\n+", "\n\n", ...)
        std::string closed;
        size_t newlines = 0;
        for (const char c : without) {
            newlines = c == '\n' ? newlines + 1 : 0;
            if (newlines <= 2) closed += c;
        }
        out = std::move(closed);
        say(std::format(
            "[VobSubTiming] stripped {} pre-existing 'delay:' directive(s) (we produce absolute shifted timestamps)",
            result.delay_lines_stripped));
    }
    result.idx_text = std::move(out);

    say(std::format("[VobSubTiming] shifted {}/{} entries by {:+d} ms (requested {:+.3f} ms), dropped {} entry(s)",
                    result.entries_shifted, entries.size(), applied_ms, delay_ms, result.entries_dropped));
    if (result.tier2) {
        const Tier2FrameAlignment &t = *result.tier2;
        const int64_t drifted = t.starts_drifted + t.ends_drifted;
        say(std::format("[VobSubTiming] frame audit ({:.3f} fps, frame_shift {:+d}): {}/{} starts on target, {}/{} "
                        "ends on target{}",
                        t.target_fps, t.frame_shift, t.starts_on_target, t.starts_total, t.ends_on_target, t.ends_total,
                        drifted > 0 ? std::format(" — {} drifted (max start ±{} ms, max end ±{} ms)", drifted,
                                                  t.max_start_drift_ms, t.max_end_drift_ms)
                                    : std::string()));
        const auto count = [&](std::string_view kind) {
            return std::count(ends.source.begin(), ends.source.end(), kind);
        };
        say(std::format("[VobSubTiming] end-time sources: spu={}, next_idx={}, default={}", count("spu"),
                        count("next_idx"), count("default")));
    }
    return result;
}

} // namespace vsg::subtitles
