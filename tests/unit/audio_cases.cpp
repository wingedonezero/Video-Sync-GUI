// `vsg-unit audio <cases.json>`: runs the audio module's sample arithmetic and
// edit plan (src/audio/samples.h, edit_plan.h) on the cases of
// tests/data/audio_samples.json and prints what each gave, one JSON value per
// line. tests/test_audio_samples.py compares that with what the Python app
// gave.
//
// A float travels as the 16 hex digits of its 8 bytes. A refusal is printed
// as {"error": text, "msg": number}.
//
// The same for the packet parsers (src/audio/frames.h) on the cases of
// tests/data/audio_frames.json (tests/test_audio_frames.py): a case names a
// stream of the file, bytes to overwrite and a length to cut to; a sweep puts
// one byte through all 256 values and prints 256 lines.

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <json.hpp>

#include "audio/dialnorm.h"
#include "audio/edit_plan.h"
#include "audio/finisher.h"
#include "audio/flac_encode.h"
#include "audio/flac_verify.h"
#include "audio/frames.h"
#include "audio/ogg_opus.h"
#include "audio/passthrough.h"
#include "audio/samples.h"
#include "base/file_map.h"
#include "media/stream_tool.h"

namespace {

using nlohmann::json;
using namespace vsg;
using namespace vsg::audio;

double from_bits(const std::string &hex) {
    return std::bit_cast<double>(std::stoull(hex, nullptr, 16));
}

std::string to_bits(double value) {
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(std::bit_cast<uint64_t>(value)));
    return text;
}

json refusal(const Error &error) {
    return {{"error", error.text}, {"msg", static_cast<int>(error.code)}};
}

Result<EditPlan> plan_of(const json &c) {
    std::vector<EditOp> ops;
    for (const json &op : c["ops"]) {
        if (op[0] == "S") {
            ops.emplace_back(Silence{Samples(op[1].get<int64_t>())});
        } else {
            Take take{Samples(op[1].get<int64_t>()), std::nullopt};
            if (!op[2].is_null()) take.end = Samples(op[2].get<int64_t>());
            ops.emplace_back(take);
        }
    }
    std::optional<Samples> cap;
    if (!c["cap"].is_null()) cap = Samples(c["cap"].get<int64_t>());
    return EditPlan::make(std::move(ops), cap);
}

