#include "base/settings.h"

#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

#include <tomlc17.h>

#include "base/log.h"
#include "base/pytext.h"

namespace vsg {

namespace {

// The settings the program has. Order here is the order in the file.
// (Laid out by hand, a setting's facts on one line and its help below: the
// formatter would put every fact on a line of its own.)
// clang-format off
const std::vector<SettingDef> &table() {
    static const std::vector<SettingDef> defs = {
        {"log", "level", SettingKind::Choice, "info", 0, 0, {"info", "detail"},
         "Lines shown on the terminal and in the GUI's log: info, or detail for every line.\n"
         "The debug log of a job always holds every line.",
         false},
        {"log", "compact", SettingKind::Bool, "true", 0, 0, {},
         "Keep a tool's output out of the log: only its progress (thinned out, see progress_step)\n"
         "and, when it fails, its last lines. Off: every line a tool prints is logged.",
         false},
        {"log", "autoscroll", SettingKind::Bool, "true", 0, 0, {},
         "The window's log follows its newest line. Off: it stays where it was scrolled to.", false},
        {"log", "show_options_pretty", SettingKind::Bool, "false", 0, 0, {},
         "Write a merge's mkvmerge options into the log, one to a line.", false},
        {"log", "show_options_json", SettingKind::Bool, "false", 0, 0, {},
         "Write a merge's mkvmerge options into the log as the JSON file mkvmerge is given.", false},
        {"log", "tail_lines", SettingKind::Int, "0", 0, 100000, {},
         "In compact mode, also log this many of a tool's last lines when it succeeds. 0: none.", false},
        {"log", "archive_logs", SettingKind::Bool, "true", 0, 0, {},
         "When a batch (a folder's jobs) has been merged, put its jobs' logs into one zip file in the batch's\n"
         "folder (<the folder's name>.zip) and remove the single log files.",
         false},
        {"log", "error_tail", SettingKind::Int, "20", 0, 100000, {},
         "In compact mode, log this many of a tool's last lines when it fails.", false},
        {"log", "progress_step", SettingKind::Int, "20", 1, 100, {},
         "In compact mode, log a tool's progress every this many percent.", false},
        {"paths", "output_folder", SettingKind::Text, "", 0, 0, {},
         "The folder jobs write their files to. Empty: sync_output next to the programs.", false},
        {"paths", "temp_root", SettingKind::Text, "", 0, 0, {},
         "The folder for work files: a job's extracted tracks, the layouts of the jobs in the queue.\n"
         "Empty: temp_work next to the programs.",
         false},
        {"tools", "mkvmerge", SettingKind::Text, "", 0, 0, {},
         "Path of the mkvmerge program. Empty: the one found on PATH.", false},
        {"tools", "mkvextract", SettingKind::Text, "", 0, 0, {},
         "Path of the mkvextract program. Empty: the one found on PATH.", false},
        {"tools", "mkvpropedit", SettingKind::Text, "", 0, 0, {},
         "Path of the mkvpropedit program. Empty: the one found on PATH.", false},
        {"tools", "ffmpeg", SettingKind::Text, "", 0, 0, {},
         "Path of the ffmpeg program. Empty: ours, next to the app; failing that, the one found on PATH.", false},
        {"tools", "ffprobe", SettingKind::Text, "", 0, 0, {},
         "Path of the ffprobe program. Empty: ours, next to the app; failing that, the one found on PATH.", false},
        {"tools", "mediainfo", SettingKind::Text, "", 0, 0, {},
         "Path of the mediainfo program. Empty: the one found on PATH. Without it, whether an MPEG-2 video\n"
         "(a DVD) is interlaced or soft-telecined is judged from ffprobe alone, which is less sure.",
         false},
        {"mux", "apply_dialog_norm_gain", SettingKind::Bool, "false", 0, 0, {},
         "Have mkvmerge remove the dialog normalization gain of AC-3 and E-AC-3 tracks\n"
         "(not applied to a track the app already handled, or to E-AC-3 Atmos).",
         false},
        {"mux", "trim_audio_to_video_duration", SettingKind::Bool, "false", 0, 0, {},
         "Cut audio that runs past the end of Source 1's video: a track made FLAC to the sample, a track kept in\n"
         "its codec after the last unit that starts before the video's end. Source 1's own audio is never trimmed.",
         false},
        {"mux", "disable_track_statistics_tags", SettingKind::Bool, "false", 0, 0, {},
         "Do not let mkvmerge write track statistics tags.", false},
        {"mux", "disable_header_compression", SettingKind::Bool, "true", 0, 0, {},
         "Turn off mkvmerge's header compression for every track (players handle it badly).", false},
        {"mux", "verify_passthrough_frames", SettingKind::Bool, "false", 0, 0, {},
         "In the final audit, take every audio track the app cut in its own codec out of the output again and\n"
         "check it frame by frame against the file the app wrote (reads the whole output once more). Off: only\n"
         "each cut track's first frame is checked, from the output's track list.",
         false},
        {"chapters", "rename_chapters", SettingKind::Bool, "false", 0, 0, {},
         "Name the output's chapters \"Chapter 01\", \"Chapter 02\", ... (each keeps its first name's language).", false},
        {"chapters", "snap_chapters", SettingKind::Bool, "false", 0, 0, {},
         "Move every chapter onto a keyframe of Source 1's video.", false},
        {"chapters", "snap_mode", SettingKind::Choice, "previous", 0, 0, {"previous", "nearest"},
         "Which keyframe a chapter is moved onto: the one before it, or the nearest.", false},
        {"chapters", "snap_threshold_ms", SettingKind::Int, "250", 0, 100000, {},
         "A chapter whose keyframe is further away than this (ms) is left where it is.", false},
        {"chapters", "snap_starts_only", SettingKind::Bool, "true", 0, 0, {},
         "Snap only the chapters' starts (their ends are set to the next start afterwards).", false},
        {"subtitle", "sync_mode", SettingKind::Choice, "time-based", 0, 0, {"time-based", "video-verified"},
         "How subtitle tracks of another source are moved. time-based: by the delay measured on the audio.\n"
         "video-verified: by the delay measured on the pictures (the source's frames matched against Source 1's),\n"
         "put into the lines, a line on a frame staying on its frame; the audio's delay where the pictures\n"
         "cannot be matched (MPEG-2 or interlaced video).",
         false},
        {"subtitle", "rounding", SettingKind::Choice, "floor", 0, 0, {"floor", "round", "ceil"},
         "How a subtitle time is rounded when a text track is written (ASS holds hundredths of a second):\n"
         "floor: down; round: to the nearest; ceil: up.",
         false},
        {"subtitle", "clamp_to_video_end", SettingKind::Bool, "false", 0, 0, {},
         "Cut subtitle lines that outlast Source 1's video: a line that ends after it ends at the video's end,\n"
         "a line that starts after it is dropped. Comments are left alone.",
         false},
        {"subtitle", "bitmap_frame_alignment_audit", SettingKind::Bool, "true", 0, 0, {},
         "When an image subtitle track (PGS, VobSub) is moved and Source 1 has a frame grid, record where every\n"
         "start and end lands on Source 1's frames. The move itself keeps them on their frames either way.",
         false},
        {"subtitle", "time_based_use_raw_values", SettingKind::Bool, "false", 0, 0, {},
         "Put a text track's delay into its lines (the unrounded delay) instead of leaving it to mkvmerge.", false},
        {"subtitle", "bitmap_timing_debug_report", SettingKind::Bool, "false", 0, 0, {},
         "Write a report of every image subtitle track the app moved (each start and end, the frame it was meant\n"
         "for and the frame it is on) into the job's debug folder (<the job's folder>/debug/bitmap_timing).",
         false},
        {"analysis", "correlation_method", SettingKind::Choice, "Phase Correlation (GCC-PHAT)", 0, 0,
         {"Standard Correlation (SCC)", "Phase Correlation (GCC-PHAT)", "Onset Detection", "GCC-SCOT", "Whitened Cross-Correlation",
          "Spectrogram Correlation", "VideoDiff"},
         "How the delay between two audio tracks is measured, window by window. VideoDiff: a job's analysis\n"
         "measures the delay from the two videos' pictures instead of their audio.",
         false},
        {"analysis", "lang_source1", SettingKind::Text, "", 0, 0, {},
         "The language (eng, jpn) of the audio track of Source 1 that is analysed. Empty: its first audio track.", false},
        {"analysis", "lang_others", SettingKind::Text, "", 0, 0, {},
         "The language of the audio track of every other source that is analysed. Empty: its first audio track.", false},
        {"analysis", "sync_mode", SettingKind::Choice, "positive_only", 0, 0, {"positive_only", "allow_negative"},
         "positive_only: every track is moved so that none has a negative delay (not when only subtitles come\n"
         "from the other sources). allow_negative: the other sources may have negative delays; Source 1 stays at 0.",
         false},
        {"analysis", "drift_correction_enabled", SettingKind::Bool, "false", 0, 0, {},
         "PAL and linear drift correction. Disconnected: a drift is found and said in the log, and the audio keeps\n"
         "its one delay whatever this is set to (the log line names the switch's state).",
         false},
        {"analysis", "stepping_enabled", SettingKind::Bool, "false", 0, 0, {},
         "Stepping correction: a source whose delay against Source 1 changes at a few places has its audio put right\n"
         "(a cut or silence at each place, in one checked FLAC encode; the original is kept beside it), and its\n"
         "subtitles moved part by part. Its delay is then its first part's.",
         false},
        {"analysis", "audio_peak_fit", SettingKind::Bool, "false", 0, 0, {},
         "Standard Correlation only: place the peak between two samples (a parabola through it and its neighbours).", false},
        {"analysis", "multi_correlation_enabled", SettingKind::Bool, "false", 0, 0, {},
         "Run every method switched on below and log how they compare. The delay is taken from the first of them.", false},
        {"analysis", "multi_corr_scc", SettingKind::Bool, "true", 0, 0, {}, "Several methods: Standard Correlation (SCC).", false},
        {"analysis", "multi_corr_gcc_phat", SettingKind::Bool, "true", 0, 0, {}, "Several methods: Phase Correlation (GCC-PHAT).",
         false},
        {"analysis", "multi_corr_onset", SettingKind::Bool, "false", 0, 0, {}, "Several methods: Onset Detection.", false},
        {"analysis", "multi_corr_gcc_scot", SettingKind::Bool, "false", 0, 0, {}, "Several methods: GCC-SCOT.", false},
        {"analysis", "multi_corr_gcc_whiten", SettingKind::Bool, "false", 0, 0, {}, "Several methods: Whitened Cross-Correlation.",
         false},
        {"analysis", "multi_corr_spectrogram", SettingKind::Bool, "false", 0, 0, {}, "Several methods: Spectrogram Correlation.",
         false},
        {"analysis", "dense_window_s", SettingKind::Number, "10.0", 0, 0, {},
         "Length in seconds of each stretch of audio that is correlated.", false, 2.0, 60.0},
        {"analysis", "dense_hop_s", SettingKind::Number, "2.0", 0, 0, {}, "Seconds from one window's start to the next one's.",
         false, 0.5, 30.0},
        {"analysis", "dense_silence_threshold_db", SettingKind::Number, "-60.0", 0, 0, {},
         "A window in which either track is quieter than this (dB) is skipped as silence.", false, -120.0, 0.0},
        {"analysis", "min_match_pct", SettingKind::Number, "10.0", 0, 0, {},
         "A window counts when its match confidence is at least this (0 to 100).", false, 0.1, 100.0},
        {"analysis", "scan_start_percentage", SettingKind::Number, "0.0", 0, 0, {},
         "Where in the file the windows start, in percent of its length.", false, 0.0, 99.0},
        {"analysis", "scan_end_percentage", SettingKind::Number, "100.0", 0, 0, {},
         "Where in the file the windows end, in percent of its length.", false, 1.0, 100.0},
        {"analysis", "dense_outlier_threshold_ms", SettingKind::Number, "50.0", 0, 0, {},
         "The run's summary counts a window as an outlier when its delay is further than this (ms) from the median.", false,
         5.0, 500.0},
        {"analysis", "detection_dbscan_epsilon_ms", SettingKind::Number, "20.0", 0, 0, {},
         "Delays at most this far apart (ms) belong to one group, when a run's delays are sorted into groups\n"
         "(steps in the audio show as several groups).",
         false, 5.0, 100.0},
        {"analysis", "detection_dbscan_min_samples_pct", SettingKind::Number, "1.5", 0, 0, {},
         "A group needs at least this percent of the windows (and never fewer than 2).", false, 0.5, 10.0},
        {"analysis", "drift_detection_r2_threshold", SettingKind::Number, "0.9", 0, 0, {},
         "A steady drift is reported when the delays fit a straight line at least this well (R squared), lossy audio.", false, 0.5,
         1.0},
        {"analysis", "drift_detection_r2_threshold_lossless", SettingKind::Number, "0.95", 0, 0, {},
         "The same for lossless audio (PCM, FLAC, TrueHD).", false, 0.5, 1.0},
        {"analysis", "drift_detection_slope_threshold_lossy", SettingKind::Number, "0.7", 0, 0, {},
         "... and the delay changes by more than this many ms per second, lossy audio.", false, 0.1, 5.0},
        {"analysis", "drift_detection_slope_threshold_lossless", SettingKind::Number, "0.2", 0, 0, {},
         "The same for lossless audio.", false, 0.1, 5.0},
        {"analysis", "stepping_correction_mode", SettingKind::Choice, "full", 0, 0, {"full", "filtered", "strict", "disabled"},
         "When a run's delays fall into several groups (a stepped track): full and strict accept it only when every group\n"
         "passes the quality checks; filtered uses the groups that pass; disabled treats the track as having one delay.",
         false},
        {"analysis", "stepping_quality_mode", SettingKind::Choice, "normal", 0, 0, {"strict", "normal", "lenient", "custom"},
         "How much a group must hold to count: strict (10 % of the windows, 30 s, 90 % match), normal (5 %, 20 s, 85 %),\n"
         "lenient (3 %, 10 s, 75 %), or custom (the four settings below).",
         false},
        {"analysis", "stepping_min_cluster_percentage", SettingKind::Number, "5.0", 0, 0, {},
         "Custom quality: the least share of the windows a group must have, in percent.", false, 1.0, 50.0},
        {"analysis", "stepping_min_cluster_duration_s", SettingKind::Number, "20.0", 0, 0, {},
         "Custom quality: the least length of a group, in seconds.", false, 0.0, 120.0},
        {"analysis", "stepping_min_match_quality_pct", SettingKind::Number, "85.0", 0, 0, {},
         "Custom quality: the least mean match confidence of a group.", false, 50.0, 100.0},
        {"analysis", "stepping_min_total_clusters", SettingKind::Int, "2", 1, 10, {},
         "Custom quality: the fewest groups that make a stepped track.", false},
        {"analysis", "stepping_filtered_fallback", SettingKind::Choice, "nearest", 0, 0,
         {"nearest", "interpolate", "uniform", "skip", "reject"},
         "Filtered mode: what the stretches of groups that failed get; reject refuses stepping when any group failed.", false},
        {"analysis", "stepping_diagnostics_verbose", SettingKind::Bool, "true", 0, 0, {},
         "Log what each group of a stepped track is made of.", false},
        {"analysis", "stepping_scene_detection_enabled", SettingKind::Bool, "true", 0, 0, {},
         "Stepping correction: look for scene cuts and black frames in the source's video (H.264, HEVC, AV1, VP9,\n"
         "progressive) and put a cut where one meets a silence.",
         false},
        {"analysis", "stepping_silero_vad_enabled", SettingKind::Bool, "true", 0, 0, {},
         "Stepping correction: ask the speech model whether anyone speaks at a cut, on every audio track of the source.\n"
         "The model is fetched with: vsg models fetch speech.",
         false},
        {"analysis", "stepping_noise_recovery_enabled", SettingKind::Bool, "true", 0, 0, {},
         "Stepping correction: give a small group of windows that fits none of the groups back as a part of its own\n"
         "when it starts at one of the source's chapter marks.",
         false},
        {"analysis", "stepping_silence_search_window_s", SettingKind::Number, "5.0", 0, 0, {},
         "Stepping correction: how far around the place the delay changes a silence is looked for, in seconds.", false, 0.5,
         15.0},
        {"analysis", "stepping_silence_threshold_db", SettingKind::Number, "-70.0", 0, 0, {},
         "Stepping correction: audio below this level (dB) counts as silence.", false, -120.0, -20.0},
        {"analysis", "stepping_silence_min_duration_ms", SettingKind::Number, "30.0", 0, 0, {},
         "Stepping correction: the shortest silence a cut is put into, in ms.", false, 10.0, 1000.0},
        {"analysis", "stepping_transient_detection_enabled", SettingKind::Bool, "true", 0, 0, {},
         "Stepping correction: keep a cut away from a sudden loud moment.", false},
        {"analysis", "stepping_transient_threshold", SettingKind::Number, "8.0", 0, 0, {},
         "Stepping correction: a rise of this many dB from one short stretch to the next is a sudden loud moment.", false, 3.0,
         20.0},
        {"analysis", "stepping_snap_to_video_frames", SettingKind::Bool, "false", 0, 0, {},
         "Stepping correction: move a cut to a keyframe of Source 1's video when one is near and still in the silence.",
         false},
        {"analysis", "stepping_video_snap_max_offset_s", SettingKind::Number, "2.0", 0, 0, {},
         "Stepping correction: the furthest a cut is moved to a keyframe, in seconds.", false, 0.1, 10.0},
        {"analysis", "stepping_frame_refinement_enabled", SettingKind::Bool, "true", 0, 0, {},
         "Stepping correction: when both videos are progressive, not MPEG-2 and of one frame rate, find the exact frame\n"
         "at which the source's pictures change over and put the cut there, if the audio's silence allows it.",
         false},
        {"analysis", "stepping_qa_threshold", SettingKind::Number, "85.0", 0, 0, {},
         "Stepping correction's last check: a window of the corrected audio counts when it matches Source 1 by at\n"
         "least this many percent.",
         false, 50.0, 99.0},
        {"analysis", "stepping_qa_min_accepted_pct", SettingKind::Number, "90.0", 0, 0, {},
         "Stepping correction's last check: at least this share of the windows must count, or the source is not\n"
         "corrected.",
         false, 50.0, 100.0},
        {"analysis", "stepping_corrected_track_label", SettingKind::Text, "", 0, 0, {},
         "Put after a corrected track's name in brackets (or used as its name when it has none). Empty: the name stays.",
         false},
        {"analysis", "stepping_preserved_track_label", SettingKind::Text, "", 0, 0, {},
         "The same for the original track kept beside a corrected one.", false},
        {"analysis", "stepping_adjust_subtitles", SettingKind::Bool, "false", 0, 0, {},
         "Move a stepped source's text subtitles part by part, as its audio was put right. Off unless set on: the\n"
         "move is the Python app's as it is and is not right (the source's own delay is lost; image subtitles are\n"
         "not moved at all).",
         false},
        {"analysis", "stepping_adjust_subtitles_no_audio", SettingKind::Bool, "false", 0, 0, {},
         "Do so too when none of the source's audio is in the output (the places are then found for the subtitles\n"
         "alone). Off unless set on, for the same reason.",
         false},
        {"analysis", "stepping_boundary_mode", SettingKind::Choice, "start", 0, 0, {"start", "majority", "midpoint"},
         "A subtitle line across a place where the delay changes takes the delay of: the part its start is in, the part\n"
         "most of it is in, or the part its middle is in.",
         false},
        {"analysis", "sync_stability_enabled", SettingKind::Bool, "true", 0, 0, {},
         "Check how steady a run's delays are and report it.", false},
        {"analysis", "sync_stability_variance_threshold", SettingKind::Number, "1.0", 0, 0, {},
         "Report when the lowest and the highest delay are further apart than this (ms). 0: any difference at all.", false, 0.0,
         10.0},
        {"analysis", "sync_stability_min_windows", SettingKind::Int, "3", 2, 30, {},
         "The check needs at least this many matched windows.", false},
        {"analysis", "sync_stability_outlier_mode", SettingKind::Choice, "threshold", 0, 0, {"threshold", "any"},
         "Which windows are named as standing out: those further from the mean than the threshold below, or any that\n"
         "differs from the first.",
         false},
        {"analysis", "sync_stability_outlier_threshold", SettingKind::Number, "1.0", 0, 0, {},
         "How far from the mean (ms) a window must be to be named.", false, 0.001, 100.0},
        {"analysis", "videodiff_sample_fps", SettingKind::Number, "0.0", 0, 0, {},
         "VideoDiff: how many frames of each video are looked at per second. 0: every frame.", false, 0.0, 120.0},
        {"analysis", "videodiff_match_threshold", SettingKind::Int, "5", 0, 64, {},
         "VideoDiff: two frames are taken as the same picture when their 64-bit fingerprints differ in at most this many bits.",
         false},
        {"analysis", "videodiff_min_matches", SettingKind::Int, "50", 1, 1000000, {},
         "VideoDiff: with fewer matched frames than this no delay is given.", false},
        {"analysis", "videodiff_inlier_threshold_ms", SettingKind::Number, "100.0", 0, 0, {},
         "VideoDiff: a matched pair of frames counts for a delay when it is at most this far (ms) from it.", false, 1.0, 10000.0},
        {"analysis", "filtering_method", SettingKind::Choice, "Dialogue Band-Pass Filter", 0, 0,
         {"None", "Low-Pass Filter", "Dialogue Band-Pass Filter"}, "The filter put on both tracks before they are correlated.",
         false},
        {"analysis", "filter_bandpass_lowcut_hz", SettingKind::Number, "300.0", 0, 0, {},
         "Dialogue band-pass: the lowest frequency kept (Hz).", false, 20.0, 10000.0},
        {"analysis", "filter_bandpass_highcut_hz", SettingKind::Number, "3400.0", 0, 0, {},
         "Dialogue band-pass: the highest frequency kept (Hz).", false, 100.0, 22000.0},
        {"analysis", "filter_bandpass_order", SettingKind::Int, "5", 1, 10, {}, "Dialogue band-pass: how steep the filter is.",
         false},
        {"analysis", "audio_bandlimit_hz", SettingKind::Int, "0", 0, 22000, {},
         "Low-pass filter: the highest frequency kept (Hz). 0: no filtering.", false},
        {"analysis", "filter_lowpass_taps", SettingKind::Int, "101", 11, 501, {}, "Low-pass filter: its length in samples.", false},
        {"analysis", "use_soxr", SettingKind::Bool, "false", 0, 0, {},
         "Decode with the SoX resampler (needs an ffmpeg built with it).", false},
        {"analysis", "delay_selection_mode", SettingKind::Choice, "Mode (Most Common)", 0, 0,
         {"Mode (Most Common)", "Mode (Clustered)", "Mode (Early Cluster)", "First Stable", "Average"},
         "How one delay is chosen from the windows' delays.", false},
        {"analysis", "min_accepted_pct", SettingKind::Number, "5.0", 0, 0, {},
         "At least this percent of the windows must count (and never fewer than 10) for a delay to be chosen.", false, 0.0, 100.0},
        {"analysis", "first_stable_early_pct", SettingKind::Number, "15.0", 0, 0, {},
         "First Stable: the share of the file's start, in percent, the delay is looked for in.", false, 5.0, 75.0},
        {"analysis", "early_cluster_early_pct", SettingKind::Number, "15.0", 0, 0, {},
         "Mode (Early Cluster): the share of the file's start, in percent, a cluster must be present in.", false, 5.0, 75.0},
        {"analysis", "early_cluster_min_presence_pct", SettingKind::Number, "10.0", 0, 0, {},
         "Mode (Early Cluster): the share of those early windows, in percent, a cluster must hold.", false, 1.0, 50.0},
        {"analysis", "source_separation_mode", SettingKind::Choice, "none", 0, 0, {"none", "instrumental", "vocals"},
         "For a pair of tracks that asks for it: before they are correlated, keep only the music and effects of both\n"
         "(instrumental) or only the voices (vocals). For tracks whose mixes differ, a dub against the original.",
         false},
        {"analysis", "source_separation_model", SettingKind::Text, "htdemucs.yaml", 0, 0, {},
         "The separation model: a file's name in the model folder.", false},
        {"analysis", "source_separation_model_dir", SettingKind::Text, "", 0, 0, {},
         "The folder the separation models are in. Empty: .config/models/separation next to the programs.", false},
        {"analysis", "source_separation_timeout", SettingKind::Int, "900", 0, 7200, {},
         "The seconds separating one track may take for every five minutes of its audio (never more than two hours\n"
         "in all). 0: two hours.",
         false},
        {"analysis", "correlation_method_source_separated", SettingKind::Choice, "Phase Correlation (GCC-PHAT)", 0, 0,
         {"Standard Correlation (SCC)", "Phase Correlation (GCC-PHAT)", "Onset Detection", "GCC-SCOT", "Whitened Cross-Correlation",
          "Spectrogram Correlation"},
         "How the delay is measured for a pair that was separated.", false},
        {"analysis", "delay_selection_mode_source_separated", SettingKind::Choice, "Mode (Clustered)", 0, 0,
         {"Mode (Most Common)", "Mode (Clustered)", "Mode (Early Cluster)", "First Stable", "Average"},
         "How one delay is chosen for a pair that was separated.", false},
        {"video_verified", "backend", SettingKind::Choice, "sscd_mixup", 0, 0, {"sscd_mixup", "phash"},
         "Video-verified sync: how a frame is described when two videos' pictures are compared. Both are run on\n"
         "the same windows of frames, slid over the other video.\n\n"
         "sscd_mixup: a network made for finding copies of a picture (Meta's SSCD, 25 million weights). It\n"
         "needs its model (Tools, Models).\n"
         "phash: a hash of the picture's coarse shape, worked out on the GPU. No model; the sharpest peaks.\n\n"
         "The Python app's other backends (ISC, SSCD large, dHash, SSIM) are not in this app.",
         false},
        {"video_verified", "cross_check_backend", SettingKind::Choice, "none", 0, 0, {"none", "sscd_mixup", "phash"},
         "A second way of describing frames, run after the first as a check on it. The first one's answer stands\n"
         "either way; a disagreement is reported.",
         false},
        {"video_verified", "cross_check_tolerance_frames", SettingKind::Int, "0", 0, 100, {},
         "How many frames the two answers may be apart and still count as agreeing.", false},
        {"video_verified", "window_seconds", SettingKind::Int, "10", 0, 600, {},
         "The length of the stretch of the source video compared at each place.", false},
        {"video_verified", "slide_range_seconds", SettingKind::Int, "5", 0, 600, {},
         "How far either way the stretch is slid over the other video.", false},
        {"video_verified", "num_positions", SettingKind::Int, "9", 0, 1000, {},
         "How many places of the video are compared (spread over its middle 80 %).", false},
        {"video_verified", "batch_size", SettingKind::Int, "32", 1, 1024, {},
         "How many frames go through the GPU together.", false},
        {"video_verified", "hash_size", SettingKind::Int, "32", 4, 128, {},
         "phash: the hash is this many bits a side (32: 1,024 bits).", false},
        {"video_verified", "frame_audit", SettingKind::Bool, "false", 0, 0, {},
         "Write a report of every moved subtitle track's frame audit (each line's start and end, the frame it\n"
         "was on and the frame it lands on) into the job's debug folder (<the job's folder>/debug/frame_audit).",
         false},
        {"video_verified", "debug_report", SettingKind::Bool, "false", 0, 0, {},
         "Write a report of every place's scores for each match (in a job: into its debug folder,\n"
         "<the job's folder>/debug/sliding_verify).",
         false},
        {"video_verified", "model_dir", SettingKind::Text, "", 0, 0, {},
         "The folder the SSCD model is in. Empty: .config/models/sscd next to the programs.", false},
        {"ocr", "cleanup_enabled", SettingKind::Bool, "true", 0, 0, {},
         "OCR: put every line read from an image subtitle through the fix-ups (stray capitals dropped, the\n"
         "replacement rules, Subtitle Edit's fixes). Off: lines stay as read; unknown words are still listed.",
         false},
        {"ocr", "spell_checker", SettingKind::Bool, "true", 0, 0, {},
         "Ask the machine's spell checker (enchant, English) which words are known, and for suggestions in the\n"
         "report. Off: only the OCR folder's word lists are asked, and Subtitle Edit's word-by-word fixes are\n"
         "not made (they need a spell checker to judge their results).",
         false},
        {"ocr", "low_confidence_threshold", SettingKind::Number, "60.0", 0, 0, {},
         "A line read with less confidence than this counts as low: the confidence-gated rules apply to it.", false, 0.0, 100.0},
        {"ocr", "font_size_ratio", SettingKind::Number, "5.8", 0, 0, {},
         "The font size of the track made, in percent of the picture's height (PlayResY): the same\n"
         "size to the eye whatever the picture's size.\n\n"
         "At 5.80 %: 480p -> 28, 720p -> 42, 1080p -> 63.",
         false, 3.0, 10.0},
        {"ocr", "font_name", SettingKind::Text, "", 0, 0, {},
         "The font the track's styles name, and the file attached to the output for it. Its file in the\n"
         "fonts folder is measured to size positioned lines to their boxes on the disc (of a font the\n"
         "folder has in several versions: the newest). Empty: Arial, and nothing is measured or attached.\n"
         "A single style can still be given another font in the style editor.",
         false},
        {"ocr", "generate_report", SettingKind::Bool, "true", 0, 0, {},
         "Write a report of the OCR run (every event, the fixes, the unknown words) beside the logs.", false},
        {"ocr", "debug_output", SettingKind::Bool, "false", 0, 0, {},
         "Write the OCR debug folder: every subtitle's picture and text, the boxes and groups drawn on it,\n"
         "what the pixel check caught. The pixel check's counts are only kept with this on.",
         false},
        {"ocr", "pgs_save_object_crops", SettingKind::Bool, "false", 0, 0, {},
         "With the debug folder: a Blu-ray subtitle's objects as pictures of their own.", false},
        {"ocr", "pgs_keep_bot_colors", SettingKind::Bool, "false", 0, 0, {},
         "Blu-ray: bottom dialogue keeps the colour it has on the disc.", false},
        {"ocr", "pgs_keep_top_colors", SettingKind::Bool, "false", 0, 0, {},
         "Blu-ray: top dialogue keeps the colour it has on the disc.", false},
        {"ocr", "pgs_keep_pos_colors", SettingKind::Bool, "false", 0, 0, {},
         "Blu-ray: positioned lines (signs) keep the colour they have on the disc.", false},
        {"ocr", "model_dir", SettingKind::Text, "", 0, 0, {},
         "The folder the OCR model is in (model.safetensors, tokenizer.json).\n"
         "Empty: .config/models/ocr/PaddleOCR-VL-1.5-transformers next to the programs.",
         false},
        {"ocr", "config_dir", SettingKind::Text, "", 0, 0, {},
         "The OCR folder: replacement rules, word lists, Subtitle Edit's lists. Empty: .config/ocr next to the programs.", false},
        {"fonts", "directory", SettingKind::Text, "", 0, 0, {},
         "The fonts folder. Empty, or a folder that is not there: .config/fonts next to the programs.", false},
        {"fonts", "add_from_jobs", SettingKind::Bool, "true", 0, 0, {},
         "A job puts the fonts it takes out of its sources into the fonts folder: one the folder has not is\n"
         "copied to its family's folder, another version of one it has is kept beside it, one it has is left\n"
         "out. What the job attaches to its output is not changed by this.",
         false},
        {"gpu", "device", SettingKind::Int, "0", 0, 15, {},
         "The GPU the worker uses (it becomes HIP_VISIBLE_DEVICES unless that is already set).\n"
         "On a machine with a discrete card and an integrated one, 0 is the discrete card.",
         false},
        {"gpu", "memory_share", SettingKind::Number, "0.75", 0, 0, {},
         "The most of the card's memory the worker may take, as a share of it (0.75 of a 16 GB card is 12 GB).", false, 0.05, 1.0},
        {"gui", "window_width", SettingKind::Int, "1100", 400, 16000, {}, "The main window's width.", true},
        {"gui", "window_height", SettingKind::Int, "700", 300, 16000, {}, "The main window's height.", true},
    };
    return defs;
}
// clang-format on

std::string full_name(const SettingDef &d) {
    return std::string(d.group) + "." + std::string(d.key);
}

int find(std::string_view name) {
    const auto &defs = table();
    for (size_t i = 0; i < defs.size(); i++)
        if (full_name(defs[i]) == name) return static_cast<int>(i);
    return -1;
}

std::string_view kind_name(SettingKind kind) {
    switch (kind) {
    case SettingKind::Bool: return "true or false";
    case SettingKind::Int: return "a whole number";
    case SettingKind::Choice: return "one of the choices";
    case SettingKind::Text: return "text";
    case SettingKind::Number: return "a number";
    }
    return "";
}

// A number setting's text as a value; false when it is not a finite number.
bool to_number(std::string_view raw, double &out) {
    auto [end, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), out);
    return ec == std::errc() && end == raw.data() + raw.size() && std::isfinite(out);
}

// The value as the program keeps it, or why it is not valid.
Result<std::string> checked(const SettingDef &d, std::string_view raw) {
    switch (d.kind) {
    case SettingKind::Bool:
        if (raw == "true" || raw == "false") return std::string(raw);
        return fail(Msg::SettingBadValue, std::format("{}: '{}' is not true or false", full_name(d), raw));
    case SettingKind::Int: {
        int64_t v = 0;
        auto [end, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), v);
        if (ec != std::errc() || end != raw.data() + raw.size())
            return fail(Msg::SettingBadValue, std::format("{}: '{}' is not a whole number", full_name(d), raw));
        if (v < d.min || v > d.max)
            return fail(Msg::SettingBadValue, std::format("{}: {} is outside {} to {}", full_name(d), v, d.min, d.max));
        return std::to_string(v);
    }
    case SettingKind::Choice:
        for (std::string_view c : d.choices)
            if (c == raw) return std::string(raw);
        return fail(Msg::SettingBadValue, std::format("{}: '{}' is not one of its choices", full_name(d), raw));
    case SettingKind::Text: return std::string(raw);
    case SettingKind::Number: {
        double v = 0;
        if (!to_number(raw, v))
            return fail(Msg::SettingBadValue, std::format("{}: '{}' is not a number", full_name(d), raw));
        if (v < d.low || v > d.high)
            return fail(Msg::SettingBadValue, std::format("{}: {} is outside {} to {}", full_name(d), py::repr_float(v),
                                                          py::repr_float(d.low), py::repr_float(d.high)));
        // kept in one form, with a fraction ("10.0"): the shortest text that gives the same number back
        return py::repr_float(v);
    }
    }
    return std::string(raw);
}

