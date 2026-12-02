// Cutting an audio track that keeps its codec, so mkvmerge only ever gets a
// --sync of 0 or more. Port of the Python app's
// python/vsg_core/audio_processing/passthrough.py.
//
// mkvmerge's own negative --sync drops whole packets by time and never checks
// that the first one left can start a decoder; nothing trims the end. Here
// the app makes both cuts itself, on the boundaries mkvmerge will see:
//
// - byte codecs (AC-3 / E-AC-3, TrueHD / MLP, DTS, AAC, MPEG audio): whole
//   units from frames.h, the first kept one an entry unit (a TrueHD major
//   sync, an E-AC-3 independent frame with its dependents, never a lone DTS
//   extension);
// - PCM (WAV): any sample;
// - Opus: any sample, through the Ogg pre-skip and end granule (nothing is
//   encoded again).
//
// The first kept unit lands on a whole millisecond (sync): what is left of the
// exact delay, rounded once. Every file written is read again and checked
// against the plan before it is used. Nothing inside a kept unit changes,
// except the optional dialogue normalisation edit (dialnorm.h).
//
// A refusal (AudioCutRefused) means the track cannot be cut safely; the
// caller keeps the original and leaves it to mkvmerge.

#ifndef VSG_AUDIO_PASSTHROUGH_H
#define VSG_AUDIO_PASSTHROUGH_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "audio/frames.h"
#include "base/error.h"
#include "base/types.h"

namespace vsg::audio {

enum class PassthroughKind { Ac3, TrueHd, Dts, Aac, Mpa, Pcm, Opus };

const char *kind_name(PassthroughKind kind); // "ac3", "truehd", "dts", "aac", "mpa", "pcm", "opus"
std::optional<PassthroughKind> kind_from_name(std::string_view name);
// What the kind is counted in: "frames", "access units", "packets", "samples".
const char *unit_name(PassthroughKind kind);

// How a codec (a Matroska codec id, "A_EAC3") is cut; empty when the app
// leaves it to mkvmerge.
std::optional<PassthroughKind> passthrough_kind(std::string_view codec_id);
// The parser family of a kind cut in bytes; empty for PCM and Opus.
std::optional<FrameFamily> frame_family(PassthroughKind kind);

// What the cut did to one track.
struct PassthroughCut {
    PassthroughKind kind = PassthroughKind::Ac3;
    int64_t rate = 0;
    Ms sync{0};                        // what mkvmerge gets (0 or more)
    std::optional<std::string> output; // the file to mux; empty: the extraction is muxed as it is
    int64_t units_total = 0;           // in the kind's units (unit_name)
    int64_t dropped_start = 0;
    int64_t dropped_end = 0;
    Ns first_kept{0}; // the exact time of the first kept unit (delay applied), before rounding
    // How far the kept audio runs past the video end; empty when nothing was
    // trimmed (no end given, or the track ends before the video does).
    std::optional<Ns> end_overrun;
    Ns longest_unit{0};
    int64_t dialnorm_frames = 0; // frames the dialogue normalisation edit changed
};

// The units kept of a byte codec's file.
struct FramePlan {
    size_t first = 0;
    size_t last = 0; // inclusive
    Ms sync{0};
    Ns first_kept{0};
    std::optional<Ns> end_overrun;
};

// First kept unit: the first entry unit with t + delay >= 0 (mkvmerge's rule
// plus "a decoder can start here"). Last kept unit: the last one that starts
// before the video end, where the units really land (sync + offset).
Result<FramePlan> plan_frames(const FrameMap &map, Ns delay, std::optional<Ns> video_end);

// The samples kept of a PCM or Opus track.
struct SamplePlan {
    int64_t first = 0; // first kept sample
    int64_t keep = 0;  // samples kept
    Ms sync{0};
    Ns first_kept{0};
    std::optional<Ns> end_overrun;
};

// A cut to the sample: the first sample with t + delay >= 0, the last one
// starting before the video end where the samples really land.
Result<SamplePlan> plan_samples(int64_t total, int64_t rate, Ns delay, std::optional<Ns> video_end);

// Where the samples are in a WAV (RIFF or RF64) file of whole-number PCM.
struct WavLayout {
    std::vector<uint8_t> fmt_chunk; // "fmt " with its size and body, copied as it is
    int64_t data_offset = 0;
    int64_t data_bytes = 0; // whole sample frames only
    int64_t block_align = 0;
    int64_t rate = 0;
};

// head: the file's start (only its first 65536 bytes are looked at).
Result<WavLayout> parse_wav_layout(std::span<const uint8_t> head, int64_t file_size);
Result<WavLayout> read_wav_layout(const std::string &path);
// The header of a WAV file with this format and that many bytes of samples
// (RF64 when it does not fit RIFF).
std::vector<uint8_t> wav_header(const WavLayout &layout, int64_t data_bytes);

// Reads a cut byte-codec file again and checks it against the plan: the same
// units, and the bytes of the source range (apart from what the dialogue
// normalisation edit may change, when it ran).
Result<void> verify_frames(const std::string &src, const std::string &dst, const FrameMap &map, const FramePlan &plan,
                           bool dialnorm);

// Plans, writes and checks the cut of one extracted track. delay is the
// track's exact delay; video_end the video's end on the output's timeline,
// or empty for no end trim. dst is written only when something changes.
// remove_dialnorm applies to AC-3 / E-AC-3 only.
Result<PassthroughCut> cut_passthrough(PassthroughKind kind, const std::string &src, Ns delay,
                                       std::optional<Ns> video_end, const std::string &dst,
                                       bool remove_dialnorm = false);

} // namespace vsg::audio

#endif