// A case's data: the named stream with the case's bytes overwritten, then cut.
std::vector<uint8_t> stream_of(const json &c, const json &streams) {
    const std::string hex = streams[c["stream"].get<std::string>()];
    std::vector<uint8_t> data;
    for (size_t i = 0; i + 1 < hex.size(); i += 2)
        data.push_back(static_cast<uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
    for (const json &change : c["patch"])
        if (const size_t offset = change[0]; offset < data.size()) data[offset] = change[1].get<uint8_t>();
    if (c.contains("cut") && !c["cut"].is_null()) data.resize(std::min(data.size(), c["cut"].get<size_t>()));
    return data;
}

// [rate, file size, end, positions, sizes, samples, entry flags as text, problems]
json listed(const FrameMap &map) {
    json samples = json::array();
    for (Samples s : map.samples) samples.push_back(s.value);
    std::string entry;
    for (uint8_t e : map.entry) entry += e ? '1' : '0';
    return json::array(
        {map.rate, map.file_size, map.end(), map.pos, map.size, std::move(samples), entry, map.problems});
}

std::vector<uint8_t> unhex(const std::string &hex) {
    std::vector<uint8_t> data;
    for (size_t i = 0; i + 1 < hex.size(); i += 2)
        data.push_back(static_cast<uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
    return data;
}

// One AC-3 / E-AC-3 frame through the dialogue normalisation code
// (tests/data/audio_dialnorm.json): [crc, positions, remove], each as the
// reference file writes it.
json dialnorm_of(const std::vector<uint8_t> &frame) {
    json crc = json::array({nullptr, ac3_crc2(frame), nullptr, checksums_ok(frame, true)});
    if (frame.size() >= 4) {
        crc[0] = ac3_crc1(frame);
        crc[2] = checksums_ok(frame, false);
    }
    json positions;
    if (const auto found = dialnorm_positions(frame)) {
        json bits = json::array();
        for (int i = 0; i < found->count; i++) bits.push_back(found->bit[i]);
        positions = json::array({found->is_eac3, std::move(bits)});
    } else {
        positions = refusal(found.error());
    }
    json remove;
    std::vector<uint8_t> edited = frame;
    if (const auto changed = remove_dialnorm_frame(edited)) {
        json differ = json::array();
        for (size_t i = 0; i < frame.size(); i++)
            if (frame[i] != edited[i]) differ.push_back(json::array({i, edited[i]}));
        remove = json::array({*changed, std::move(differ)});
    } else {
        remove = refusal(changed.error());
    }
    return json::array({std::move(crc), std::move(positions), std::move(remove)});
}

std::string hex_of(std::span<const uint8_t> data) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (uint8_t b : data) {
        out += digits[b >> 4];
        out += digits[b & 15];
    }
    return out;
}

// An Ogg Opus case (tests/data/audio_ogg_opus.json): a file read, or read and
// written again with some of its packets.
json ogg_opus_of(const json &c, const json &streams) {
    const std::vector<uint8_t> data = stream_of(c, streams);
    const auto stream = parse_ogg_opus(data);
    if (!stream) return refusal(stream.error());
    if (c["op"] == "read") {
        json packets = json::array(), granules = json::array();
        for (const OpusPacket &p : stream->packets) packets.push_back(hex_of(p));
        for (Samples g : stream->granules) granules.push_back(g.value);
        const auto pre_skip = stream->pre_skip();
        return json::array({hex_of(stream->head), hex_of(stream->tags), stream->serial, std::move(packets),
                            std::move(granules), pre_skip ? json(pre_skip->value) : json(nullptr),
                            stream->final_granule().value});
    }
    // packets from..to, as far as there are any (as a Python slice)
    const auto count = static_cast<ptrdiff_t>(stream->packets.size());
    const ptrdiff_t from = std::min(c["from"].get<ptrdiff_t>(), count), to = std::min(c["to"].get<ptrdiff_t>(), count);
    std::vector<OpusPacket> packets(stream->packets.begin() + from, stream->packets.begin() + std::max(from, to));
    for (const json &extra : c["extra"]) {
        // [first byte, length]: that byte, then filler
        OpusPacket packet(extra[1].get<size_t>(), 0x55);
        if (!packet.empty()) packet[0] = extra[0].get<uint8_t>();
        packets.push_back(std::move(packet));
    }
    const auto written =
        build_ogg_opus(*stream, packets, Samples(c["pre_skip"].get<int64_t>()), Samples(c["end"].get<int64_t>()));
    if (!written) return refusal(written.error());
    if (written->size() <= 3000) return hex_of(*written);
    return json::array({written->size(), ogg_crc(*written)});
}

// ---- the passthrough cuts (tests/data/audio_passthrough.json) ----

std::string work_dir; // where cut cases write their files (the third argument)

json opt(const std::optional<Ns> &value) {
    return value ? json(value->value) : json(nullptr);
}

std::optional<Ns> opt_ns(const json &value) {
    return value.is_null() ? std::nullopt : std::optional(Ns(value.get<int64_t>()));
}

void write_bytes(const std::string &path, std::span<const uint8_t> data) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
}

