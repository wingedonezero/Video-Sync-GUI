// Carrying out an edit plan with one ffmpeg run straight into FLAC. Port of
// the Python app's python/vsg_core/audio_processing/encoder.py.
//
// Every take is an exact-sample atrim of the decoded source, every silence an
// exact-length run of digital zeros, joined with concat and capped by the end
// trim. All branches are pinned to one whole-number sample format, so nothing
// is ever converted to floating point on the way.
//
// FLAC settings: ffmpeg's highest compression level, with the predictor order
// capped at 12 so the file stays inside FLAC's streamable subset (level 12
// alone goes to order 32, which hardware decoders may refuse).
//
// Every decode of a source, and of our own FLAC, is strict: by default ffmpeg
// drops a frame that fails to decode (or a DTS-HD MA frame falls back to its
// lossy core) and still exits 0; the check's own decode of the source would
// hold the same damage and agree with it. "-err_detect +crccheck+explode
// -xerror" turns that into a failed track.

#ifndef VSG_AUDIO_FLAC_ENCODE_H
#define VSG_AUDIO_FLAC_ENCODE_H

#include <atomic>
#include <string>
#include <string_view>
#include <vector>

#include "audio/edit_plan.h"
#include "audio/samples.h"
#include "base/error.h"
#include "media/run_tool.h"

namespace vsg::audio {

// The programs a finisher run uses and how its tool runs are logged.
struct FlacTools {
    std::string ffmpeg = "ffmpeg";
    std::string ffprobe = "ffprobe";
    media::ToolLogOptions log;
    const std::atomic<bool> *cancel = nullptr;
};

// The layout FLAC (and players) assume for a stream of that many channels
// that names none. AudioFinishFailed above 8 channels.
Result<std::string> default_layout(int channels);
// One of FLAC's own channel orders (RFC 9639 9.1.3); any other layout is
// stored with a WAVEFORMATEXTENSIBLE_CHANNEL_MASK tag.
bool is_native_layout(std::string_view layout, int channels);
// The layout the FLAC is given: the source's own, else the default.
Result<std::string> output_layout(const SourceFormat &format);

// The decoded format of one audio stream from ffprobe's JSON for it
// (-show_entries stream=codec_name,sample_fmt,sample_rate,channels,
// channel_layout,bits_per_raw_sample,bits_per_sample).
Result<SourceFormat> parse_source_format(std::string_view ffprobe_json, const std::string &path, int stream_index);
// Runs ffprobe on audio stream stream_index of path.
Result<SourceFormat> probe_source_format(const std::string &path, int stream_index, const FlacTools &tools);

// The -filter_complex graph for a plan; its result is labelled [out].
Result<std::string> build_filter_graph(int stream_index, const SourceFormat &format, const EditPlan &plan);
// The whole ffmpeg command, tools.ffmpeg first.
Result<std::vector<std::string>> build_encode_command(const std::string &ffmpeg, const std::string &source, int stream_index,
                                                      const SourceFormat &format, const EditPlan &plan, const Tags &tags,
                                                      const std::string &out);
// Runs it; true when ffmpeg succeeded and the file is there and not empty.
Result<bool> encode(const std::string &source, int stream_index, const SourceFormat &format, const EditPlan &plan,
                    const Tags &tags, const std::string &out, const FlacTools &tools);

// The arguments of every strict decode.
const std::vector<std::string> &strict_decode_args();

} // namespace vsg::audio

#endif