std::string toml_string(std::string_view s) {
    std::string out = "\"";
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\t': out += "\\t"; break;
        case '\r': out += "\\r"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20)
                out += std::format("\\u{:04x}", static_cast<unsigned>(static_cast<unsigned char>(c)));
            else
                out += c;
        }
    }
    return out + "\"";
}

std::string toml_value(const SettingDef &d, const std::string &value) {
    return (d.kind == SettingKind::Bool || d.kind == SettingKind::Int || d.kind == SettingKind::Number)
               ? value
               : toml_string(value);
}

// A TOML value of the file as the text checked() takes; false when its type
// is not the setting's.
bool as_text(const SettingDef &d, const toml_datum_t &v, std::string &out) {
    switch (d.kind) {
    case SettingKind::Bool:
        if (v.type != TOML_BOOLEAN) return false;
        out = v.u.boolean ? "true" : "false";
        return true;
    case SettingKind::Int:
        if (v.type != TOML_INT64) return false;
        out = std::to_string(v.u.int64);
        return true;
    case SettingKind::Choice:
    case SettingKind::Text:
        if (v.type != TOML_STRING) return false;
        out.assign(v.u.str.ptr, static_cast<size_t>(v.u.str.len));
        return true;
    case SettingKind::Number: // a whole number is a number too
        if (v.type == TOML_INT64) {
            out = std::to_string(v.u.int64);
            return true;
        }
        if (v.type != TOML_FP64 || !std::isfinite(v.u.fp64)) return false;
        out = py::repr_float(v.u.fp64);
        return true;
    }
    return false;
}