std::vector<uint8_t> read_bytes(const std::string &path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

json passthrough_of(const json &c, const json &files) {
    const std::string op = c["op"];
    if (op == "kind") {
        const auto kind = passthrough_kind(c["codec"].get<std::string>());
        return kind ? json(kind_name(*kind)) : json(nullptr);
    }
    if (op == "plan_frames") {
        FrameMap map;
        map.rate = c["rate"];
        const std::string entry = c["entry"];
        for (size_t i = 0; i < entry.size(); i++) {
            map.pos.push_back(static_cast<int64_t>(i));
            map.size.push_back(1);
            map.samples.emplace_back(c["samples"][i].get<int64_t>());
            map.entry.push_back(entry[i] == '1');
        }
        const auto plan = plan_frames(map, Ns(c["delay"].get<int64_t>()), opt_ns(c["end"]));
        if (!plan) return refusal(plan.error());
        return json::array({plan->first, plan->last, plan->sync.value, plan->first_kept.value, opt(plan->end_overrun)});
    }
    if (op == "plan_samples") {
        const auto plan = plan_samples(c["total"], c["rate"], Ns(c["delay"].get<int64_t>()), opt_ns(c["end"]));
        if (!plan) return refusal(plan.error());
        return json::array({plan->first, plan->keep, plan->sync.value, plan->first_kept.value, opt(plan->end_overrun)});
    }
    if (op == "wav_layout") {
        // The file is this start and then zeros up to its size; only the
        // first 65536 bytes are ever looked at.
        std::vector<uint8_t> head = unhex(c["head"]);
        const int64_t file_size = c["file_size"];
        head.resize(static_cast<size_t>(std::min<int64_t>(file_size, 65536)), 0);
        const auto layout = parse_wav_layout(head, file_size);
        if (!layout) return refusal(layout.error());
        return json::array(
            {hex_of(layout->fmt_chunk), layout->data_offset, layout->data_bytes, layout->block_align, layout->rate});
    }
    if (op == "wav_header") {
        WavLayout layout;
        layout.fmt_chunk = unhex(c["fmt"]);
        return hex_of(wav_header(layout, c["data_bytes"].get<int64_t>()));
    }

    const std::vector<uint8_t> data = unhex(files[c["file"].get<std::string>()]);
    const std::string src = work_dir + "/src.bin", dst = work_dir + "/dst.bin";
    write_bytes(src, data);
    std::remove(dst.c_str());
    const PassthroughKind kind = *kind_from_name(c["kind"].get<std::string>());
    const Ns delay(c["delay"].get<int64_t>());
    const bool dialnorm = c["dialnorm"];
    if (op == "cut") {
        const auto cut = cut_passthrough(kind, src, delay, opt_ns(c["end"]), dst, dialnorm);
        if (!cut) return refusal(cut.error());
        json written = nullptr;
        if (cut->output) {
            const std::vector<uint8_t> bytes = read_bytes(*cut->output);
            written = json::array({bytes.size(), ogg_crc(bytes)});
        }
        return json::array({kind_name(cut->kind), cut->rate, cut->sync.value, cut->units_total, cut->dropped_start,
                            cut->dropped_end, cut->first_kept.value, opt(cut->end_overrun), cut->longest_unit.value,
                            cut->dialnorm_frames, unit_name(cut->kind), std::move(written)});
    }
    // "verify": the kept units written as the cut writes them, then spoiled as
    // the case says, then checked.
    const FrameMap map = parse_frames(*frame_family(kind), data);
    const auto plan = plan_frames(map, delay, opt_ns(c["end"]));
    if (!plan) return refusal(plan.error());
    const auto start = static_cast<ptrdiff_t>(map.pos[plan->first]);
    const auto end = static_cast<ptrdiff_t>(map.pos[plan->last] + map.size[plan->last]);
    std::vector<uint8_t> written(data.begin() + start, data.begin() + end);
    if (dialnorm) {
        size_t pos = 0;
        while (const auto header = ac3_header(written, pos)) {
            const size_t size = static_cast<size_t>(header->size);
            if (pos + size > written.size()) break;
            (void)remove_dialnorm_frame(std::span(written).subspan(pos, size));
            pos += size;
        }
    }
    for (const json &change : c["patch"])
        if (const size_t offset = change[0]; offset < written.size()) written[offset] = change[1].get<uint8_t>();
    if (!c["cut_to"].is_null()) written.resize(std::min(written.size(), c["cut_to"].get<size_t>()));
    write_bytes(dst, written);
    const auto checked = verify_frames(src, dst, map, *plan, dialnorm);
    return checked ? json(nullptr) : refusal(checked.error());
}

// ---- the FLAC finisher (tests/data/audio_flac.json) ----

json tools_of_file; // the stand-in ffprobe and ffmpeg scripts of the data file

// count bytes from a seed, as lcg() in tests/reference/gen_audio_flac.py makes them
std::vector<uint8_t> lcg(uint32_t seed, size_t count) {
    uint32_t x = seed & 0x7FFFFFFF;
    std::vector<uint8_t> out;
    for (size_t i = 0; i < count; i++) {
        x = (x * 1103515245u + 12345u) & 0x7FFFFFFF;
        out.push_back(static_cast<uint8_t>(x >> 16));
    }
    return out;
}

// A refusal with the test's folder written as <WORK>.
json placed_refusal(const Error &error) {
    std::string text = error.text;
    for (size_t at; !work_dir.empty() && (at = text.find(work_dir)) != std::string::npos;)
        text.replace(at, work_dir.size(), "<WORK>");
    return {{"error", text}, {"msg", static_cast<int>(error.code)}};
}

json listed(const SourceFormat &f) {
    return json::array({f.codec_name, f.sample_rate, f.channels,
                        f.channel_layout ? json(*f.channel_layout) : json(nullptr), f.bits, f.sample_fmt});
}

SourceFormat format_of(const json &f) {
    SourceFormat format;
    format.codec_name = f[0];
    format.sample_rate = f[1];
    format.channels = f[2];
    if (!f[3].is_null()) format.channel_layout = f[3].get<std::string>();
    format.bits = f[4];
    format.sample_fmt = f[5];
    return format;
}

void write_text(const std::string &path, const std::string &text, bool program = false) {
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
    }
    if (program) std::filesystem::permissions(path, std::filesystem::perms::owner_all);
}

