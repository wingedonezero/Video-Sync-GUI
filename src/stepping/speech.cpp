#include "stepping/speech.h"

#include <cmath>
#include <format>

#include "base/crmath.h"
#include "base/npmath.h"
#include "base/pytext.h"

namespace vsg::stepping {

std::vector<std::pair<double, double>> speech_regions(std::span<const float> probabilities, int64_t samples,
                                                      double threshold, double min_speech_ms, double min_silence_ms) {
    const double rate = static_cast<double>(kSpeechRate);
    const double chunk_duration_s = static_cast<double>(kSpeechChunk) / rate;

    // pieces at or above the threshold in a row
    std::vector<std::pair<double, double>> regions;
    bool in_speech = false;
    double speech_start = 0.0;
    int64_t i = 0;
    for (const float probability : probabilities) {
        const double t = static_cast<double>(i) / rate;
        i += kSpeechChunk;
        const bool is_speech = static_cast<double>(probability) >= threshold;
        if (is_speech && !in_speech) {
            speech_start = t;
            in_speech = true;
        } else if (!is_speech && in_speech) {
            const double speech_end = t + chunk_duration_s;
            if ((speech_end - speech_start) * 1000 >= min_speech_ms) regions.emplace_back(speech_start, speech_end);
            in_speech = false;
        }
    }
    // speech up to the end of the audio
    if (in_speech) {
        const double speech_end = static_cast<double>(samples) / rate;
        if ((speech_end - speech_start) * 1000 >= min_speech_ms) regions.emplace_back(speech_start, speech_end);
    }

    // stretches a short silence apart are one
    std::vector<std::pair<double, double>> merged;
    for (const auto &[start, end] : regions) {
        if (!merged.empty() && (start - merged.back().second) * 1000 < min_silence_ms)
            merged.back().second = end;
        else
            merged.emplace_back(start, end);
    }
    return merged;
}

std::vector<std::string> speech_decode_command(const std::string &ffmpeg, const std::string &file, int64_t stream_index,
                                               double edit_time_s) {
    // str(max(0, edit_time_s - 1)): the whole number 0 ("0") unless the time is above it
    const double from = edit_time_s - 1;
    return {ffmpeg,
            "-v",
            "error",
            "-ss",
            from > 0 ? py::repr_float(from) : std::string("0"),
            "-t",
            "2",
            "-i",
            file,
            "-map",
            std::format("0:a:{}", stream_index),
            "-ac",
            "1",
            "-ar",
            "16000",
            "-f",
            "f32le",
            "-acodec",
            "pcm_f32le",
            "pipe:1"};
}

namespace {

// A text put to the right of a field `width` characters wide, as Python's
// "{:>12}" does it: by the count of characters, whatever they are.
std::string right(const std::string &text, size_t width) {
    const size_t have = py::code_points(text).size();
    return have >= width ? text : std::string(width - have, ' ') + text;
}

} // namespace

Result<std::vector<TrackValidation>> validate_tracks(const std::vector<std::pair<std::string, int64_t>> &track_streams,
                                                     double edit_time_s, double threshold,
                                                     const DecodeSpeechWindow &decode,
                                                     const SpeechProbabilities &probabilities,
                                                     std::vector<std::string> &log) {
    std::vector<TrackValidation> validations;
    for (const auto &[track_name, stream_index] : track_streams) {
        const std::optional<std::vector<float>> pcm_16k = decode(stream_index, edit_time_s);
        if (!pcm_16k) {
            validations.push_back({track_name, -120.0, false, "DECODE_ERROR"});
            continue;
        }
        const int64_t size = static_cast<int64_t>(pcm_16k->size());

        // speech at the place: the two seconds begin a second before it
        const auto said = probabilities(*pcm_16k);
        if (!said) return std::unexpected(said.error());
        const double base_t = edit_time_s - 1 > 0 ? edit_time_s - 1 : 0.0;
        bool is_speech = false;
        for (const auto &[start, end] : speech_regions(*said, size, threshold))
            is_speech = is_speech || (base_t + start <= edit_time_s && edit_time_s <= base_t + end);

        // the level of the 100 ms from one second in (of a piece shorter than that: its last 100 ms, as a
        // Python slice from before the start gives them)
        const int64_t center = std::min<int64_t>(size - 1600, kSpeechRate);
        const int64_t from = center >= 0 ? center : std::max<int64_t>(size + center, 0);
        const int64_t to = std::min<int64_t>(center + 1600, size);
        double db = -120.0;
        if (to > from) {
            std::vector<double> squares;
            for (int64_t k = from; k < to; ++k) {
                const double x = static_cast<double>((*pcm_16k)[static_cast<size_t>(k)]);
                squares.push_back(x * x);
            }
            const double rms = std::sqrt(np::mean(squares));
            db = rms > 1e-10 ? 20.0 * cr::log10(rms) : -120.0;
        }

        const char *status = db < -100                ? "TRUE SILENCE"
                             : db < -70               ? "SILENCE"
                             : !is_speech && db < -40 ? "QUIET"
                             : !is_speech             ? "CROSSFADE"
                                                      : "⚠ SPEECH";
        validations.push_back({track_name, db, is_speech, status});
        log.push_back(std::format("    [Tracks] {}: {:>7.1f}dB  VAD={}  → {}", right(track_name, 12), db,
                                  is_speech ? "SPEECH" : " clear", status));
    }
    return validations;
}

} // namespace vsg::stepping