Result<std::string> read_file(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return fail(Msg::SettingsFileUnreadable, std::format("cannot read {}: {}", path, std::strerror(errno)));
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

Result<void> write_text(const std::string &path, const std::string &text) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
    f.flush();
    if (!f) return fail(Msg::SettingsFileWriteFailed, std::format("cannot write {}: {}", path, std::strerror(errno)));
    return {};
}

} // namespace

Settings::Settings() {
    for (const SettingDef &d : table()) values_.emplace_back(d.def);
}

std::span<const SettingDef> Settings::defs() {
    return table();
}

std::string Settings::render() const {
    std::string out = "# vsg settings. This file is written by the program: it adds new settings at\n"
                      "# their default and removes settings it no longer has. A value you set is kept.\n"
                      "# The previous version of this file is kept beside it as .bak.\n";
    std::string_view group;
    const auto &defs = table();
    for (size_t i = 0; i < defs.size(); i++) {
        const SettingDef &d = defs[i];
        if (d.group != group) {
            group = d.group;
            out += std::format("\n[{}]\n", group);
        }
        out += '\n';
        size_t start = 0;
        while (start <= d.help.size()) {
            size_t end = d.help.find('\n', start);
            if (end == std::string_view::npos) end = d.help.size();
            out += std::format("# {}\n", d.help.substr(start, end - start));
            start = end + 1;
        }
        if (d.kind == SettingKind::Choice) {
            out += "# choices:";
            for (std::string_view c : d.choices) out += std::format(" {}", c);
            out += '\n';
        }
        if (d.kind == SettingKind::Int) out += std::format("# range: {} to {}\n", d.min, d.max);
        if (d.kind == SettingKind::Number)
            out += std::format("# range: {} to {}\n", py::repr_float(d.low), py::repr_float(d.high));
        out += std::format("# default: {}\n", toml_value(d, std::string(d.def)));
        out += std::format("{} = {}\n", d.key, toml_value(d, values_[i]));
    }
    return out;
}