json flac_of(const json &c) {
    const std::string op = c["op"];
    if (op == "layout") {
        const auto layout = default_layout(c["channels"]);
        return layout ? json(*layout) : refusal(layout.error());
    }
    if (op == "native") return is_native_layout(c["layout"].get<std::string>(), c["channels"]);
    if (op == "source_format") {
        // no answer at all: ffprobe failed, which is the caller's refusal
        if (c["text"].is_null()) return json{{"error", "ffprobe failed on <WORK>/src.mka"}, {"msg", 606}};
        const auto format = parse_source_format(c["text"].get<std::string>(), "<WORK>/src.mka", 2);
        if (!format) return refusal(format.error());
        json out = listed(*format);
        out.insert(out.end(),
                   {format->is_float(), format->requantized(), format->out_bits(), format->flac_sample_fmt()});
        return out;
    }
    if (op == "command") {
        const SourceFormat format = format_of(c["format"]);
        const auto plan = plan_of(c);
        Tags tags;
        for (const json &tag : c["tags"]) tags.emplace_back(tag[0], tag[1]);
        const auto graph = build_filter_graph(c["stream"], format, *plan);
        if (!graph) return refusal(graph.error());
        const auto command =
            build_encode_command("ffmpeg", "<WORK>/in put.thd", c["stream"], format, *plan, tags, "<WORK>/out.flac");
        if (!command) return refusal(command.error());
        return json::array({*graph, *command});
    }
    if (op == "scan") {
        SourceFormat format;
        format.channels = c["channels"];
        format.sample_fmt = c["sample_fmt"];
        format.bits = c["bits"];
        const auto plan = plan_of(c);
        const std::vector<uint8_t> data = lcg(c["seed"], c["bytes"]);
        ExpectedScan scan(format, *plan);
        // in pieces of odd sizes: where a piece ends must not matter
        static const size_t sizes[] = {1, 7, 64, 5, 4096, 3, 1000, 2};
        size_t at = 0;
        for (size_t i = 0; at < data.size(); i++) {
            const size_t n = std::min(sizes[i % 8], data.size() - at);
            scan.feed(std::span(data).subspan(at, n));
            at += n;
        }
        const auto expected = scan.finish();
        if (!expected) return refusal(expected.error());
        return json::array({expected->source_samples.value, expected->output_samples.value, expected->sha256});
    }
    if (op == "streaminfo") {
        const std::vector<uint8_t> head = unhex(c["head"]);
        const auto info =
            parse_streaminfo(std::span(head).first(std::min<size_t>(head.size(), 42)), "<WORK>/head.flac");
        if (!info) return refusal(info.error());
        return json::array({info->sample_rate, info->channels, info->bits, info->total_samples, hex_of(info->md5)});
    }
    if (op == "canonical") {
        const auto bytes = canonical_bytes(unhex(c["data"]), c["bits"]);
        return bytes ? json(hex_of(*bytes)) : refusal(bytes.error());
    }
    if (op == "stream_failure") {
        const std::vector<uint8_t> text = unhex(c["text"]);
        const auto failure =
            media::stream_failure("ffmpeg", {reinterpret_cast<const char *>(text.data()), text.size()}, c["rc"]);
        json lines = json::array();
        for (const auto &line : failure.lines) lines.push_back(line.text);
        return json::array({std::move(lines), failure.message});
    }

    // "finish": a whole run against the stand-in programs, which answer from
    // the files written here.
    for (const char *name : {"format.json", "layout.json", "encoded.flac", "src.bin.s32", "src.bin.err", "src.bin.rc",
                             "out.flac.s32", "out.flac.err", "out.flac.rc", "out.flac"})
        std::remove((work_dir + "/" + name).c_str());
    write_text(work_dir + "/ffprobe", tools_of_file["ffprobe"], true);
    write_text(work_dir + "/ffmpeg", tools_of_file["ffmpeg"], true);
    if (!c["format"].is_null()) write_text(work_dir + "/format.json", c["format"]);
    if (!c["layout"].is_null()) write_text(work_dir + "/layout.json", c["layout"]);
    if (!c["flac"].is_null()) write_bytes(work_dir + "/encoded.flac", unhex(c["flac"]));
    write_text(work_dir + "/src.bin", "source");
    write_bytes(work_dir + "/src.bin.s32", unhex(c["source"]));
    write_bytes(work_dir + "/out.flac.s32", unhex(c["decoded"]));
    for (const auto &[which, key] : {std::pair{"src.bin", "source_fail"}, std::pair{"out.flac", "out_fail"}})
        if (!c[key].is_null()) {
            write_text(work_dir + "/" + which + ".rc", std::to_string(c[key][0].get<int>()));
            write_text(work_dir + "/" + which + ".err", c[key][1]);
        }
    FlacTools tools;
    tools.ffmpeg = work_dir + "/ffmpeg";
    tools.ffprobe = work_dir + "/ffprobe";
    const auto plan = plan_of(c);
    const double delay_ms = from_bits(c["delay_ms"]);
    const std::string out = work_dir + "/out.flac";
    const auto result = finish(
        work_dir + "/src.bin", 0, *plan, out,
        [&](const ExpectedOutput &expected) -> Result<Tags> {
            return edit_tags(delay_ms, *plan, "A_TEST", expected.source_samples);
        },
        tools);
    if (!result) return placed_refusal(result.error());
    return json::array(
        {listed(result->format),
         json::array(
             {result->expected.source_samples.value, result->expected.output_samples.value, result->expected.sha256}),
         result->tags,
         result->check ? json::array({result->check->output_samples.value, result->check->problems}) : json(nullptr),
         result->ok(), std::filesystem::exists(out), result->native_layout()});
}

