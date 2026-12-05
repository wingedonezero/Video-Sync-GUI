#include "stepping/boundary.h"

#include <algorithm>
#include <cmath>
#include <format>

#include <json.hpp>

#include "base/crmath.h"
#include "base/npmath.h"
#include "base/pytext.h"
#include "stepping/timeline.h"

namespace vsg::stepping {

namespace {

// Python's int() of a float: toward zero. (A time that is no number at all
// does not reach here from the app; it is taken for 0.)
int64_t whole_part(double x) {
    if (!std::isfinite(x)) return 0;
    return static_cast<int64_t>(std::trunc(std::clamp(x, -9.0e18, 9.0e18)));
}

// The level of 32-bit samples in dB below full scale: the root of the mean
// square (numpy's mean), -96 for all zeros.
double level_db(std::span<const int32_t> window, std::vector<double> &squares) {
    squares.resize(window.size());
    for (size_t i = 0; i < window.size(); ++i) {
        const double x = static_cast<double>(window[i]);
        squares[i] = x * x;
    }
    const double rms = std::sqrt(np::mean(squares));
    return rms > 1e-10 ? 20.0 * cr::log10(rms / 2147483648.0) : -96.0;
}

// _maybe_emit_zone
void maybe_emit_zone(std::vector<SilenceZone> &zones, double run_start, double run_end,
                     const std::vector<double> &run_dbs, int64_t min_silence_samples, int64_t sample_rate) {
    const double dur_samples = (run_end - run_start) * static_cast<double>(sample_rate);
    if (dur_samples >= static_cast<double>(min_silence_samples))
        zones.push_back({run_start, run_end, (run_start + run_end) / 2.0, np::mean(run_dbs),
                         (run_end - run_start) * 1000.0, "rms"});
}

// float(...) of a JSON value as Python's json gives it: a text read as a
// number, a number, true and false as 1 and 0; nothing for anything else.
std::optional<double> python_float(const nlohmann::json &value) {
    if (value.is_string()) return py::to_float(value.get<std::string>());
    if (value.is_boolean()) return value.get<bool>() ? 1.0 : 0.0;
    if (value.is_number()) return value.get<double>();
    return std::nullopt;
}

} // namespace

std::vector<SilenceZone> find_silence_zones_rms(std::span<const int32_t> pcm, int64_t sample_rate, double start_s,
                                                double end_s, double threshold_db, double min_duration_ms) {
    const double rate = static_cast<double>(sample_rate);
    const int64_t start_sample = std::max<int64_t>(0, whole_part(start_s * rate));
    const int64_t end_sample = std::min<int64_t>(static_cast<int64_t>(pcm.size()), whole_part(end_s * rate));
    if (end_sample <= start_sample) return {};

    const int64_t window_size = std::max<int64_t>(1, whole_part(0.02 * rate));
    const int64_t min_silence_samples = whole_part((min_duration_ms / 1000.0) * rate);

    std::vector<SilenceZone> zones;
    std::optional<double> run_start;
    std::vector<double> run_dbs, squares;
    for (int64_t pos = start_sample; pos < end_sample - window_size; pos += window_size) {
        const double db = level_db(pcm.subspan(static_cast<size_t>(pos), static_cast<size_t>(window_size)), squares);
        if (db < threshold_db) {
            if (!run_start) {
                run_start = static_cast<double>(pos) / rate;
                run_dbs.assign(1, db);
            } else {
                run_dbs.push_back(db);
            }
        } else if (run_start) {
            maybe_emit_zone(zones, *run_start, static_cast<double>(pos) / rate, run_dbs, min_silence_samples,
                            sample_rate);
            run_start.reset();
            run_dbs.clear();
        }
    }
    if (run_start)
        maybe_emit_zone(zones, *run_start, static_cast<double>(end_sample) / rate, run_dbs, min_silence_samples,
                        sample_rate);
    return zones;
}

std::vector<double> detect_transients(std::span<const int32_t> pcm, int64_t sample_rate, double start_s, double end_s,
                                      double threshold_db, double window_ms) {
    const double rate = static_cast<double>(sample_rate);
    const int64_t start_sample = std::max<int64_t>(0, whole_part(start_s * rate));
    const int64_t end_sample = std::min<int64_t>(static_cast<int64_t>(pcm.size()), whole_part(end_s * rate));
    if (end_sample <= start_sample) return {};

    const int64_t window_size = std::max<int64_t>(1, whole_part((window_ms / 1000.0) * rate));
    std::vector<double> transients, squares;
    std::optional<double> prev_db;
    for (int64_t pos = start_sample; pos < end_sample - window_size; pos += window_size) {
        const double db = level_db(pcm.subspan(static_cast<size_t>(pos), static_cast<size_t>(window_size)), squares);
        // (a jump up: suddenly louder)
        if (prev_db && db - *prev_db >= threshold_db) transients.push_back(static_cast<double>(pos) / rate);
        prev_db = db;
    }
    return transients;
}

double snap_to_zero_crossing(std::span<const int32_t> pcm, int64_t sample_rate, double target_s,
                             double search_radius_ms) {
    const double rate = static_cast<double>(sample_rate);
    const int64_t target_sample = whole_part(target_s * rate);
    const int64_t radius_samples = std::max<int64_t>(1, whole_part((search_radius_ms / 1000.0) * rate));

    const int64_t lo = std::max<int64_t>(0, target_sample - radius_samples);
    const int64_t hi = std::min<int64_t>(static_cast<int64_t>(pcm.size()) - 1, target_sample + radius_samples);
    if (hi <= lo) return target_s;

    // Where two neighbouring samples differ in sign (below 0, 0, above 0) the crossing lies between them, and
    // the cut there is the second of the two: the nearest such cut to the target, the earlier of two as near.
    // (The Python app gives the first of the two, which leaves that sample on the far side of the cut: a cut
    // at a silence's first sample was moved one sample back into the sound. Fixed here; the plan.)
    const auto sign = [&](int64_t at) {
        const int32_t v = pcm[static_cast<size_t>(at)];
        return v > 0 ? 1 : v < 0 ? -1 : 0;
    };
    std::optional<int64_t> nearest;
    for (int64_t at = lo; at < hi; ++at) {
        if (sign(at) == sign(at + 1)) continue;
        const int64_t cut = at + 1;
        if (!nearest || std::llabs(cut - target_sample) < std::llabs(*nearest - target_sample)) nearest = cut;
    }
    return nearest ? static_cast<double>(*nearest) / rate : target_s;
}

std::vector<std::string> keyframe_probe_command(const std::string &ffprobe, const std::string &video) {
    return {ffprobe, "-v",   "error", "-select_streams", "v:0", "-show_entries", "packet=pts_time,flags",
            "-of",   "json", video};
}

std::vector<double> keyframe_times_of(std::string_view ffprobe_json) {
    using nlohmann::json;
    // (_snap_to_video_frame: anything that goes wrong gives no keyframes at all)
    if (ffprobe_json.empty()) return {};
    const json data = json::parse(ffprobe_json, nullptr, false);
    if (!data.is_object()) return {};
    const auto packets = data.find("packets");
    if (packets == data.end()) return {};
    if (!packets->is_array()) return {};
    std::vector<double> keyframes;
    for (const json &packet : *packets) {
        if (!packet.is_object()) return {};
        // `"K" in p.get("flags", "")`: of a text, whether it has the letter; of a list or an object, whether
        // it has that entry; of anything else Python raises
        bool key = false;
        if (const auto flags = packet.find("flags"); flags != packet.end()) {
            if (flags->is_string())
                key = flags->get<std::string>().find('K') != std::string::npos;
            else if (flags->is_array())
                key = std::find(flags->begin(), flags->end(), json("K")) != flags->end();
            else if (flags->is_object())
                key = flags->contains("K");
            else
                return {};
        }
        if (!key) continue;
        const auto pts = packet.find("pts_time");
        if (pts == packet.end()) continue;
        const std::optional<double> value = python_float(*pts);
        if (!value) return {};
        keyframes.push_back(*value);
    }
    return keyframes;
}

std::optional<double> snap_to_video_frame(double boundary_ref_s, std::span<const double> keyframes,
                                          double max_offset_s) {
    if (keyframes.empty()) return std::nullopt;
    // min(..., key=abs(x - boundary)): the first of those nearest
    double nearest = keyframes.front();
    for (const double k : keyframes)
        if (std::fabs(k - boundary_ref_s) < std::fabs(nearest - boundary_ref_s)) nearest = k;
    if (std::fabs(nearest - boundary_ref_s) <= max_offset_s) return nearest;
    return std::nullopt;
}

TrackStreams audio_track_map(std::span<const media::MkvTrack> tracks) {
    TrackStreams result;
    int64_t i = 0;
    for (const media::MkvTrack &track : tracks) {
        if (track.type != "audio") continue;
        const std::string lang = py::lower(track.language.empty() ? "und" : track.language);
        std::string codec;
        for (const char c : track.codec.empty() ? std::string("audio") : track.codec)
            if (c != ' ' && c != '/') codec += c;
        std::string label = std::format("{}_{}", lang, codec);
        const auto has = [&](const std::string &name) {
            return std::find_if(result.begin(), result.end(), [&](const auto &e) { return e.first == name; });
        };
        if (has(label) != result.end()) label = std::format("{}_{}", label, i);
        // (a Python dict: a label that is there keeps its place and takes the new number)
        if (const auto there = has(label); there != result.end())
            there->second = i;
        else
            result.emplace_back(label, i);
        ++i;
    }
    return result;
}

std::vector<std::string> window_decode_command(const std::string &ffmpeg, const std::string &file, int64_t stream_index,
                                               double start_s, double duration_s, int64_t sample_rate) {
    // (Python's max(0.0, x): 0.0 unless x is above it)
    const double start = start_s > 0.0 ? start_s : 0.0;
    const double duration = duration_s > 0.001 ? duration_s : 0.001;
    return {ffmpeg,  "-v",
            "error", "-nostdin",
            "-ss",   py::repr_float(start),
            "-t",    py::repr_float(duration),
            "-i",    file,
            "-map",  std::format("0:a:{}", stream_index),
            "-ac",   "1",
            "-ar",   std::to_string(sample_rate),
            "-f",    "f32le",
            "pipe:1"};
}

double rms_db_float(std::span<const float> pcm) {
    if (pcm.empty()) return -120.0;
    std::vector<double> squares(pcm.size());
    for (size_t i = 0; i < pcm.size(); ++i) {
        const double x = static_cast<double>(pcm[i]);
        squares[i] = x * x;
    }
    const double rms = std::sqrt(np::mean(squares));
    return rms > 1e-12 ? 20.0 * cr::log10(rms) : -120.0;
}

std::vector<std::pair<std::string, double>> measure_multitrack_rms_at(const TrackStreams &tracks, double splice_t,
                                                                      int64_t sample_rate, const DecodeWindow &decode,
                                                                      double window_ms) {
    const double half = window_ms / 1000.0 / 2.0;
    const double start = splice_t - half;
    std::vector<std::pair<std::string, double>> out;
    for (const auto &[label, stream_index] : tracks) {
        const auto chunk = decode(stream_index, start, window_ms / 1000.0, sample_rate);
        if (!chunk) continue; // (a track that does not decode is left out, the look goes on)
        out.emplace_back(label, rms_db_float(*chunk));
    }
    return out;
}

BestPosition find_best_multitrack_position(const TrackStreams &tracks, double zone_start_s, double zone_end_s,
                                           int64_t sample_rate, const DecodeWindow &decode, double step_ms,
                                           double window_ms) {
    if (zone_end_s <= zone_start_s) return {zone_start_s, -120.0, {}};
    const double rate = static_cast<double>(sample_rate);

    // the whole silence, and a little around it, of every track
    const double pad = std::max(window_ms, 50.0) / 1000.0;
    const double decode_start = std::max(0.0, zone_start_s - pad);
    const double decode_duration = (zone_end_s + pad) - decode_start;
    std::vector<std::pair<std::string, std::vector<float>>> track_pcm;
    for (const auto &[label, stream_index] : tracks)
        if (auto pcm = decode(stream_index, decode_start, decode_duration, sample_rate))
            track_pcm.emplace_back(label, std::move(*pcm));
    if (track_pcm.empty()) return {zone_start_s, -120.0, {}};

    const int64_t win = std::max<int64_t>(1, whole_part(window_ms / 1000.0 * rate));
    const int64_t step = std::max<int64_t>(1, whole_part(step_ms / 1000.0 * rate));

    BestPosition best{zone_start_s, 0.0, {}};
    double t = zone_start_s;
    while (t + window_ms / 1000.0 <= zone_end_s) {
        std::vector<std::pair<std::string, double>> per_track;
        double worst_db = -120.0;
        for (const auto &[label, pcm] : track_pcm) {
            const int64_t size = static_cast<int64_t>(pcm.size());
            const int64_t from = std::clamp<int64_t>(whole_part((t - decode_start) * rate), 0, size);
            const int64_t to = std::min<int64_t>(from + win, size);
            const double db = rms_db_float(
                std::span<const float>(pcm).subspan(static_cast<size_t>(from), static_cast<size_t>(to - from)));
            per_track.emplace_back(label, db);
            if (db > worst_db) worst_db = db;
        }
        if (worst_db < best.worst_db || best.per_track_db.empty()) {
            best.worst_db = worst_db;
            best.per_track_db = std::move(per_track);
            best.t_s = t;
        }
        t += static_cast<double>(step) / rate;
    }
    return best;
}

Result<std::vector<SplicePoint>> refine_boundaries(std::span<const TransitionZone> zones,
                                                   std::span<const int32_t> src2_pcm, int64_t src2_sr,
                                                   const RefineSettings &settings, const RefineInputs &inputs,
                                                   std::vector<std::string> &log) {
    // The video layer (scene cuts and black frames): only for a video the detection reads.
    const bool use_video = settings.stepping_scene_detection_enabled && inputs.has_video_path && inputs.video_usable &&
                           inputs.detect_scenes;
    if (settings.stepping_scene_detection_enabled && !use_video) {
        if (!inputs.has_video_path)
            log.push_back("  [Scene Detect] No Source 2 video path — skipping video layer");
        else
            log.push_back("  [Scene Detect] Source 2 is MPEG-2 or interlaced — skipping video layer (audio-only mode)");
    }

    std::vector<SplicePoint> splice_points;
    for (size_t i = 0; i < zones.size(); ++i) {
        const TransitionZone &zone = zones[i];
        log.push_back(std::format("  [Transition {}] {:+.0f}ms ({:+.0f}ms → {:+.0f}ms)", i + 1, zone.correction_ms,
                                  zone.delay_before_ms, zone.delay_after_ms));

        // the zone on the source's own time line, and the stretch looked through around it
        const double gap_start_src2 = ref_to_src2(zone.ref_start_s, zone.delay_before_ms);
        const double gap_end_src2 = ref_to_src2(zone.ref_end_s, zone.delay_before_ms);
        const double scan_pad = settings.stepping_silence_search_window_s;
        const double scan_start = std::max(0.0, gap_start_src2 - scan_pad);
        const double scan_end = gap_end_src2 + scan_pad;
        log.push_back(std::format("    Gap (ref): {:.1f}s - {:.1f}s", zone.ref_start_s, zone.ref_end_s));
        log.push_back(std::format("    Gap (src2): {:.1f}s - {:.1f}s", gap_start_src2, gap_end_src2));

        // ---- scene cuts and black frames of the stretch
        std::optional<SceneDetectResult> video_result;
        if (use_video) {
            video_result = inputs.detect_scenes(scan_start, scan_end, log);
            for (const BlackZone &bz : video_result->black_zones)
                log.push_back(
                    std::format("    [Video] BLACK: {:.3f}s - {:.3f}s ({:.0f}ms)", bz.start_s, bz.end_s, bz.dur_ms));
            std::vector<const SceneCut *> cuts_in_zone;
            for (const SceneCut &c : video_result->cuts)
                if (scan_start <= c.time_s && c.time_s <= scan_end) cuts_in_zone.push_back(&c);
            if (!cuts_in_zone.empty()) {
                // (the first five; the rest are counted)
                for (size_t k = 0; k < cuts_in_zone.size() && k < 5; ++k)
                    log.push_back(std::format("    [Video] {}: {:.3f}s (diff={:.3f}, mean={:.0f})",
                                              cuts_in_zone[k]->cut_type, cuts_in_zone[k]->time_s, cuts_in_zone[k]->diff,
                                              cuts_in_zone[k]->mean));
                if (cuts_in_zone.size() > 5)
                    log.push_back(std::format("    [Video] ... and {} more", cuts_in_zone.size() - 5));
            } else if (video_result->black_zones.empty()) {
                log.push_back("    [Video] No scene changes detected in zone");
            }
        }

        // ---- silence
        const double threshold_db = settings.stepping_silence_threshold_db;
        const double min_dur_ms = settings.stepping_silence_min_duration_ms;
        std::vector<SilenceZone> rms_zones =
            find_silence_zones_rms(src2_pcm, src2_sr, scan_start, scan_end, threshold_db, min_dur_ms);
        // Real silence is rare in a disc's lossy audio: a "silent" title
        // card sits at -45 to -55 dB. For a small correction (under 200 ms)
        // a cut through that is not heard, so the search is made once more
        // at -50 dB. A large correction still needs real silence.
        bool used_relaxed = false;
        if (rms_zones.empty() && std::fabs(zone.correction_ms) < 200.0) {
            const double relaxed_threshold = -50.0;
            log.push_back(
                std::format("    [Audio] No silence at {:+.0f}dB; retrying at {:+.0f}dB (small correction {:+.1f}ms)",
                            threshold_db, relaxed_threshold, zone.correction_ms));
            rms_zones = find_silence_zones_rms(src2_pcm, src2_sr, scan_start, scan_end, relaxed_threshold, min_dur_ms);
            used_relaxed = true;
        }
        if (!rms_zones.empty()) {
            for (const SilenceZone &z : rms_zones)
                log.push_back(std::format("    [Audio] Silence: {:.3f}s - {:.3f}s ({:.0f}ms, {:.0f}dB){}{}", z.start_s,
                                          z.end_s, z.duration_ms, z.avg_db,
                                          z.duration_ms >= std::fabs(zone.correction_ms) ? " ✓ FITS" : "",
                                          used_relaxed ? " (relaxed)" : ""));
        } else {
            log.push_back("    [Audio] No silence zones found");
        }

        // ---- where a scene cut and a silence meet: the first cut that lies in a silence or within half a
        // second of one; from the cut (or the silence's start) to the silence's end, or to the end of the
        // black the cut belongs to when that comes first
        std::optional<double> overlap_start, overlap_end;
        double overlap_dur = 0.0;
        if (video_result && !rms_zones.empty()) {
            for (const SceneCut &vc : video_result->cuts) {
                for (const SilenceZone &az : rms_zones) {
                    if (!(az.start_s - 0.5 <= vc.time_s && vc.time_s <= az.end_s + 0.5)) continue;
                    const double ol_s = std::max(vc.time_s, az.start_s);
                    double ol_e = az.end_s;
                    for (const BlackZone &bz : video_result->black_zones)
                        if (bz.start_s <= vc.time_s && vc.time_s <= bz.end_s + 0.5) ol_e = std::min(ol_e, bz.end_s);
                    if (ol_e > ol_s || std::fabs(ol_e - ol_s) < 0.05) {
                        overlap_start = ol_s;
                        overlap_end = ol_e;
                        overlap_dur = std::max(0.0, (ol_e - ol_s) * 1000);
                        break;
                    }
                }
                if (overlap_start) break;
            }
        }
        if (overlap_start)
            log.push_back(std::format("    [Overlap] Video + Audio: {:.3f}s - {:.3f}s ({:.0f}ms)", *overlap_start,
                                      *overlap_end, overlap_dur));
        else if (video_result && !rms_zones.empty())
            log.push_back("    [Overlap] ⚠ No direct overlap — using best audio silence");
        else if (!video_result && !rms_zones.empty())
            log.push_back("    [Overlap] Video skipped — using audio silence only");

        // ---- the place: the longest silence that takes the whole correction, else the longest
        std::optional<SilenceZone> best_zone;
        double zone_overflow_ms = 0.0;
        if (!rms_zones.empty()) {
            const SilenceZone *longest = nullptr, *longest_fitting = nullptr;
            for (const SilenceZone &z : rms_zones) {
                if (!longest || z.duration_ms > longest->duration_ms) longest = &z;
                if (z.duration_ms >= std::fabs(zone.correction_ms) &&
                    (!longest_fitting || z.duration_ms > longest_fitting->duration_ms))
                    longest_fitting = &z;
            }
            if (longest_fitting) {
                best_zone = *longest_fitting;
            } else {
                best_zone = *longest;
                zone_overflow_ms = std::fabs(zone.correction_ms) - best_zone->duration_ms;
            }
        }

        double splice_src2 = 0;
        if (best_zone) {
            // Where a scene cut meets the silence is where one release
            // really differs from the other: the cut goes there when that
            // place is inside the silence chosen, else at the silence's
            // start (which can be hundreds of ms before the change).
            const bool at_overlap =
                overlap_start && best_zone->start_s <= *overlap_start && *overlap_start <= best_zone->end_s;
            splice_src2 = at_overlap ? *overlap_start : best_zone->start_s;
            log.push_back(std::format("    [Edit] Position: {:.3f}s src2 | {} {:.1f}ms ({})", splice_src2,
                                      zone.correction_ms > 0 ? "INSERT" : "TRIM", std::fabs(zone.correction_ms),
                                      at_overlap ? "at video+audio overlap" : "at silence zone start"));
            log.push_back(std::format("    [Edit] In silence: {:.3f}s - {:.3f}s ({:.0f}ms)", best_zone->start_s,
                                      best_zone->end_s, best_zone->duration_ms));
            if (zone_overflow_ms > 0)
                log.push_back(std::format("    [⚠ QUALITY] Silence zone too small for correction — {:.0f}ms silence vs "
                                          "{:.0f}ms correction (overflow {:.0f}ms into audio content)",
                                          best_zone->duration_ms, std::fabs(zone.correction_ms), zone_overflow_ms));
        } else {
            const double ref_mid = (zone.ref_start_s + zone.ref_end_s) / 2.0;
            splice_src2 = ref_to_src2(ref_mid, zone.delay_before_ms);
            log.push_back(std::format("    [Edit] ⚠ No silence — fallback midpoint: {:.3f}s src2", splice_src2));
        }

        // ---- is anyone speaking there, on any of the source's audio tracks (said and kept; the cut stays)
        std::vector<TrackValidation> track_vals;
        if (settings.stepping_silero_vad_enabled && inputs.speech_window && inputs.speech_probabilities &&
            !inputs.track_streams.empty()) {
            auto validated = validate_tracks(inputs.track_streams, splice_src2, settings.stepping_silero_vad_threshold,
                                             inputs.speech_window, inputs.speech_probabilities, log);
            if (!validated) return std::unexpected(validated.error());
            track_vals = std::move(*validated);
        } else {
            log.push_back("    [Tracks] Silero VAD not available — track validation skipped");
        }

        // ---- a sudden loud moment near the place
        bool near_transient = false;
        if (settings.stepping_transient_detection_enabled) {
            const std::vector<double> transient_times =
                detect_transients(src2_pcm, src2_sr, scan_start, scan_end, settings.stepping_transient_threshold);
            const double margin = 0.05;
            for (const double t : transient_times)
                near_transient = near_transient || std::fabs(t - splice_src2) < margin;
            if (near_transient)
                log.push_back(std::format("    [Transient] ⚠ Transient detected near edit ({:.3f}s)", splice_src2));
        }

        // ---- to the nearest zero crossing
        const double pre_zc = splice_src2;
        splice_src2 = snap_to_zero_crossing(src2_pcm, src2_sr, splice_src2);
        const double shift_ms = (splice_src2 - pre_zc) * 1000.0;
        const std::string zone_info = best_zone ? std::format("zone avg {:.0f}dB", best_zone->avg_db) : "no zone";
        if (std::fabs(shift_ms) > 0.005)
            log.push_back(std::format("    [Snap] Zero-crossing: {:.4f}s → {:.4f}s (shift {:+.3f}ms, {})", pre_zc,
                                      splice_src2, shift_ms, zone_info));
        else
            // (on a crossing already, as deep silence is, or none within reach)
            log.push_back(std::format("    [Snap] Zero-crossing: already aligned ({})", zone_info));

        SplicePoint point;

        // ---- to a keyframe of Source 1's video, when asked for and inside the silence
        if (settings.stepping_snap_to_video_frames && inputs.ref_video_packets) {
            const double splice_ref = src2_to_ref(splice_src2, zone.delay_before_ms);
            const std::vector<double> keyframes = keyframe_times_of(inputs.ref_video_packets());
            const std::optional<double> snapped_ref =
                snap_to_video_frame(splice_ref, keyframes, settings.stepping_video_snap_max_offset_s);
            if (snapped_ref && *snapped_ref != splice_ref) {
                const double snapped_src2 = ref_to_src2(*snapped_ref, zone.delay_before_ms);
                if (best_zone) {
                    if (best_zone->start_s <= snapped_src2 && snapped_src2 <= best_zone->end_s) {
                        splice_src2 = snapped_src2;
                        point.video_snapped = true;
                        point.video_snap_offset_s = *snapped_ref - splice_ref;
                        log.push_back(
                            std::format("    [Snap] Video keyframe: {:.3f}s → {:.3f}s", splice_ref, *snapped_ref));
                    } else {
                        log.push_back(std::format("    [Snap] Video keyframe rejected: {:.3f}s outside silence zone",
                                                  snapped_src2));
                    }
                }
            }
        }

        // ---- the other audio tracks at the very place (a warning; the cut is not moved)
        if (!inputs.track_streams.empty() && inputs.decode_window && best_zone) {
            const auto per_track_db =
                measure_multitrack_rms_at(inputs.track_streams, splice_src2, src2_sr, inputs.decode_window);
            if (!per_track_db.empty()) {
                // (the first of the loudest)
                const auto *loudest = &per_track_db.front();
                for (const auto &entry : per_track_db)
                    if (entry.second > loudest->second) loudest = &entry;
                if (loudest->second > -45.0) {
                    const BestPosition alt = find_best_multitrack_position(
                        inputs.track_streams, best_zone->start_s, best_zone->end_s, src2_sr, inputs.decode_window);
                    MultitrackResidual residual;
                    residual.loudest_track = loudest->first;
                    residual.loudest_db = loudest->second;
                    residual.per_track_db_at_splice = per_track_db;
                    residual.best_alternative_t_s = alt.t_s;
                    residual.best_alternative_worst_db = alt.worst_db;
                    residual.best_alternative_per_track_db = alt.per_track_db;
                    residual.shift_ms_would_be = (alt.t_s - splice_src2) * 1000.0;
                    residual.improvement_db_would_be = loudest->second - alt.worst_db;
                    log.push_back(std::format(
                        "    [Multi-track ⚠ RESIDUAL] {} at {:+.1f}dB at chosen sample {:.3f}s. Quietest alt in zone "
                        "@{:.3f}s (shift {:+.0f}ms, worst track {:+.1f}dB, improvement {:+.1f}dB). Splice NOT shifted.",
                        residual.loudest_track, residual.loudest_db, splice_src2, alt.t_s, residual.shift_ms_would_be,
                        alt.worst_db, residual.improvement_db_would_be));
                    point.multitrack_residual = std::move(residual);
                }
            }
        }

        point.ref_time_s = src2_to_ref(splice_src2, zone.delay_before_ms);
        point.src2_time_s = splice_src2;
        point.delay_before_ms = zone.delay_before_ms;
        point.delay_after_ms = zone.delay_after_ms;
        point.correction_ms = zone.correction_ms;
        point.silence_zone = best_zone;
        point.boundary.zone = best_zone;
        point.boundary.score = best_zone ? best_zone->duration_ms : 0.0;
        point.boundary.near_transient = near_transient;
        point.boundary.zone_overflow_ms = zone_overflow_ms;
        for (const TrackValidation &tv : track_vals)
            point.boundary.overlaps_speech = point.boundary.overlaps_speech || tv.is_speech;
        point.boundary.track_validations = std::move(track_vals);
        point.boundary.video_scene = std::move(video_result);
        point.boundary.overlap_start_s = overlap_start;
        point.boundary.overlap_end_s = overlap_end;
        point.boundary.overlap_dur_ms = overlap_dur;
        splice_points.push_back(std::move(point));
    }
    return splice_points;
}

std::vector<Cut> cuts_of(std::span<const SplicePoint> points) {
    std::vector<Cut> cuts;
    // (run.py hands a place's delay over twice: as the delay and as the delay with its fraction)
    for (const SplicePoint &p : points) cuts.push_back({p.src2_time_s, p.delay_after_ms, p.delay_after_ms});
    return cuts;
}

std::string cuts_text(std::span<const SplicePoint> points) {
    using json = nlohmann::ordered_json;
    json cuts = json::array();
    for (const SplicePoint &p : points) {
        json cut{{"src2_time_s", p.src2_time_s},
                 {"delay_after_ms", p.delay_after_ms},
                 {"ref_time_s", p.ref_time_s},
                 {"delay_before_ms", p.delay_before_ms},
                 {"correction_ms", p.correction_ms},
                 {"near_transient", p.boundary.near_transient},
                 {"zone_overflow_ms", p.boundary.zone_overflow_ms}};
        if (p.silence_zone)
            cut["silence"] = {{"start_s", p.silence_zone->start_s},
                              {"end_s", p.silence_zone->end_s},
                              {"duration_ms", p.silence_zone->duration_ms},
                              {"avg_db", p.silence_zone->avg_db}};
        else
            cut["silence"] = nullptr;
        if (p.frame_refinement) {
            const FrameRefinementResult &r = *p.frame_refinement;
            const auto whole = [](const std::optional<int64_t> &v) { return v ? json(*v) : json(nullptr); };
            cut["frame_refinement"] = {
                {"mode", r.mode},
                {"reason", r.reason},
                {"before_anchor_offset_frames", whole(r.before_anchor_offset_frames)},
                {"after_anchor_offset_frames", whole(r.after_anchor_offset_frames)},
                {"before_anchor_score", r.before_anchor_score},
                {"after_anchor_score", r.after_anchor_score},
                {"audio_expected_jump_frames", whole(r.audio_expected_jump_frames)},
                {"measured_jump_frames", whole(r.measured_jump_frames)},
                {"jump_confirmed", r.jump_confirmed},
                {"last_before_frame", whole(r.last_before_frame)},
                {"first_after_frame", whole(r.first_after_frame)},
                {"audio_src2_time_s", r.audio_src2_time_s},
                {"video_src2_time_s", r.video_src2_time_s ? json(*r.video_src2_time_s) : json(nullptr)},
                {"frame_drift_ms", r.frame_drift_ms},
                {"target_fps", r.target_fps ? json(*r.target_fps) : json(nullptr)}};
        }
        cuts.push_back(std::move(cut));
    }
    return json{{"cuts", cuts}}.dump(2) + "\n";
}

Result<std::vector<SplicePoint>> parse_splice_points(std::string_view text) {
    using nlohmann::json;
    try {
        const json raw = json::parse(text);
        std::vector<SplicePoint> points;
        for (const json &given : raw.at("cuts")) {
            SplicePoint p;
            p.src2_time_s = given.at("src2_time_s").get<double>();
            p.delay_after_ms = given.at("delay_after_ms").get<double>();
            p.delay_before_ms = given.value("delay_before_ms", 0.0);
            p.correction_ms = given.value("correction_ms", p.delay_after_ms - p.delay_before_ms);
            p.ref_time_s = given.value("ref_time_s", src2_to_ref(p.src2_time_s, p.delay_before_ms));
            if (given.contains("silence") && !given["silence"].is_null()) {
                const json &zone = given["silence"];
                SilenceZone silence;
                silence.start_s = zone.at("start_s").get<double>();
                silence.end_s = zone.at("end_s").get<double>();
                silence.center_s = (silence.start_s + silence.end_s) / 2.0;
                silence.duration_ms = zone.value("duration_ms", (silence.end_s - silence.start_s) * 1000.0);
                silence.avg_db = zone.value("avg_db", 0.0);
                p.silence_zone = silence;
                p.boundary.zone = silence;
                p.boundary.score = silence.duration_ms;
            }
            p.boundary.near_transient = given.value("near_transient", false);
            p.boundary.zone_overflow_ms = given.value("zone_overflow_ms", 0.0);
            points.push_back(std::move(p));
        }
        return points;
    } catch (const json::exception &problem) {
        return fail(Msg::SteppingRequestInvalid, std::format("the cuts cannot be read: {}", problem.what()));
    }
}

} // namespace vsg::stepping