Result<void> Settings::write_file() const {
    std::string text = render();
    auto old = read_file(path_);
    if (old && *old == text) return {};
    if (old) {
        // Keep the file being replaced: a value the program removed or
        // corrected is still there to look up.
        if (auto r = write_text(path_ + ".bak", *old); !r) return r;
    }
    std::string fresh = path_ + ".new";
    if (auto r = write_text(fresh, text); !r) return r;
    if (std::rename(fresh.c_str(), path_.c_str()) != 0)
        return fail(Msg::SettingsFileWriteFailed, std::format("cannot replace {}: {}", path_, std::strerror(errno)));
    log_msg(Msg::SettingsFileWritten, LogLevel::Detail, "Settings file written: {}", path_);
    return {};
}

Result<void> Settings::load(const std::string &path) {
    path_ = path;
    const auto &defs = table();
    for (size_t i = 0; i < defs.size(); i++) values_[i] = std::string(defs[i].def);

    std::ifstream probe(path);
    if (!probe) return write_file(); // first run: the file with every default

    toml_result_t parsed = toml_parse_file_ex(path.c_str());
    if (!parsed.ok) {
        std::string why = parsed.errmsg;
        toml_free(parsed);
        return fail(Msg::SettingsFileInvalid,
                    std::format("Settings file {} is not valid and was left as it is: {}", path, why));
    }

    std::vector<bool> seen(defs.size(), false);
    const toml_datum_t &top = parsed.toptab;
    for (int32_t g = 0; g < top.u.tab.size; g++) {
        std::string group(top.u.tab.key[g], static_cast<size_t>(top.u.tab.len[g]));
        const toml_datum_t &table_value = top.u.tab.value[g];
        if (table_value.type != TOML_TABLE) {
            log_msg(Msg::SettingRemoved, LogLevel::Warning, "Settings file: {} is no setting: removed", group);
            continue;
        }
        for (int32_t k = 0; k < table_value.u.tab.size; k++) {
            std::string name =
                group + "." + std::string(table_value.u.tab.key[k], static_cast<size_t>(table_value.u.tab.len[k]));
            int index = find(name);
            if (index < 0) {
                log_msg(Msg::SettingRemoved, LogLevel::Warning, "Settings file: {} is no setting: removed", name);
                continue;
            }
            size_t i = static_cast<size_t>(index);
            seen[i] = true;
            std::string raw;
            if (!as_text(defs[i], table_value.u.tab.value[k], raw)) {
                log_msg(Msg::SettingBadValue, LogLevel::Error, "Settings file: {} must be {}: the default ({}) is used",
                        name, kind_name(defs[i].kind), defs[i].def);
                continue;
            }
            auto value = checked(defs[i], raw);
            if (!value) {
                log_msg(Msg::SettingBadValue, LogLevel::Error, "Settings file: {}: the default ({}) is used",
                        value.error().text, defs[i].def);
                continue;
            }
            values_[i] = *value;
        }
    }
    toml_free(parsed);

    for (size_t i = 0; i < defs.size(); i++)
        if (!seen[i])
            log_msg(Msg::SettingAdded, LogLevel::Info, "Settings file: {} added at its default ({})",
                    full_name(defs[i]), defs[i].def);
    return write_file();
}