json run(const json &c, const json &streams) {
    const std::string op = c["op"];
    if (op == "layout" || op == "native" || op == "source_format" || op == "command" || op == "scan" ||
        op == "streaminfo" || op == "canonical" || op == "stream_failure" || op == "finish")
        return flac_of(c);
    if (op == "kind" || op == "plan_frames" || op == "plan_samples" || op == "wav_layout" || op == "wav_header" ||
        op == "cut" || op == "verify")
        return passthrough_of(c, streams);
    if (op == "ogg_crc") return ogg_crc(unhex(c["data"]));
    if (op == "packet_samples") {
        const auto samples = opus_packet_samples(unhex(c["data"]));
        return samples ? json(samples->value) : refusal(samples.error());
    }
    if (op == "read" || op == "write") return ogg_opus_of(c, streams);
    if (op == "crc16") return crc16(unhex(c["frame"]));
    if (op == "frame") return dialnorm_of(unhex(c["frame"]));
    if (op == "frames")
        return listed(parse_frames(*family_from_name(c["family"].get<std::string>()), stream_of(c, streams)));
    if (op == "ac3_header") {
        const auto h = ac3_header(stream_of(c, streams), c["pos"].get<size_t>());
        if (!h) return nullptr;
        return json::array({h->size, h->samples, h->rate, h->frame_type, h->substream_id, h->is_eac3});
    }
    if (op == "ms_to_ns") return ms_to_ns(from_bits(c["ms"])).value;
    if (op == "format") {
        SourceFormat fmt;
        fmt.bits = c["bits"];
        fmt.sample_fmt = c["sample_fmt"];
        return {{"is_float", fmt.is_float()},
                {"requantized", fmt.requantized()},
                {"out_bits", fmt.out_bits()},
                {"flac_sample_fmt", fmt.flac_sample_fmt()}};
    }

    if (op == "ns_to_samples" || op == "bake" || op == "end_cap" || op == "plan_for_delay") {
        const Ns ns(c["ns"].get<int64_t>());
        const int64_t rate = c["rate"];
        if (op == "ns_to_samples") return ns_to_samples(ns, rate).value;
        if (op == "end_cap") {
            const auto cap = end_cap_samples(ns, rate);
            return cap ? json(cap->value) : refusal(cap.error());
        }
        const DelayBake bake = bake_delay(ns, rate);
        if (op == "bake")
            return {{"samples", bake.samples.value},
                    {"silence_added", bake.silence_added().value},
                    {"trimmed_start", bake.trimmed_start().value},
                    {"residual_ns", to_bits(bake.residual_ns())}};
        std::optional<Samples> cap;
        if (!c["cap"].is_null()) cap = Samples(c["cap"].get<int64_t>());
        const auto plan = plan_for_delay(bake, cap);
        return plan ? json{{"text", plan->to_string()}} : refusal(plan.error());
    }

    const auto plan = plan_of(c);
    if (!plan) return refusal(plan.error());
    if (op == "plan") return {{"text", plan->to_string()}, {"silence", plan->silence_samples().value}};
    const Samples source(c["source"].get<int64_t>());
    if (op == "output")
        return {{"expected", expected_output_samples(*plan, source).value},
                {"trimmed_end", trimmed_end_samples(*plan, source).value}};
    if (op == "edit_tags") return edit_tags(from_bits(c["ms"]), *plan, c["codec"], source);
    if (op == "delay_tags") {
        const DelayBake bake = bake_delay(Ns(c["ns"].get<int64_t>()), c["rate"]);
        const auto tags = delay_tags(from_bits(c["ms"]), bake, *plan, c["codec"], source);
        return tags ? json(*tags) : refusal(tags.error());
    }
    return "unknown op " + op;
}

} // namespace

