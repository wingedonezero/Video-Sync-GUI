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
         "How much is shown on the terminal and in the window's log.\n"
         "\n"
         "- info: what each step does and how it ended.\n"
         "- detail: every line.\n"
         "\n"
         "A job's own debug log always holds every line, whatever is set here.",
         false},
        {"log", "compact", SettingKind::Bool, "true", 0, 0, {},
         "Keep the tools' own output (mkvmerge, ffmpeg) out of the log: only their progress, thinned\n"
         "out, and their last lines when one fails.\n"
         "Off: every line a tool prints is logged, which makes long logs; use it when a tool misbehaves\n"
         "and you need to see everything it said.",
         false},
        {"log", "autoscroll", SettingKind::Bool, "true", 0, 0, {},
         "The window's log follows its newest line while jobs run.\n"
         "Off: it stays where you scrolled to, for reading an earlier part during a run.", false},
        {"log", "show_options_pretty", SettingKind::Bool, "false", 0, 0, {},
         "Write the mkvmerge options of each merge into the log before it runs, one option to a line,\n"
         "easy to read. For checking what a job asked mkvmerge to do: track order, delays, names,\n"
         "flags.", false},
        {"log", "show_options_json", SettingKind::Bool, "false", 0, 0, {},
         "Write the mkvmerge options of each merge into the log as the JSON file mkvmerge is given.\n"
         "For running a merge again by hand.", false},
        {"log", "tail_lines", SettingKind::Int, "0", 0, 100000, {},
         "In compact mode: also log this many of a tool's last lines when it succeeds. 0: none.", false},
        {"log", "archive_logs", SettingKind::Bool, "true", 0, 0, {},
         "When a batch (a folder's jobs) has been merged, put its jobs' logs into one zip file in the\n"
         "batch's folder (<the folder's name>.zip) and remove the single log files.\n"
         "Off: each job's log stays beside its output.",
         false},
        {"log", "error_tail", SettingKind::Int, "20", 0, 100000, {},
         "In compact mode: when a tool fails, this many of its last lines are logged, which is where\n"
         "it says what went wrong.\n"
         "Recommended: 20.", false},
        {"log", "progress_step", SettingKind::Int, "20", 1, 100, {},
         "In compact mode: how often a tool's progress is logged, in percent. 20 logs at 20 %, 40 %,\n"
         "60 % and so on.", false},
        {"paths", "output_folder", SettingKind::Text, "", 0, 0, {},
         "Where finished files are written. Each job gets a folder of its own in here (the jobs of a batch\n"
         "share one), with the merged file and the job's log.\n"
         "Empty: the folder sync_output next to the programs.", false},
        {"paths", "temp_root", SettingKind::Text, "", 0, 0, {},
         "Where work files go while a job runs: the tracks taken out of the sources, the files made on the\n"
         "way, and the layouts of the jobs waiting in the queue. A job's work folder is removed when the\n"
         "job ends. Put it on a fast disk with room for a few copies of your largest source; never on a\n"
         "RAM disk.\n"
         "Empty: the folder temp_work next to the programs.",
         false},
        {"tools", "mkvmerge", SettingKind::Text, "", 0, 0, {},
         "Path of the mkvmerge program. Empty: the one found on PATH.\n"
         "Set it to use another build than the installed one.", false},
        {"tools", "mkvextract", SettingKind::Text, "", 0, 0, {},
         "Path of the mkvextract program. Empty: the one found on PATH.", false},
        {"tools", "mkvpropedit", SettingKind::Text, "", 0, 0, {},
         "Path of the mkvpropedit program. Empty: the one found on PATH.", false},
        {"tools", "ffmpeg", SettingKind::Text, "", 0, 0, {},
         "Path of the ffmpeg program.\n"
         "Empty: the app's own, next to the programs (built with the SoX resampler and the subtitle\n"
         "filters the app needs); failing that, the one found on PATH. Leave it empty unless you need\n"
         "another build.", false},
        {"tools", "ffprobe", SettingKind::Text, "", 0, 0, {},
         "Path of the ffprobe program.\n"
         "Empty: the app's own, next to the programs; failing that, the one found on PATH.", false},
        {"tools", "mediainfo", SettingKind::Text, "", 0, 0, {},
         "Path of the mediainfo program. Empty: the one found on PATH.\n"
         "Without mediainfo, whether an MPEG-2 video (a DVD) is interlaced or soft-telecined is judged\n"
         "from ffprobe alone, which is less sure.",
         false},
        {"mux", "apply_dialog_norm_gain", SettingKind::Bool, "false", 0, 0, {},
         "For AC-3 and E-AC-3 audio: remove the dialogue normalisation value, which tells players to\n"
         "turn the volume down. Removing it makes such a track play at its full level.\n"
         "On tracks the app cuts itself, the app makes the edit (the same one mkvmerge makes);\n"
         "otherwise mkvmerge does.\n"
         "TrueHD and E-AC-3 with Atmos are never edited: receivers would lose Atmos.",
         false},
        {"mux", "trim_audio_to_video_duration", SettingKind::Bool, "false", 0, 0, {},
         "Cut audio from another source that runs past the end of Source 1's video (a streaming\n"
         "release's extra opening or ending that the disc does not have).\n"
         "\n"
         "- A track made into FLAC is cut to the exact sample (recorded in the track's\n"
         "  VSG_SAMPLES_TRIMMED_END tag).\n"
         "- A track kept in its own codec is cut after the last frame that starts before the video\n"
         "  ends, so it runs past by less than one frame (PCM and Opus: to the sample).\n"
         "\n"
         "Source 1's own audio, video and subtitles are never trimmed.",
         false},
        {"mux", "disable_track_statistics_tags", SettingKind::Bool, "false", 0, 0, {},
         "Do not let mkvmerge write its statistics tags (bitrate, duration, frame count) for each\n"
         "track. For remuxes meant to hold nothing the sources did not.\n"
         "Off: the tags are written, which lets players and tools show bitrates without reading the\n"
         "whole file.", false},
        {"mux", "disable_header_compression", SettingKind::Bool, "true", 0, 0, {},
         "Turn off mkvmerge's header removal compression for every track. It saves a few bytes and\n"
         "some players and devices handle it badly.\n"
         "Recommended: on.", false},
        {"mux", "verify_passthrough_frames", SettingKind::Bool, "false", 0, 0, {},
         "Every audio track the app cuts in its own codec is checked against its source before the\n"
         "merge. With this on, the final audit also takes those tracks out of the finished file again\n"
         "and compares every frame and its time with what the app wrote: one more read of the whole\n"
         "output (about 45 s for a 47 GB UHD file).\n"
         "Off: only each cut track's first frame time is checked.\n"
         "Turn it on when you want proof for a file; leave it off for everyday batches.",
         false},
        {"mux", "verify_track_content", SettingKind::Bool, "true", 0, 0, {},
         "After the merge, read every track of the output back as one checksum and hold it against\n"
         "what went in: the same track in its source file, or, for a track the job changed (audio made\n"
         "a FLAC or cut, edited subtitles), the file the step wrote. A track damaged on the way through\n"
         "the work folder or the merge fails the audit. The checksums are in the job's log, and\n"
         "'vsg checksum <file>' gives them for any file later. Times are not part of it.\n"
         "It reads the output and each source once more: about 15 s for a Blu-ray episode.\n"
         "A codec not yet tried with this check is reported with a warning and not counted.\n"
         "Recommended: on.",
         false},
        {"chapters", "rename_chapters", SettingKind::Bool, "false", 0, 0, {},
         "Give the output's chapters plain names in order: \"Chapter 01\", \"Chapter 02\", and so on. Each\n"
         "keeps the language of its first name. Use it when a source's chapter names are empty, wrong\n"
         "or in another language.", false},
        {"chapters", "snap_chapters", SettingKind::Bool, "false", 0, 0, {},
         "Move every chapter onto a keyframe of Source 1's video. A player can only start cleanly at a\n"
         "keyframe, so a chapter on one is jumped to at once and exactly.", false},
        {"chapters", "snap_mode", SettingKind::Choice, "previous", 0, 0, {"previous", "nearest"},
         "Which keyframe a chapter is moved onto.\n"
         "\n"
         "- previous: the last keyframe before the chapter's time. The chapter never starts late.\n"
         "- nearest: the closest keyframe, before or after.", false},
        {"chapters", "snap_threshold_ms", SettingKind::Int, "250", 0, 100000, {},
         "The furthest (ms) a chapter may be from its keyframe and still be moved. A chapter further\n"
         "away is left where it is, so that a chapter is not dragged to a far-off keyframe.\n"
         "Recommended: 250.", false},
        {"chapters", "snap_starts_only", SettingKind::Bool, "true", 0, 0, {},
         "On: only the chapters' start times are moved onto keyframes; each chapter's end is then set\n"
         "to the next one's start.\n"
         "Off: starts and ends are both moved.", false},
        {"subtitle", "sync_mode", SettingKind::Choice, "time-based", 0, 0, {"time-based", "video-verified"},
         "How the subtitle tracks of another source are moved onto Source 1.\n"
         "\n"
         "- time-based: by the delay measured on the audio. Simple and fast; right whenever the\n"
         "  source's subtitles sit with its audio.\n"
         "- video-verified: by the delay measured on the pictures. The source's frames are matched\n"
         "  against Source 1's and the subtitles are moved by whole frames, a line that was on a frame\n"
         "  staying on that frame. This catches sources whose audio is offset while their video (and\n"
         "  so their subtitles) is not. Where the pictures cannot be matched (MPEG-2 or interlaced\n"
         "  video) the audio's delay is used.\n"
         "\n"
         "Video-verified needs the frame model (Tools, Models) unless the backend is phash.",
         false},
        {"subtitle", "rounding", SettingKind::Choice, "floor", 0, 0, {"floor", "round", "ceil"},
         "How a subtitle time is rounded when a text track is written. ASS stores hundredths of a\n"
         "second, so a time is rounded to 10 ms.\n"
         "\n"
         "- floor: down. Lines appear a touch early, never late.\n"
         "- round: to the nearest. Balanced.\n"
         "- ceil: up. Lines appear a touch late.\n"
         "\n"
         "In video-verified mode a moved line is kept on its frame whatever is set here.",
         false},
        {"subtitle", "clamp_to_video_end", SettingKind::Bool, "false", 0, 0, {},
         "Deal with subtitle lines that outlast the video. A file is as long as its longest track, so\n"
         "one line that ends after the video (a \"Next episode\" sign) makes players hold a dead last\n"
         "frame until the line ends.\n"
         "\n"
         "On, only those lines are touched:\n"
         "- a line that starts before the video ends but ends after it is ended at the video's end;\n"
         "- a line that starts at or after the video's end is dropped;\n"
         "- comment lines are never touched.\n"
         "Every line cut or dropped is logged, and the final audit sums them up.\n"
         "Off: nothing is changed; the final audit still lists such lines.",
         false},
        {"subtitle", "bitmap_frame_alignment_audit", SettingKind::Bool, "true", 0, 0, {},
         "For image subtitle tracks (PGS, VobSub) that are moved: check where every start and end\n"
         "lands on Source 1's frames after the move, and report whether each is on the frame it was\n"
         "meant for and, if not, by how many ms it is off.\n"
         "A check only: the track is moved the same way with this on or off.\n"
         "At 23.976 fps with a move of whole frames (the usual Blu-ray case) nothing can be off; on\n"
         "29.97 fps DVDs a few events near a frame's edge may show.\n"
         "Recommended: on.",
         false},
        {"subtitle", "time_based_use_raw_values", SettingKind::Bool, "false", 0, 0, {},
         "For time-based mode: where a text subtitle track's delay is put.\n"
         "\n"
         "- Off: the track is left as it is and mkvmerge is told the delay (it is stored in the file's\n"
         "  container).\n"
         "- On: the app writes the delay into every line's times (the unrounded delay), and mkvmerge\n"
         "  is told 0.\n"
         "\n"
         "Greyed in video-verified mode, which always writes the times.", false},
        {"subtitle", "bitmap_timing_debug_report", SettingKind::Bool, "false", 0, 0, {},
         "Write a file for every image subtitle track the app moved, with each event's time before and\n"
         "after, the frame it came from, the frame it was meant for and the frame it is on. It goes\n"
         "into the job's debug folder (<the job's folder>/debug/bitmap_timing).\n"
         "For looking into a drift the audit reports; no effect on the result.",
         false},
        {"analysis", "correlation_method", SettingKind::Choice, "Phase Correlation (GCC-PHAT)", 0, 0,
         {"Standard Correlation (SCC)", "Phase Correlation (GCC-PHAT)", "Onset Detection", "GCC-SCOT", "Whitened Cross-Correlation",
          "Spectrogram Correlation", "VideoDiff"},
         "How the time offset between two audio tracks is measured. The file is cut into overlapping\n"
         "windows and each window is measured on its own.\n"
         "\n"
         "- Standard Correlation (SCC): plain cross-correlation. The most exact when both tracks are\n"
         "  the same audio (two rips of one mix).\n"
         "- Phase Correlation (GCC-PHAT): compares timing, not loudness. The most robust to noise and to\n"
         "  different mixes. Recommended as the everyday method.\n"
         "- Onset Detection: matches the moments sounds start (hits, speech onsets). For different\n"
         "  releases or mixes whose waveforms differ but whose events line up.\n"
         "- GCC-SCOT: like PHAT, weighted by how much the two agree. Better when one track is noisier.\n"
         "- Whitened Cross-Correlation: like PHAT but less aggressive.\n"
         "- Spectrogram Correlation: compares mel spectrograms, the sound's shape over time and pitch.\n"
         "- VideoDiff: does not use the audio at all. A job measures the delay from the two videos'\n"
         "  pictures (built into this app; the settings for it are under Advanced).\n"
         "\n"
         "SCC fails on dubs; use GCC-PHAT, or source separation, for those.",
         false},
        {"analysis", "lang_source1", SettingKind::Text, "", 0, 0, {},
         "Which of Source 1's audio tracks is used for the measurement: the first one in this language\n"
         "(a 3-letter code: eng, jpn).\n"
         "Empty: Source 1's first audio track. Set it when the track both sources share is not the first\n"
         "one, for example jpn when Source 1 lists an English dub first.", false},
        {"analysis", "lang_others", SettingKind::Text, "", 0, 0, {},
         "The same for every other source: the first audio track in this language (a 3-letter code) is\n"
         "compared against Source 1's.\n"
         "Empty: each source's first audio track. A job's source settings can pick a track for one\n"
         "source alone.", false},
        {"analysis", "sync_mode", SettingKind::Choice, "positive_only", 0, 0, {"positive_only", "allow_negative"},
         "What is done with the delays once they are measured.\n"
         "\n"
         "- positive_only: every track is moved so that none has a negative delay; the video is moved\n"
         "  along with them. Source 1 stays the reference timeline. Not applied when only subtitles\n"
         "  (no audio) come from the other sources: those may be negative.\n"
         "- allow_negative: the other sources may have negative delays; Source 1 stays at 0 and its\n"
         "  video is not moved. Audio that would start before 0 loses its start.\n"
         "\n"
         "Use allow_negative to keep the video at 0.",
         false},
        {"analysis", "drift_correction_enabled", SettingKind::Bool, "false", 0, 0, {},
         "PAL speed-up (25 against 23.976 fps) and steady drift. Disconnected for now: a drift is still\n"
         "found and said in the log and the report, but the audio is not corrected whatever this is set\n"
         "to. The detection needs rework before a correction can be trusted.",
         false},
        {"analysis", "stepping_enabled", SettingKind::Bool, "false", 0, 0, {},
         "Find and repair a source whose delay against Source 1 changes at a few places: an episode\n"
         "whose parts were re-edited, with a different gap at a reel change, a commercial break or a\n"
         "scene edit.\n"
         "\n"
         "On: the analysis sorts the windows' delays into groups to find the places where the delay\n"
         "changes. For such a source the job then finds a silence at each place, cuts or adds silence\n"
         "there, and writes the audio as one checked FLAC track at a single delay (the first part's).\n"
         "The original track is kept beside it as a copy.\n"
         "Off: such a source gets one delay, right for only one of its parts.\n"
         "\n"
         "Needs the speech model for its speech check (Tools, Models).",
         false},
        {"analysis", "audio_peak_fit", SettingKind::Bool, "false", 0, 0, {},
         "For Standard Correlation (SCC) only: after the best whole-sample offset is found, fit a\n"
         "parabola through the peak and its two neighbours to place the delay between samples. A small\n"
         "gain in precision; no effect on the other methods.", false},
        {"analysis", "multi_correlation_enabled", SettingKind::Bool, "false", 0, 0, {},
         "For comparing the methods, not for real merges: Analyze runs every method ticked below on the\n"
         "same windows of the same decoded audio and logs each one's result side by side. The delay is\n"
         "taken from the first of them.\n"
         "Leave it off for merges; a merge always uses the Correlation Method above.", false},
        {"analysis", "multi_corr_scc", SettingKind::Bool, "true", 0, 0, {},
         "Include Standard Correlation (SCC) in the comparison.", false},
        {"analysis", "multi_corr_gcc_phat", SettingKind::Bool, "true", 0, 0, {},
         "Include Phase Correlation (GCC-PHAT) in the comparison.",
         false},
        {"analysis", "multi_corr_onset", SettingKind::Bool, "false", 0, 0, {},
         "Include Onset Detection in the comparison.", false},
        {"analysis", "multi_corr_gcc_scot", SettingKind::Bool, "false", 0, 0, {},
         "Include GCC-SCOT in the comparison.", false},
        {"analysis", "multi_corr_gcc_whiten", SettingKind::Bool, "false", 0, 0, {},
         "Include Whitened Cross-Correlation in the comparison.",
         false},
        {"analysis", "multi_corr_spectrogram", SettingKind::Bool, "false", 0, 0, {},
         "Include Spectrogram Correlation in the comparison.",
         false},
        {"analysis", "dense_window_s", SettingKind::Number, "10.0", 0, 0, {},
         "The length in seconds of each stretch of audio that is compared. The whole file is gone through\n"
         "in overlapping windows of this length.\n"
         "Longer: each window's answer is more reliable, but a change of delay is located less finely.\n"
         "Shorter: finer in time, less reliable each.\n"
         "It must be longer than the largest delay you expect between the sources.\n"
         "Recommended: 10.", false, 2.0, 60.0},
        {"analysis", "dense_hop_s", SettingKind::Number, "2.0", 0, 0, {},
         "How far each window starts after the one before it, in seconds: how densely the file is\n"
         "sampled. A 23-minute file at 2 s gives about 650 windows.\n"
         "Smaller: more windows, finer picture of where a delay changes (stepping), slower.\n"
         "Recommended: 2.",
         false, 0.5, 30.0},
        {"analysis", "dense_silence_threshold_db", SettingKind::Number, "-60.0", 0, 0, {},
         "A window in which either track is quieter than this level (dB, RMS) is skipped: silence gives\n"
         "meaningless answers.\n"
         "Lower (more negative): only near-total silence is skipped.\n"
         "Higher: quiet passages are skipped as well.\n"
         "Recommended: -60.", false, -120.0, 0.0},
        {"analysis", "min_match_pct", SettingKind::Number, "10.0", 0, 0, {},
         "The least confidence (0 to 100) a window's match must have to be accepted. Windows below it\n"
         "are thrown out before the delay is chosen.\n"
         "Higher: stricter, fewer windows count. Lower: more windows count, some of them noise.\n"
         "Recommended: 10 for everyday use. Raise it when weak, wrong matches get through; lower it only\n"
         "for difficult audio that otherwise gives too few windows.", false, 0.1, 100.0},
        {"analysis", "scan_start_percentage", SettingKind::Number, "0.0", 0, 0, {},
         "Where in the file the windows begin, in percent of its length. 0: from the very start.\n"
         "Raise it to keep a stretch at the start that differs between the releases (studio logos, a\n"
         "different opening) out of the measurement.", false, 0.0, 99.0},
        {"analysis", "scan_end_percentage", SettingKind::Number, "100.0", 0, 0, {},
         "Where in the file the windows end, in percent of its length. 100: to the very end.\n"
         "Lower it to keep a stretch at the end that differs between the releases (credits, previews)\n"
         "out of the measurement.", false, 1.0, 100.0},
        {"analysis", "dense_outlier_threshold_ms", SettingKind::Number, "50.0", 0, 0, {},
         "A window whose delay is further than this (ms) from the middle value is counted as an outlier\n"
         "in the run's summary and log. It only reports: outliers are not removed from the choice of the\n"
         "delay.\n"
         "Recommended: 50.", false,
         5.0, 500.0},
        {"analysis", "detection_dbscan_epsilon_ms", SettingKind::Number, "20.0", 0, 0, {},
         "How far apart (ms) the delays of two windows may be and still belong to the same group, when\n"
         "the delays are sorted into groups (several groups mean a stepped track).\n"
         "Smaller: stricter, more separate groups; a small step is still seen.\n"
         "Larger: looser, fewer and larger groups; jitter is not mistaken for a step.\n"
         "Recommended: 20.",
         false, 5.0, 100.0},
        {"analysis", "detection_dbscan_min_samples_pct", SettingKind::Number, "1.5", 0, 0, {},
         "The least share of all windows, in percent, that makes a group (never fewer than 2 windows).\n"
         "It scales with the file: 1.5 % of 600 windows is 9 windows.\n"
         "Higher: more evidence is asked for before a group is made.\n"
         "Lower: brief changes of delay are still caught.\n"
         "Recommended: 1.5.", false, 0.5, 10.0},
        {"analysis", "drift_detection_r2_threshold", SettingKind::Number, "0.9", 0, 0, {},
         "For lossy audio: how well the delays must fit a straight line (R squared) to be called a\n"
         "steady drift and not stepping. Higher asks for a very straight line.\n"
         "Recommended: 0.90. Drift is only reported, not corrected.", false, 0.5,
         1.0},
        {"analysis", "drift_detection_r2_threshold_lossless", SettingKind::Number, "0.95", 0, 0, {},
         "The same for lossless audio (PCM, FLAC, TrueHD), which measures more cleanly and so can be\n"
         "held to a stricter fit.\n"
         "Recommended: 0.95.", false, 0.5, 1.0},
        {"analysis", "drift_detection_slope_threshold_lossy", SettingKind::Number, "0.7", 0, 0, {},
         "For lossy audio: the delay must change by more than this many ms per second of the file to be\n"
         "called a drift.\n"
         "Recommended: 0.7.", false, 0.1, 5.0},
        {"analysis", "drift_detection_slope_threshold_lossless", SettingKind::Number, "0.2", 0, 0, {},
         "The same for lossless audio.\n"
         "Recommended: 0.2.", false, 0.1, 5.0},
        {"analysis", "stepping_correction_mode", SettingKind::Choice, "full", 0, 0, {"full", "filtered", "strict", "disabled"},
         "What is done when the delays fall into several groups (a stepped track).\n"
         "\n"
         "- full: all or nothing. Every group is used; if ANY group fails the quality checks below,\n"
         "  the whole correction is refused.\n"
         "- filtered: the groups that fail are left out and only the sound ones are used. What happens\n"
         "  to the stretches of the failed ones is set by Filtered Fallback.\n"
         "- strict: all or nothing, with stricter checks.\n"
         "- disabled: no stepping correction; the track is treated as having one delay.\n"
         "\n"
         "Recommended: full.",
         false},
        {"analysis", "stepping_quality_mode", SettingKind::Choice, "normal", 0, 0, {"strict", "normal", "lenient", "custom"},
         "What a group must hold to count as a real part of the file. It must pass all of: a least\n"
         "share of all windows, a least length in seconds, a least match quality.\n"
         "\n"
         "- strict: 10 %, 30 s, 90 % match. For clean Blu-ray sources.\n"
         "- normal: 5 %, 20 s, 85 % match. The everyday choice.\n"
         "- lenient: 3 %, 10 s, 75 % match. For edge cases with short parts.\n"
         "- custom: the four thresholds below.",
         false},
        {"analysis", "stepping_min_cluster_percentage", SettingKind::Number, "5.0", 0, 0, {},
         "For Quality Mode \"custom\": the least share of all windows a group must hold, in percent. 5 %\n"
         "of 500 windows is 25 windows. It scales with the file's length and the window settings.", false, 1.0, 50.0},
        {"analysis", "stepping_min_cluster_duration_s", SettingKind::Number, "20.0", 0, 0, {},
         "For Quality Mode \"custom\": the least length of a group, in seconds. A shorter group is not\n"
         "taken as a real part of the file.", false, 0.0, 120.0},
        {"analysis", "stepping_min_match_quality_pct", SettingKind::Number, "85.0", 0, 0, {},
         "For Quality Mode \"custom\": the least average match confidence of a group's windows, in\n"
         "percent.", false, 50.0, 100.0},
        {"analysis", "stepping_min_total_clusters", SettingKind::Int, "2", 1, 10, {},
         "For Quality Mode \"custom\": how many sound groups there must be for the track to be treated as\n"
         "stepped at all.", false},
        {"analysis", "stepping_filtered_fallback", SettingKind::Choice, "nearest", 0, 0,
         {"nearest", "interpolate", "uniform", "skip", "reject"},
         "Only for Correction Mode \"filtered\": what the stretch of a group that failed its checks gets.\n"
         "\n"
         "- nearest: the delay of the closest sound group. Recommended.\n"
         "- interpolate: a smooth change between the sound groups on either side.\n"
         "- uniform: the middle delay of all accepted windows.\n"
         "- skip: its timing is left as it is (may leave a jump).\n"
         "- reject: the whole correction is refused if any group was filtered out.", false},
        {"analysis", "stepping_diagnostics_verbose", SettingKind::Bool, "true", 0, 0, {},
         "Write into the log what each group of a stepped track is made of, how the delay moves from\n"
         "one to the next, and the likely cause. For understanding why a file is stepped; no effect on\n"
         "the result.", false},
        {"analysis", "stepping_scene_detection_enabled", SettingKind::Bool, "true", 0, 0, {},
         "Look in the stepped source's video for scene cuts and black frames near each place the delay\n"
         "changes, and put the cut where one of them meets a silence in the audio: an edit made at a\n"
         "scene change is then cut exactly at that scene change.\n"
         "Works on progressive H.264, HEVC, AV1 and VP9 video; skipped for DVD (MPEG-2) and interlaced\n"
         "video, where the place found by the audio alone is kept.\n"
         "Recommended: on.",
         false},
        {"analysis", "stepping_silero_vad_enabled", SettingKind::Bool, "true", 0, 0, {},
         "Ask the speech model (Silero VAD) at each place a cut would be made whether anyone is\n"
         "speaking, on every audio track of the source, so that no line of dialogue in any language is\n"
         "cut into.\n"
         "The model is fetched in the Models window (2 MB) and runs on the CPU. Without it the job says\n"
         "so and goes by silence alone.\n"
         "Recommended: on.",
         false},
        {"analysis", "stepping_noise_recovery_enabled", SettingKind::Bool, "true", 0, 0, {},
         "A small group of windows that fits none of the groups is normally thrown away as noise. With\n"
         "this on it is given back as a part of its own when it starts at one of the source's chapter\n"
         "marks. This catches short parts, such as end credits, that would otherwise be left\n"
         "uncorrected.\n"
         "Recommended: on.",
         false},
        {"analysis", "stepping_silence_search_window_s", SettingKind::Number, "5.0", 0, 0, {},
         "How far around the place the delay changes a silence is looked for, in seconds, to each side.\n"
         "Larger finds a silence further off, at the cost of moving the cut away from the true place.\n"
         "Recommended: 5.", false, 0.5,
         15.0},
        {"analysis", "stepping_silence_threshold_db", SettingKind::Number, "-70.0", 0, 0, {},
         "Audio below this level (dB, RMS) counts as silence when a place to cut is looked for.\n"
         "More negative: stricter, only real quiet counts. Less negative: more lenient.\n"
         "Recommended: -70.", false, -120.0, -20.0},
        {"analysis", "stepping_silence_min_duration_ms", SettingKind::Number, "30.0", 0, 0, {},
         "The shortest silence a cut may be put into, in ms. Shorter gaps (between words) are passed\n"
         "over.\n"
         "Recommended: 30.", false, 10.0, 1000.0},
        {"analysis", "stepping_transient_detection_enabled", SettingKind::Bool, "true", 0, 0, {},
         "Keep a cut away from sudden loud moments (a drum hit, an impact, the start of a consonant).\n"
         "A silence that holds or borders one is marked down: cutting on a transient makes an audible\n"
         "click even inside a \"quiet\" stretch.\n"
         "Recommended: on.", false},
        {"analysis", "stepping_transient_threshold", SettingKind::Number, "8.0", 0, 0, {},
         "A rise of at least this many dB from one short stretch of audio to the next counts as a\n"
         "sudden loud moment.\n"
         "Lower: more sensitive, more moments are avoided. Higher: only large impacts.\n"
         "Recommended: 8.", false, 3.0,
         20.0},
        {"analysis", "stepping_snap_to_video_frames", SettingKind::Bool, "false", 0, 0, {},
         "After the best silence is found, move the cut to the nearest keyframe of Source 1's video\n"
         "when one is close enough (below) and still inside the silence. Useful when the stepping comes\n"
         "from edits made at scene changes.\n"
         "Recommended: off; scene detection and frame refinement do this more exactly.",
         false},
        {"analysis", "stepping_video_snap_max_offset_s", SettingKind::Number, "2.0", 0, 0, {},
         "The furthest a cut is moved to reach a keyframe, in seconds. With no keyframe that near, the\n"
         "place found by the audio is kept.\n"
         "Recommended: 2.", false, 0.1, 10.0},
        {"analysis", "stepping_frame_refinement_enabled", SettingKind::Bool, "true", 0, 0, {},
         "After the silence is found, compare the two videos' pictures round the place to find the\n"
         "exact first frame after the edit, and put the cut there. The silence is then the safety\n"
         "check: the place found by the pictures must fall inside it. Stepping is at bottom a matter of\n"
         "frames added or dropped in the video, so the pictures say exactly where the seam is.\n"
         "\n"
         "Only when both videos are progressive, have the same frame rate (within 0.1 %) and are not\n"
         "MPEG-2. Otherwise this is skipped and the place found by the audio is kept.\n"
         "Recommended: on.",
         false},
        {"analysis", "stepping_seam_placement", SettingKind::Bool, "true", 0, 0, {},
         "How the place of each edit is found.\n"
         "On: the audio round the place the analysis reports is gone through millisecond by millisecond\n"
         "to find where the delay really changes (the seam); where both videos can be matched frame for\n"
         "frame their pictures must count the same frames; the edit is put inside the seam where every\n"
         "track that is corrected is quiet; and a cut that does not line up with Source 1 afterwards\n"
         "fails the correction. A seam with no quiet place in every corrected track fails it too.\n"
         "Off: the Python app's way: the longest silence within the search window of the reported time.\n"
         "That time can be many seconds late, and the cut then lands in the wrong silence.\n"
         "Recommended: on.",
         false},
        {"analysis", "stepping_qa_threshold", SettingKind::Number, "85.0", 0, 0, {},
         "The last check after a correction: the corrected audio is measured against Source 1 again,\n"
         "with the same windows as the main analysis. A window counts as good when it matches by at\n"
         "least this many percent.\n"
         "Recommended: 85.",
         false, 50.0, 99.0},
        {"analysis", "stepping_qa_min_accepted_pct", SettingKind::Number, "90.0", 0, 0, {},
         "The last check after a correction: at least this share of the windows must be good, or the\n"
         "correction is thrown away and the source is not corrected. 90 means 9 in 10 windows of the\n"
         "corrected track must agree with Source 1.\n"
         "Recommended: 90.",
         false, 50.0, 100.0},
        {"analysis", "stepping_corrected_track_label", SettingKind::Text, "", 0, 0, {},
         "Text put after a corrected audio track's name in the output, in brackets: with \"Stepping\n"
         "Corrected\", a track named \"Surround 5.1\" becomes \"Surround 5.1 (Stepping Corrected)\". A track\n"
         "without a name gets the text as its name, exactly as typed. The name is written into the\n"
         "output whether or not the track's \"apply track name\" is ticked in the job's set-up.\n"
         "Empty: the name is left as it is.",
         false},
        {"analysis", "stepping_preserved_track_label", SettingKind::Text, "", 0, 0, {},
         "The same for the original track that is kept beside a corrected one: with \"Original\",\n"
         "\"Surround 5.1\" becomes \"Surround 5.1 (Original)\"; a track without a name gets the text as\n"
         "its name, exactly as typed (type the brackets if they are wanted). Written into the output\n"
         "whether or not \"apply track name\" is ticked.\n"
         "Empty: the name is left as it is.", false},
        {"analysis", "stepping_adjust_subtitles", SettingKind::Bool, "false", 0, 0, {},
         "Move a stepped source's text subtitles part by part, as its audio was corrected.\n"
         "Off by default, and best left off: this is the Python app's move as it was, and it is not\n"
         "right. The source's own delay is lost, and image subtitles (PGS, VobSub) are not moved at\n"
         "all. Subtitles of a stepped source are better synced with video-verified mode.",
         false},
        {"analysis", "stepping_adjust_subtitles_no_audio", SettingKind::Bool, "false", 0, 0, {},
         "Do the same when none of the stepped source's audio is in the output: the places are then\n"
         "found for the subtitles alone.\n"
         "Off by default, for the same reason as the setting above.",
         false},
        {"analysis", "stepping_boundary_mode", SettingKind::Choice, "start", 0, 0, {"start", "majority", "midpoint"},
         "For moved subtitles: which part's delay a line gets when it lies across a place where the\n"
         "delay changes.\n"
         "\n"
         "- start: the part its start time is in. Good for dialogue.\n"
         "- majority: the part most of the line lies in. Good for songs and long signs.\n"
         "- midpoint: the part its middle is in.",
         false},
        {"analysis", "sync_stability_enabled", SettingKind::Bool, "true", 0, 0, {},
         "Check how steady the windows' delays are over a run and report it. A job whose delays are\n"
         "not all the same is flagged in the log and the final report: a sign of drift, stepping or a\n"
         "doubtful match that is worth a look.", false},
        {"analysis", "sync_stability_variance_threshold", SettingKind::Number, "1.0", 0, 0, {},
         "The check reports when the lowest and the highest delay are further apart than this (ms).\n"
         "0: any difference at all is reported (the strictest). Higher allows that much spread.", false, 0.0,
         10.0},
        {"analysis", "sync_stability_min_windows", SettingKind::Int, "3", 2, 30, {},
         "The check needs at least this many matched windows to say anything; with fewer it is\n"
         "skipped.\n"
         "Recommended: 3.", false},
        {"analysis", "sync_stability_outlier_mode", SettingKind::Choice, "threshold", 0, 0, {"threshold", "any"},
         "Which windows are named as standing out.\n"
         "\n"
         "- any: every window whose delay differs from the others'.\n"
         "- threshold: only windows further from the mean than the threshold below.",
         false},
        {"analysis", "sync_stability_outlier_threshold", SettingKind::Number, "1.0", 0, 0, {},
         "For outlier mode \"threshold\": how far from the mean (ms) a window's delay must be to be\n"
         "named.", false, 0.001, 100.0},
        {"analysis", "videodiff_sample_fps", SettingKind::Number, "0.0", 0, 0, {},
         "VideoDiff: how many frames of each video are looked at per second. 0: every frame.\n"
         "Fewer is faster; every frame is the most exact.", false, 0.0, 120.0},
        {"analysis", "videodiff_match_threshold", SettingKind::Int, "5", 0, 64, {},
         "VideoDiff: two frames are taken as the same picture when their 64-bit fingerprints differ in\n"
         "at most this many bits. Lower is stricter; higher forgives more difference between two\n"
         "encodes of the same picture.\n"
         "Recommended: 5.",
         false},
        {"analysis", "videodiff_min_matches", SettingKind::Int, "50", 1, 1000000, {},
         "VideoDiff: with fewer matched frames than this, no delay is given: too little evidence.\n"
         "Recommended: 50.", false},
        {"analysis", "videodiff_inlier_threshold_ms", SettingKind::Number, "100.0", 0, 0, {},
         "VideoDiff: a matched pair of frames counts in favour of a delay when it lies at most this far\n"
         "(ms) from it.\n"
         "Recommended: 100.", false, 1.0, 10000.0},
        {"analysis", "filtering_method", SettingKind::Choice, "Dialogue Band-Pass Filter", 0, 0,
         {"None", "Low-Pass Filter", "Dialogue Band-Pass Filter"},
         "A filter put on both tracks before they are compared, so that the comparison listens to the\n"
         "part of the sound that matters.\n"
         "\n"
         "- None: the audio as it is.\n"
         "- Low-Pass Filter: keeps everything below a cutoff (set below). Removes hiss and the top end\n"
         "  that lossy codecs change most.\n"
         "- Dialogue Band-Pass Filter: keeps the band speech lives in (300 to 3400 Hz by default, set\n"
         "  under Advanced Filtering). Recommended for most content: dialogue is what two releases have\n"
         "  in common even when their music mixes differ.",
         false},
        {"analysis", "filter_bandpass_lowcut_hz", SettingKind::Number, "300.0", 0, 0, {},
         "For the Dialogue Band-Pass Filter: the lowest frequency kept, in Hz. Everything below (rumble,\n"
         "bass, most music) is removed.\n"
         "Recommended: 300.", false, 20.0, 10000.0},
        {"analysis", "filter_bandpass_highcut_hz", SettingKind::Number, "3400.0", 0, 0, {},
         "For the Dialogue Band-Pass Filter: the highest frequency kept, in Hz. Everything above (hiss,\n"
         "cymbals, what lossy codecs change most) is removed.\n"
         "Recommended: 3400.", false, 100.0, 22000.0},
        {"analysis", "filter_bandpass_order", SettingKind::Int, "5", 1, 10, {},
         "For the Dialogue Band-Pass Filter: how steep the filter is. Higher cuts off more sharply at\n"
         "the two edges of the band.\n"
         "Recommended: 5.",
         false},
        {"analysis", "audio_bandlimit_hz", SettingKind::Int, "0", 0, 22000, {},
         "For the Low-Pass Filter: the frequency in Hz above which the audio is cut off. 0: no filtering.\n"
         "Shown only while Audio Filtering is set to Low-Pass Filter.\n"
         "Lower keeps less of the top end, which lossy codecs change most; too low leaves too little\n"
         "to compare.", false},
        {"analysis", "filter_lowpass_taps", SettingKind::Int, "101", 11, 501, {},
         "For the Low-Pass Filter: the filter's length in samples, which is its quality. More taps give\n"
         "a cleaner cutoff and take a little longer. It must be an odd number.\n"
         "Recommended: 101.", false},
        {"analysis", "use_soxr", SettingKind::Bool, "false", 0, 0, {},
         "Decode the audio for the measurement with the SoX resampler, which is more accurate than\n"
         "ffmpeg's own and a little slower. The app's own ffmpeg is built with it.\n"
         "Off: ffmpeg's own resampler, which is what the Python app used by default.", false},
        {"analysis", "delay_selection_mode", SettingKind::Choice, "Mode (Most Common)", 0, 0,
         {"Mode (Most Common)", "Mode (Clustered)", "Mode (Early Cluster)", "First Stable", "Average"},
         "How the one delay is chosen from the hundreds of windows' delays.\n"
         "\n"
         "- Mode (Most Common): the delay that occurs most often. For files with one steady delay\n"
         "  throughout. The everyday choice.\n"
         "- Mode (Clustered): the most common delay, then the average of every window within 1 ms of\n"
         "  it. For source-separated audio, where rounding splits the votes over neighbouring\n"
         "  milliseconds.\n"
         "- Mode (Early Cluster): the EARLIEST group of delays that is properly present near the start\n"
         "  of the file. For stepped files, where the first part's delay is the right one even if a\n"
         "  later part is longer and so more common.\n"
         "- First Stable: the DOMINANT delay in the early part of the file (needs 60 % agreement\n"
         "  there). For files whose delay changes midway; it may not be the very first part's.\n"
         "- Average: the mean of all the delays. For files with small jitter round one value.", false},
        {"analysis", "min_accepted_pct", SettingKind::Number, "5.0", 0, 0, {},
         "How many of the windows must have been accepted for a delay to be given at all: this percent\n"
         "of them, and never fewer than 10 windows. Below that the analysis reports failure instead of\n"
         "guessing from a handful of matches.\n"
         "Recommended: 5.", false, 0.0, 100.0},
        {"analysis", "first_stable_early_pct", SettingKind::Number, "15.0", 0, 0, {},
         "For First Stable: how much of the file's start counts as the early part, in percent of the\n"
         "accepted windows. The delay most of those windows agree on (at least 60 %) is chosen. It\n"
         "scales with the file: 15 % of 650 windows looks at about 97.\n"
         "Lower: only the very start. Higher: a larger early part.\n"
         "Recommended: 15. Shown only while the delay selection is First Stable.", false, 5.0, 75.0},
        {"analysis", "early_cluster_early_pct", SettingKind::Number, "15.0", 0, 0, {},
         "For Mode (Early Cluster): how much of the file's start counts as the early part, in percent of\n"
         "the accepted windows. Every group of delays present there is weighed, and the one that comes\n"
         "FIRST in time (with enough presence, below) is chosen, even if it is not the most common.\n"
         "Recommended: 15. Shown only while the delay selection is Mode (Early Cluster).", false, 5.0, 75.0},
        {"analysis", "early_cluster_min_presence_pct", SettingKind::Number, "10.0", 0, 0, {},
         "For Mode (Early Cluster): the least share of the early windows a group of delays must hold to\n"
         "count as a real part of the file and not noise. 10 % of 100 early windows is at least 10\n"
         "windows.\n"
         "Lower: a short first part is still found. Higher: stronger evidence is asked for.\n"
         "Recommended: 10. Shown only while the delay selection is Mode (Early Cluster).", false, 1.0, 50.0},
        {"analysis", "source_separation_mode", SettingKind::Choice, "none", 0, 0, {"none", "instrumental", "vocals"},
         "Split the audio into voices and everything else before the two tracks are compared, for the\n"
         "pairs of sources a job's source settings ask it for.\n"
         "\n"
         "- none: compare the audio as it is. Right for two releases of the same mix.\n"
         "- instrumental: keep the music and effects, drop the voices. For a dub against the original\n"
         "  language (Japanese against English): the voices differ, the music does not.\n"
         "- vocals: keep only the voices. For tracks whose music or effects differ but whose dialogue is\n"
         "  the same.\n"
         "\n"
         "Separation needs the separation model (Tools, Models) and takes a while for each track on the GPU.\n"
         "Leave it at none unless plain correlation fails on a dub.",
         false},
        {"analysis", "source_separation_model", SettingKind::Text, "htdemucs.yaml", 0, 0, {},
         "Which separation model is run. The app carries one, HTDemucs (htdemucs.yaml), fetched in the\n"
         "Models window; \"(not downloaded)\" behind its name means its files are not in the model folder\n"
         "yet. The Python app's other models (the Roformer ones) are not in this app.", false},
        {"analysis", "source_separation_model_dir", SettingKind::Text, "", 0, 0, {},
         "The folder the separation model's files are kept in.\n"
         "Empty: .config/models/separation next to the programs, which is where the Models window puts\n"
         "them. Set it only to share a model folder with another copy of the app.", false},
        {"analysis", "source_separation_timeout", SettingKind::Int, "900", 0, 7200, {},
         "How long separating one track may take before it is given up: this many seconds for every five\n"
         "minutes of the track's audio, and never more than two hours in all. 0: two hours.\n"
         "Raise it only if separation is cut off on a slow machine.",
         false},
        {"analysis", "correlation_method_source_separated", SettingKind::Choice, "Phase Correlation (GCC-PHAT)", 0, 0,
         {"Standard Correlation (SCC)", "Phase Correlation (GCC-PHAT)", "Onset Detection", "GCC-SCOT", "Whitened Cross-Correlation",
          "Spectrogram Correlation"},
         "The method used instead of the one above for a pair of sources that was source-separated.\n"
         "Recommended: Phase Correlation (GCC-PHAT). Separated audio carries artefacts and noise from\n"
         "the separation, and PHAT is the most robust to them.\n"
         "Not used when Multi-Correlation Comparison is on.", false},
        {"analysis", "delay_selection_mode_source_separated", SettingKind::Choice, "Mode (Clustered)", 0, 0,
         {"Mode (Most Common)", "Mode (Clustered)", "Mode (Early Cluster)", "First Stable", "Average"},
         "The delay selection used instead of the one above for a pair of sources that was\n"
         "source-separated.\n"
         "Recommended: Mode (Clustered). Separation leaves scattered outliers and splits the votes over\n"
         "neighbouring milliseconds; clustering within 1 ms gathers them and keeps the outliers out of\n"
         "the result.", false},
        {"video_verified", "backend", SettingKind::Choice, "sscd_mixup", 0, 0, {"sscd_mixup", "phash"},
         "How a frame is described when the two videos' pictures are compared. Both ways run the same\n"
         "comparison: windows of frames slid over the other video.\n"
         "\n"
         "- sscd_mixup: a neural network made for finding copies of a picture (Meta's SSCD, 25 million\n"
         "  weights). Needs its model (Tools, Models).\n"
         "- phash: a perceptual hash of the picture's coarse shape, worked out on the GPU. No model\n"
         "  needed, and the sharpest peaks in the tests.\n"
         "\n"
         "The Python app's other backends (ISC, SSCD large, dHash, SSIM) are not in this app.",
         false},
        {"video_verified", "cross_check_backend", SettingKind::Choice, "none", 0, 0, {"none", "sscd_mixup", "phash"},
         "A second backend, run after the first as a check on it. The first one's answer always\n"
         "stands; the cross-check only puts a warning into the final audit when the two disagree by\n"
         "more than the tolerance below.\n"
         "For doubtful or unusual content. It roughly doubles the matching time.\n"
         "Recommended: none.",
         false},
        {"video_verified", "cross_check_tolerance_frames", SettingKind::Int, "0", 0, 100, {},
         "How many frames apart the two backends' answers may be before the final audit warns.\n"
         "\n"
         "- 0: any disagreement warns.\n"
         "- 1: one frame either way is accepted (about 42 ms at 24 fps): the two may pick neighbouring\n"
         "  frames in a still scene.\n"
         "- 2 or more: more forgiving.\n"
         "\n"
         "Greyed while the cross-check backend is none.", false},
        {"video_verified", "window_seconds", SettingKind::Int, "10", 0, 600, {},
         "The length, in seconds, of the stretch of the source video that is compared at each place.\n"
         "Longer has more frames to match and takes longer.\n"
         "\n"
         "- 5: fast.\n"
         "- 10: a good balance. Recommended.\n"
         "- 20 or more: very thorough, slow.", false},
        {"video_verified", "slide_range_seconds", SettingKind::Int, "5", 0, 600, {},
         "How far either way, in seconds, the stretch is slid over Source 1's video round the place\n"
         "the audio's delay points to.\n"
         "\n"
         "- 2: tight; the audio's delay is known to be close.\n"
         "- 5: the usual range. Recommended.\n"
         "- 10 or more: wide; for when the audio's delay may be far off.", false},
        {"video_verified", "num_positions", SettingKind::Int, "9", 0, 1000, {},
         "At how many places of the video the comparison is made, spread evenly over its middle 80 %.\n"
         "Each place is searched on its own, and the places then vote for one offset.\n"
         "\n"
         "- 5: fast, fewer votes.\n"
         "- 9: a strong vote. Recommended.\n"
         "- 13 or more: very thorough, little more gained.", false},
        {"video_verified", "batch_size", SettingKind::Int, "32", 1, 1024, {},
         "How many frames go through the GPU together. More is faster and takes more of the card's\n"
         "memory.\n"
         "\n"
         "- 8: cards with 2 to 4 GB.\n"
         "- 32: cards with 6 GB or more. Recommended.\n"
         "- 64 or more: cards with 12 GB or more.", false},
        {"video_verified", "hash_size", SettingKind::Int, "32", 4, 128, {},
         "For the phash backend: how many bits a side the hash of a frame has. Larger tells pictures\n"
         "apart better and is slightly slower.\n"
         "\n"
         "- 8 (64 bits): tiny, the classic pHash size.\n"
         "- 16 (256 bits): good, fast.\n"
         "- 32 (1,024 bits): the sharpest peaks in the tests. Recommended.\n"
         "- 64 (4,096 bits): little more gained, more GPU work.\n"
         "\n"
         "Greyed unless the backend or the cross-check backend is phash.", false},
        {"video_verified", "frame_audit", SettingKind::Bool, "false", 0, 0, {},
         "After the subtitles are moved, check every line: would rounding its times to hundredths of\n"
         "a second put its start or its end on another frame than it was on? The report lists how\n"
         "many lines land on their frames, which do not and by how much, and which rounding suits the\n"
         "track. It goes into the job's debug folder (<the job's folder>/debug/frame_audit).\n"
         "A check only: no time is changed by it.",
         false},
        {"video_verified", "debug_report", SettingKind::Bool, "false", 0, 0, {},
         "Write a report of each match: every place's scores over the whole slide, the result of each\n"
         "place, and the times taken. In a job it goes into the job's debug folder\n"
         "(<the job's folder>/debug/sliding_verify), one file for each source and backend.\n"
         "For finding out why a match went wrong; no effect on the result.",
         false},
        {"video_verified", "picture_map", SettingKind::Bool, "false", 0, 0, {},
         "Experimental. For a Source 1 that is a DVD or another interlaced or telecined video, where\n"
         "video-verified sync cannot match frames and keeps the audio's delay: both videos are read\n"
         "through twice, held against each other picture by picture on the GPU (a few minutes a\n"
         "source), and every start and end of a text subtitle is put on the half of the frame its\n"
         "picture begins on. Only the times change. VobSub and PGS tracks are moved by one shift\n"
         "found the same way. When the pictures cannot be matched well, the audio's delay is used as\n"
         "before and the log says why.\n"
         "Off (the default): such sources are synced by the audio's delay, as they always were.\n"
         "Only used in video-verified mode; a job of two progressive videos never comes here.",
         false},
        {"video_verified", "picture_map_shift_first", SettingKind::Bool, "true", 0, 0, {},
         "For the picture map above (experimental). One shift moves every line of a piece alike, so\n"
         "times that are the same in the subtitle file stay the same, and lines keep their order and\n"
         "their lengths. Then every start and every end is put on its frame: on the half the map has\n"
         "for its picture when that is within one half of the shift, or when the picture changes\n"
         "sharply there (a change of scene); else it stays on the shift. For a release whose single\n"
         "frames sit a frame early or late (an encode made by inverse telecine).\n"
         "On (the default). Off: every time goes where the map has its frame, however far that is\n"
         "from the shift (the first way it was built; kept for comparing).",
         false},
        {"video_verified", "model_dir", SettingKind::Text, "", 0, 0, {},
         "The folder the frame model (SSCD) is kept in.\n"
         "Empty: .config/models/sscd next to the programs, which is where the Models window puts it.", false},
        {"ocr", "cleanup_enabled", SettingKind::Bool, "true", 0, 0, {},
         "Put every line read from an image subtitle through the fix-ups for common reading errors:\n"
         "I and l mixed up, \"rn\" read for \"m\", stray capitals, your own replacement rules, and\n"
         "Subtitle Edit's fix lists (Edit Dictionaries).\n"
         "Off: lines stay exactly as the model read them; unknown words are still listed in the\n"
         "report.\n"
         "Recommended: on.",
         false},
        {"ocr", "spell_checker", SettingKind::Bool, "true", 0, 0, {},
         "Ask the machine's spell checker (English) which words are known, and for suggestions in the\n"
         "report.\n"
         "Off: only the OCR folder's own word lists are asked, and Subtitle Edit's word-by-word fixes\n"
         "are not made, since they need a spell checker to judge their results.\n"
         "Recommended: on.",
         false},
        {"ocr", "low_confidence_threshold", SettingKind::Number, "60.0", 0, 0, {},
         "A line the model read with less confidence than this (percent) counts as doubtful: it is\n"
         "marked in the report, and the fix-up rules that apply only to doubtful lines apply to it.\n"
         "Recommended: 60.", false, 0.0, 100.0},
        {"ocr", "font_size_ratio", SettingKind::Number, "5.8", 0, 0, {},
         "The font size of the subtitle track that is made, in percent of the picture's height. A\n"
         "ratio keeps the text the same size to the eye whatever the video's resolution.\n"
         "\n"
         "At 5.80 %: 480p gives 28, 720p gives 42, 1080p gives 63. The line under the box shows the\n"
         "sizes for the value set.\n"
         "Recommended: 5.80. Lines that have a fixed place on the disc (signs) are sized to their box\n"
         "on the disc instead.",
         false, 3.0, 10.0},
        {"ocr", "font_name", SettingKind::Text, "", 0, 0, {},
         "The font the made track's styles name. Its file from the fonts folder is attached to the\n"
         "output, and is measured to size positioned lines to their boxes on the disc. Of a font the\n"
         "folder holds in several versions, the newest is used.\n"
         "(none): Arial is named, nothing is attached or measured.\n"
         "A single style can still be given another font afterwards in the style editor.\n"
         "In a job whose Source 1 is under 1080 lines and under 1920 wide (a DVD, an SD Blu-ray), the\n"
         "SD font below is used instead when one is set.",
         false},
        {"ocr", "font_name_sd", SettingKind::Text, "", 0, 0, {},
         "The OCR font for a job whose Source 1 is a small picture: under 1080 lines and under 1920\n"
         "wide (a DVD, an SD Blu-ray). It is named, attached and measured as the font above is; only\n"
         "which font it is changes, the size is the same ratio. What the subtitles were read from does\n"
         "not count: DVD subtitles put onto a Blu-ray's Source 1 get the font above.\n"
         "(none): the font above is used for every Source 1.",
         false},
        {"ocr", "generate_report", SettingKind::Bool, "true", 0, 0, {},
         "Write a report of each OCR run beside the logs: every event with its text and confidence,\n"
         "the fixes that were made, and the unknown words. It is how you find what to add to the\n"
         "dictionaries.\n"
         "Recommended: on.", false},
        {"ocr", "debug_output", SettingKind::Bool, "false", 0, 0, {},
         "Write the OCR debug folder beside the logs, under the report's name: every subtitle's\n"
         "picture with the text read from it, the pictures with the lines' boxes drawn on them, what\n"
         "the pixel check caught (empty, missed, bleeding lines), the pictures with unknown words,\n"
         "and the fixes that were made.\n"
         "For looking into reading errors. It writes a picture for every subtitle, so leave it off\n"
         "otherwise.",
         false},
        {"ocr", "pgs_save_object_crops", SettingKind::Bool, "false", 0, 0, {},
         "With the debug folder on: also save each Blu-ray subtitle's separate objects as pictures of\n"
         "their own, as they are before being put together. For seeing how a disc's objects map onto\n"
         "lines.", false},
        {"ocr", "pgs_keep_bot_colors", SettingKind::Bool, "false", 0, 0, {},
         "Blu-ray: bottom dialogue keeps the colour it has on the disc. The main colour of each line's\n"
         "pixels is put on the line as a colour override.\n"
         "Off: the lines get the style's colour.", false},
        {"ocr", "pgs_keep_top_colors", SettingKind::Bool, "false", 0, 0, {},
         "Blu-ray: top lines (title cards, a second speaker) keep the colour they have on the disc.\n"
         "Off: the lines get the style's colour.", false},
        {"ocr", "pgs_keep_pos_colors", SettingKind::Bool, "false", 0, 0, {},
         "Blu-ray: positioned lines (signs) keep the colour they have on the disc. Signs often use\n"
         "their own colours on purpose.\n"
         "Off: the lines get the style's colour.", false},
        {"ocr", "model_dir", SettingKind::Text, "", 0, 0, {},
         "The folder the OCR model is kept in (model.safetensors, tokenizer.json).\n"
         "Empty: .config/models/ocr/PaddleOCR-VL-1.5-transformers next to the programs, which is where\n"
         "the Models window puts it.",
         false},
        {"ocr", "config_dir", SettingKind::Text, "", 0, 0, {},
         "The OCR folder: your replacement rules, word lists and names, Subtitle Edit's lists and the\n"
         "romaji list. The dictionary editor works on this folder.\n"
         "Empty: .config/ocr next to the programs.", false},
        {"fonts", "directory", SettingKind::Text, "", 0, 0, {},
         "The fonts folder: the fonts offered in the style editor and for the OCR font, and where a\n"
         "job keeps the fonts it finds. The Fonts window (Tools, Fonts) shows and tidies it.\n"
         "Empty, or a folder that is not there: .config/fonts next to the programs.", false},
        {"fonts", "add_from_jobs", SettingKind::Bool, "true", 0, 0, {},
         "A job puts the fonts it takes out of its sources into the fonts folder, so the folder grows\n"
         "into a collection without any sorting by hand. A font the folder does not have is copied\n"
         "into its family's folder; another version of one it has is kept beside it; one it already\n"
         "has is left out.\n"
         "What the job attaches to its own output is not changed by this.",
         false},
        {"gpu", "device", SettingKind::Int, "0", 0, 15, {},
         "Which GPU the worker program uses (it becomes HIP_VISIBLE_DEVICES unless that is already\n"
         "set). On a machine with a discrete card and an integrated one, 0 is the discrete card.\n"
         "Leave it at 0 unless you know the card you want has another number.",
         false},
        {"gpu", "memory_share", SettingKind::Number, "0.75", 0, 0, {},
         "The most of the card's memory the worker may take, as a share of it: 0.75 of a 16 GB card is\n"
         "12 GB. Lower it if other programs need the card while jobs run.", false, 0.05, 1.0},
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
    kept_ = values_;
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
        out += std::format("{} = {}\n", d.key, toml_value(d, kept_[i]));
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
    kept_ = values_;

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
            values_[i] = kept_[i] = *value;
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
    keep(name);
    return path_.empty() ? Result<void>{} : write_file();
}

void Settings::keep(std::string_view name) {
    if (const int index = find(name); index >= 0)
        kept_[static_cast<size_t>(index)] = values_[static_cast<size_t>(index)];
}

Result<void> Settings::store_all(const std::vector<std::pair<std::string, std::string>> &changes,
                                 std::vector<std::pair<std::string, Error>> &refused) {
    for (const auto &[name, value] : changes) {
        if (auto r = set(name + "=" + value); !r) {
            refused.emplace_back(name, r.error());
            continue;
        }
        keep(name);
    }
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