Result<void> Settings::set(std::string_view assignment) {
    size_t eq = assignment.find('=');
    if (eq == std::string_view::npos)
        return fail(Msg::SettingUnknown, std::format("'{}' is not group.key=value", assignment));
    std::string_view name = assignment.substr(0, eq);
    int index = find(name);
    if (index < 0) return fail(Msg::SettingUnknown, std::format("{} is no setting", name));
    size_t i = static_cast<size_t>(index);
    auto value = checked(table()[i], assignment.substr(eq + 1));
    if (!value) return std::unexpected(value.error());
    values_[i] = *value;
    return {};
}

Result<void> Settings::store(std::string_view name, std::string_view value) {
    if (auto r = set(std::string(name) + "=" + std::string(value)); !r) return r;
    return path_.empty() ? Result<void>{} : write_file();
}

namespace {
size_t must_find(std::string_view name, SettingKind kind) {
    int index = find(name);
    if (index < 0 || table()[static_cast<size_t>(index)].kind != kind) {
        std::fprintf(stderr, "settings: no %.*s of the kind asked for\n", static_cast<int>(name.size()), name.data());
        std::abort();
    }
    return static_cast<size_t>(index);
}
} // namespace

int64_t Settings::get_int(std::string_view name) const {
    return std::stoll(values_[must_find(name, SettingKind::Int)]);
}

double Settings::get_number(std::string_view name) const {
    double v = 0;
    to_number(values_[must_find(name, SettingKind::Number)], v);
    return v;
}

bool Settings::get_bool(std::string_view name) const {
    return values_[must_find(name, SettingKind::Bool)] == "true";
}

const std::string &Settings::get_text(std::string_view name) const {
    int index = find(name);
    if (index < 0) {
        std::fprintf(stderr, "settings: no %.*s\n", static_cast<int>(name.size()), name.data());
        std::abort();
    }
    return values_[static_cast<size_t>(index)];
}

} // namespace vsg