// `vsg-unit frames-file <family> <file>`: the packet map of a real file, for
// comparing with the Python app's on files too large for a reference case.
// One JSON line (rate, file size, units, problems), then the map as bytes:
// every position, every size, every sample count (8 bytes each, as the
// machine stores them), every entry flag (1 byte each).
int dump_frame_file(const char *family_name_text, const char *path) {
    const auto family = family_from_name(family_name_text);
    if (!family) {
        std::fprintf(stderr, "no such family: %s\n", family_name_text);
        return 2;
    }
    const auto map = parse_frame_file(*family, path);
    if (!map) {
        std::fprintf(stderr, "%s\n", map.error().text.c_str());
        return 1;
    }
    const json head = {
        {"rate", map->rate}, {"file_size", map->file_size}, {"units", map->units()}, {"problems", map->problems}};
    std::printf("%s\n", head.dump(-1, ' ', true).c_str());
    std::fwrite(map->pos.data(), sizeof(int64_t), map->pos.size(), stdout);
    std::fwrite(map->size.data(), sizeof(int64_t), map->size.size(), stdout);
    std::fwrite(map->samples.data(), sizeof(Samples), map->samples.size(), stdout);
    std::fwrite(map->entry.data(), 1, map->entry.size(), stdout);
    return 0;
}

// `vsg-unit dialnorm-file <file>`: a real AC-3 / E-AC-3 file with dialogue
// normalisation removed from every frame, written to stdout, for comparing
// with the Python app's edit. Frames are walked from the start for as long as
// a whole frame with a valid header follows; what is left is written as it
// is. Counts go to stderr as one JSON line.
int dialnorm_file(const char *path) {
    const auto file = MappedFile::open(path);
    if (!file) {
        std::fprintf(stderr, "%s\n", file.error().text.c_str());
        return 1;
    }
    const std::span<const uint8_t> data = file->bytes();
    size_t pos = 0;
    int64_t frames = 0, changed = 0, crcs_right = 0, crcrsv_set = 0;
    std::vector<uint8_t> frame;
    while (const auto header = ac3_header(data, pos)) {
        const size_t size = static_cast<size_t>(header->size);
        if (pos + size > data.size()) break;
        frame.assign(data.begin() + static_cast<ptrdiff_t>(pos), data.begin() + static_cast<ptrdiff_t>(pos + size));
        frames++;
        if (size >= 16) { // shorter is no real frame; left as it is (in the Python comparison too)
            crcs_right += checksums_ok(frame, header->is_eac3);
            const bool was_set = frame[size - 3] & 1;
            if (const auto edited = remove_dialnorm_frame(frame); edited && *edited) {
                changed++;
                crcrsv_set += !was_set && (frame[size - 3] & 1);
            }
        }
        std::fwrite(frame.data(), 1, frame.size(), stdout);
        pos += size;
    }
    std::fwrite(data.data() + pos, 1, data.size() - pos, stdout);
    const json counts = {
        {"frames", frames}, {"changed", changed}, {"crcs_right", crcs_right}, {"crcrsv_set", crcrsv_set}};
    std::fprintf(stderr, "%s\n", counts.dump().c_str());
    return 0;
}

// `vsg-unit opus-file <file>`: a real Ogg Opus file read and written again
// (every packet, its own pre-skip and final granule), for comparing with the
// Python app. One JSON line (what was read, or the refusal), then the file as
// written.
int opus_file(const char *path) {
    const auto stream = read_ogg_opus(path);
    if (!stream) {
        std::printf("%s\n", json{{"error", stream.error().text}}.dump(-1, ' ', true).c_str());
        return 0;
    }
    json granules = json::array();
    int64_t samples = 0;
    bool countable = true;
    for (Samples g : stream->granules) granules.push_back(g.value);
    for (const OpusPacket &p : stream->packets) {
        const auto n = opus_packet_samples(p);
        countable = countable && n;
        if (n) samples += n->value;
    }
    const auto pre_skip = stream->pre_skip();
    json head = {{"serial", stream->serial},
                 {"packets", stream->packets.size()},
                 {"granules", std::move(granules)},
                 {"pre_skip", pre_skip ? json(pre_skip->value) : json(nullptr)},
                 {"final_granule", stream->final_granule().value},
                 {"samples", countable ? json(samples) : json(nullptr)}};
    const auto written = pre_skip ? build_ogg_opus(*stream, stream->packets, *pre_skip, stream->final_granule())
                                  : Result<std::vector<uint8_t>>(std::vector<uint8_t>());
    head["written"] = written ? json(written->size()) : json(written.error().text);
    std::printf("%s\n", head.dump(-1, ' ', true).c_str());
    if (written) std::fwrite(written->data(), 1, written->size(), stdout);
    return 0;
}

int run_audio_cases(const char *path, const char *work) {
    work_dir = work ? work : "";
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    const json data = json::parse(std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
    // ASCII only, so a line of output is a line whatever the text in it.
    if (data.contains("tools")) tools_of_file = data["tools"];
    const json streams = data.contains("streams") ? data["streams"]
                         : data.contains("files") ? data["files"]
                                                  : json::object();
    for (const json &c : data["cases"]) {
        if (c["op"] == "sweep") {
            // one byte through all its values
            const FrameFamily family = *family_from_name(c["family"].get<std::string>());
            std::vector<uint8_t> bytes = stream_of(c, streams);
            const size_t offset = c["offset"];
            for (int value = 0; value < 256; value++) {
                if (offset < bytes.size()) bytes[offset] = static_cast<uint8_t>(value);
                std::printf("%s\n", listed(parse_frames(family, bytes)).dump(-1, ' ', true).c_str());
            }
            continue;
        }
        std::printf("%s\n", run(c, streams).dump(-1, ' ', true).c_str());
    }
    return 0;
}
