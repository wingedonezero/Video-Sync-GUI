// vsg: the command line. A front end of the engine and nothing more: it turns
// arguments into one engine call and renders the engine's events, as text for
// a person or with --json as one JSON record per event for tests and scripts.

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <json.hpp>

#include "base/pytext.h"
#include "engine/engine.h"
#include "engine/text.h"

namespace {

using nlohmann::json;
using vsg::Event;

const char *const kUsage = R"(usage: vsg [options] <command> [arguments]

commands:
  version                    the program's version
  settings                   every setting and its value in effect
  set <group.key> <value> [<group.key> <value> ...]
                             change settings and write them to the settings file
                             (--set changes one for a single run and writes nothing)
  tools                      the external programs the app runs: where, which version
  probe <file>               a media file's container and streams (FFmpeg's libraries)
  checksum <file>            each track's content as one checksum that does not depend
                             on the file it sits in: the same track in a source and in
                             a merged output has the same value (times are not part of
                             it). The whole file is read once
  tracks <file>              a file's tracks and attachments as mkvmerge reports them,
                             with each track's container delay
  track-list <file>          a file's tracks, each described in one line with ffprobe's
                             details, as the selection dialog lists them (--role)
  jobs <source 1> [<source 2> ...]
                             the jobs these sources give: one for a file; for a folder one
                             for every video in it, with the files of the same name in the
                             other sources' folders ("" for a source not given)
  folders [make]             where the app keeps things (settings, logs, output, work files,
                             OCR lists, fonts, models) and which folders are there; with
                             make, the ones the window makes when it opens are made
  setup <source 1> [<source 2> ...]
                             a job's set-up as its window opens with it: every source's tracks,
                             which sources can give the chapters, and the rows of the job's saved
                             layout when it has one. With --steps <file> the steps of that file
                             are done to it (add a track, tick Default, move a row, ...: a JSON
                             object with a list "steps") and the result is saved as the job's
                             layout. Sources that give several jobs: --job <n>, as jobs lists them
  layout <source 1> [<source 2> ...]
                             the job's saved layout (--job <n> among several)
  layout-states <source 1> [<source 2> ...]
                             which of the jobs these sources give have a layout
  layout-paste <source 1> [<source 2> ...]
                             inside a batch (sources that are folders): the layout of job
                             --from <n> made the layout of every other job, or of those in
                             --to <n,n,...>; a job whose tracks are not the same, track for track,
                             is skipped
  layout-remove <source 1> [<source 2> ...]
                             the layouts of the jobs these sources give, removed
  layout-clear               every layout removed
  fonts [<folder>]           the fonts of the user's fonts folder (or of the folder given), each
                             with its names, and the list the style editor's Fonts panel offers
                             of them for a style's replacement
  fonts tidy [<folder>]      the fonts folder as a library: a folder for each family, each file
                             named after its font, a font there in several versions with the
                             version in its name (newest first), the files that are there twice.
                             Shows what it would do; --apply moves the fonts to their places,
                             --delete-duplicates also removes the files that are there twice
  fonts add <file or folder> [...]
                             fonts put into the library: one it has not is copied to its place,
                             another version of one it has is kept beside it, one it has (the
                             same bytes, or the same version) is left out. --library <folder>: into
                             that folder and not the user's fonts folder
  external-subtitles <file> [<file> ...]
                             subtitle files that are in no source, as a set-up can take them:
                             each one's codec and language (ffprobe); one without a subtitle
                             stream is a warning
  edit-track <file> [<track id>]
                             a subtitle track made ready for the style editor: taken out of
                             its file (without an id the file is a subtitle file itself),
                             SubRip made into ASS, the file's fonts taken out; what the editor
                             opens with: the lines, the styles, the script its preview draws.
                             --steps <file>: steps done in the editor (a style's controls set,
                             Reset, font replacements, the filter, a resample, tags stripped,
                             a line's style: a JSON object with a list "steps"); the answer
                             then has the editor's records. --ocr: the file is an image track
                             (VobSub, PGS), read by OCR first (--lang, --answers as for ocr)
                             --folder <folder> to take things out to and keep; without it a
                             folder under the work folder, removed again
  edit-row <source 1> [<source 2> ...]
                             the same for row --row <n> (0 for the first) of the job's saved
                             set-up, as the set-up window's "Style Editor..." does it: which
                             track, which video the preview plays, or why the editor does not
                             open for that row (--job <n> among several; --folder). With
                             --steps <file> the steps are done in the editor, its result is
                             put on the row as OK does, and the layout is saved. An image
                             track with OCR ticked is read by OCR first, in the track's
                             language (--answers <file>: the model's saved answers)
  track-names [add <name> | rename <old> <new> | remove <name> | find <text>]
                             the saved track names (offered for a subtitle track's custom name):
                             the list, or one added, renamed or removed, or those that hold a text
  audio-names [add <name> | rename <old> <new> | remove <name> | find <text>]
                             the same for audio tracks: a list of its own (offered for an audio
                             track's custom name), to tell one release's audio from another's
  favorite-colors [add <name> <colour> | update <id> <name> [<colour>] | remove <id>]
                             the favourite colours (kept for a subtitle style's colours in the
                             style editor): the list, or one added, changed or removed. A colour
                             is #AARRGGBB or #RRGGBB
  ocr-dict                   the OCR dictionary editor on the OCR folder (see folders): what its
                             tabs show (the replacement rules, the user dictionary, the names,
                             Subtitle Edit's files, the word lists). With --steps <file> the
                             steps of that file are done first, as the window's buttons do them
                             (a JSON object with a list "steps": add_rule, update_rule,
                             delete_rule, import_rules, export_rules, reset_rules, add_word,
                             delete_words, import_words, export_words, clear_words, se_type,
                             list_flag, move_list, reset_lists; and "show": which rules, "user",
                             "se" or "all", and the texts of the two word filters)
  romaji [build | rebuild] [<address> ...]
                             the romaji list of the OCR folder (Japanese words in Latin letters,
                             which an OCR run then does not report as unknown): how many words
                             it has and whether the JMdict dictionary it is made from is in the
                             folder. build: the list is made from that file (JMdict_e.gz), which
                             is fetched first when it is not there. rebuild: the file is fetched
                             anew, then the list made. The addresses: where to fetch it from
                             instead of the JMdict project's servers
  models [verify | fetch] [<model> ...]
                             the models the app uses and does not carry (ocr, frame-match,
                             separation, speech) and the romaji list (romaji): what of each is on the
                             machine. verify: every file hashed and held against its checksum.
                             fetch: what is missing is fetched into the app's folders (see
                             folders), of the models named or of all; a large file goes on from
                             where an earlier fetch stopped, and a file that is not the one the
                             list names is not kept. --model-list <file>: a list of one's own
                             (JSON) in place of the app's
  fetch <address> <file>     a file fetched from an http or https address: its size and SHA-256.
                             An https server is checked against the machine's certificate list
                             (or the file the environment variable SSL_CERT_FILE names)
  analyze <source 1> <source 2> [<source 3> ...]
                             a job's first step for the jobs these sources give (see jobs): the
                             delay of every other source against Source 1, by their audio (or by
                             their pictures when the method set is VideoDiff). Each job gets a
                             folder under the output folder and its own log there. Nothing is
                             extracted or merged
  merge <source 1> [<source 2> ...]
                             the whole job for the jobs these sources give, each by its saved
                             layout (see setup): the analysis, the tracks taken out, the audio
                             made ready, the subtitle tracks worked on (text tracks; image
                             tracks read by OCR or moved in the app), the chapters, the fonts,
                             mkvmerge, the final audit; the output goes into the job's folder
                             under Source 1's file name. A merged batch's logs are zipped
                             (log.archive_logs). With analysis.stepping_enabled a source
                             whose delay changes at a few places is put right (the plan,
                             "Stepping correction"; `vsg stepping ...` runs its parts alone).
                             --stop-after <step> ends every job after that step (extract,
                             audio, subtitles, chapters, attachments, plan) and keeps its work
                             folder, so that what the step left can be looked at
  extract <file> <folder>    extract tracks into a folder (--role, --tracks)
  attachments <file> <folder>
                             extract the font attachments into a folder (--role)
  mux-options <plan>         mkvmerge's arguments for a merge plan (a JSON file)
  audio-delay <ms> <rate> [<video end ns>]
                             how a delay is put into audio of that sample rate, to
                             the sample: silence added or samples cut, the edit plan
  audio-frames <family> <file>
                             the packets mkvmerge will make of a raw audio file (family:
                             ac3, truehd, dts, aac, mpa), and what keeps it from being cut
  audio-opus <file>          an Ogg Opus file: packets, pre-skip, where it ends, length
  audio-cut <kind> <ms> <file> <out> [<video end ns>]
                             cut an extracted track that keeps its codec, for a delay and
                             a video end: whole frames, or samples of WAV and Opus. kind:
                             ac3, truehd, dts, aac, mpa, pcm, opus, or a codec id (A_EAC3).
                             <out> is written only when something is cut (--remove-dialnorm)
  audio-finish <file> <ms> <out.flac> [<video end ns>]
                             make a FLAC of an audio track with the delay put into its
                             samples (silence added or samples cut), cut at the video's
                             end, and check it against the source
  decode <file> [<stream>]   decode an audio stream as the correlation gets it (mono,
                             32-bit floats, 48 kHz): how many samples, their checksum
  correlate <file> <other file>
                             the delay of the second file's audio against the first's:
                             both decoded and filtered, windows across the file correlated
                             on the GPU, one delay chosen (the analysis settings;
                             --ref-track, --tgt-track, --role, --separate)
  stepping zones <data file>
                             stepping correction, part by part, on what correlate kept of a
                             source whose delay changes at a few places (--stepping-data).
                             zones: the stretches of Source 1's time in which the delay changes,
                             one between every two neighbouring groups of delays (--groups to
                             take only some; --chapters-of <file>: a small group left out is
                             given back when it lies at one of that file's chapter marks)
  stepping cuts <data file> <source file> [<cuts file>]
                             cuts: the place to cut in each of those stretches, found in the
                             source's own audio: a silence long enough for the correction (20 ms
                             windows under -70 dB; -50 dB for a correction under 200 ms), the
                             cut at its start, moved to the nearest zero crossing; without any
                             silence the middle of the stretch. Reported with it: a sudden loud
                             moment near the place, a silence too short, another audio track of
                             the file that is not quiet there. The stretches are made with the
                             source file's own chapter marks. --tgt-track: which audio stream is
                             decoded (default: the one the analysis was kept for); --groups;
                             --snap-to <Source 1's file>: a cut is moved to a keyframe of that
                             video when it stays inside the silence. When the source file has
                             video the scene detection reads (progressive H.264, H.265, AV1,
                             VP9), its scene cuts and black frames are looked for too, and a cut
                             is put where one meets the silence (the video's frame index is kept
                             in the work folder). When the speech model is on the machine
                             (models fetch speech), every audio track is asked whether anyone is
                             speaking where a cut falls; that is said, and the cut stays. The
                             places are written to <cuts file> for edits
  stepping refine <cuts file> <Source 1's file> <source file> [<cuts file to write>]
                             refine: the places of a cuts file made exact by the two videos'
                             pictures (frame refinement): five seconds of the source's frames on
                             either side of a place are matched against Source 1's, the frames
                             between are sorted into before and after the seam, and the first
                             after it is the place, when its time lies in the place's silence.
                             Only for two progressive videos of one frame rate, neither
                             MPEG-1/2; a place it cannot make sure of keeps the audio's time.
                             The pictures are compared on the GPU (pHash)
  stepping seams <data file> <Source 1's file> <source file>
                             seams: where the delay really changes at each step, found in the
                             audio millisecond by millisecond: the 10 ms round each are held
                             against Source 1's at the delay before the step and at the delay
                             after it; quiet audio says nothing. Given for each: up to where the
                             source is surely at the delay before, from where surely at the
                             delay after, and how much of what lies between is quiet
                             (--ref-track, --tgt-track, --groups). When both files have video
                             that can be matched frame for frame (progressive H.264, H.265,
                             AV1, VP9), the frames of both from 8 s before each seam to 8 s
                             after it are lined up as sequences of pictures: which frames
                             either has alone (told as runs of one picture), where the same
                             sequence goes on, and whether that is the audio's step
  stepping place <data file> <Source 1's file> <source file> [<cuts file>]
                             place: where in each seam the correction's edit goes: a place that
                             is quiet (10 ms under -70 dB) in every track that gets the edit:
                             --tracks <n,n,...>, audio streams of the source file (0 is the
                             first), or every audio track of it. The seam itself is found on
                             the track the analysis measured (--tgt-track). Silence is put in at the middle of the longest such stretch;
                             audio is taken out where both ends of what goes lie in quiet. A
                             seam with no such place is not placed, and each track's quietest
                             level there is said. The places are written to <cuts file>
  stepping verify <cuts file> <Source 1's file> <source file>
                             verify: every cut checked against Source 1's audio: a second of the
                             source 5, 3 and 1 s before a cut must line up with Source 1 at the
                             delay before it, and after it at the delay after it (--ref-track,
                             --tgt-track: which audio stream of each file). What does not line
                             up is said; nothing fails for it
  stepping trial <data file> <cuts file> <Source 1's file> <source file> [<match %> [<windows %>]]
                             trial: the source's audio with the cuts' edits made (one channel),
                             correlated against Source 1 window by window as the analysis does,
                             on the GPU. The correction passes when enough of the windows match
                             (a window counts from <match %> on, 85 when not given; <windows %>
                             of them are needed, 90 when not given), their median delay is
                             within 20 ms of 0 and they scatter by 15 ms at most. --keep <file>:
                             the trial track is left there (a FLAC)
  stepping edits <data file> <cuts file> <rate> [<start offset ms>]
                             edits: the edit list for the places to cut that a file names
                             ({"cuts": [{"src2_time_s": 601.5, "delay_after_ms": 1159.9}, ...]},
                             in the source's own time) and what it makes of samples at that
                             rate: silence put in, samples cut, the edit plan
  videodiff <file> <other file>
                             the delay of the second file's video against the first's,
                             from the pictures: frames of both matched by fingerprint
  picture-map <source 1> <other file> [<folder>]
                             experimental. For an interlaced or telecined Source 1 (a DVD, a
                             1080i disc): on which half of which stored frame every frame of
                             the other file's video begins. Both videos are read through
                             twice and held against each other picture by picture (GPU),
                             then the other's frames are crossed off in order. With a
                             folder, the map is written there (picture_map.json)
  picture-map-apply <map file> <subtitle file> <out file>
                             experimental. A subtitle file of the other release (.ass, .srt)
                             put on Source 1 by a map that picture-map wrote: only its lines'
                             times change, each written inside the half of the frame its
                             picture begins on. Written as <out file>'s ending says, with a
                             report of every line beside it (<out file>.report.json)
  sub-info <file>            a subtitle file (.ass, .ssa, .srt, .vtt): the encoding it was read
                             with, its lines, styles and sections, what looks wrong
  sub-convert <file> <out>   read a subtitle file and write it again as <out>'s ending
                             says (.ass, .ssa, .srt); --rounding for its times
  video-props <video> [<other video>]
                             what a video is: frame rate, interlaced or soft-telecined,
                             a DVD or not (ffprobe, and mediainfo when installed); with a
                             second video, how the two compare
  sub-frame <video> <subtitle file> <out.png>
                             one frame of the video with the subtitles drawn on it, as the style
                             editor's preview shows it: --frame <n>, or --time <ms> (the frame on
                             screen then), or --start <ms> (the first frame from that time on: where
                             a line that starts then is first seen); --play-from <n> to reach it
                             by playing from that frame (a line keeps the place it was given
                             while it stays on screen); --fonts <folder> for fonts beside the
                             machine's own, --font-file <file> for a single font file (may be
                             given more than once). The video's frame index is kept in the
                             work folder
  frame-table <video> <index folder>
                             the real time of every frame, from the video's ffms2 index
                             (kept in the folder): a first frame not at 0, holes, and
                             whether a constant frame rate gives the same times
  video-verify <source video> <target video> <index folder>
                             how far the source's pictures are from the target's, in whole
                             frames: the delay for the source's subtitles (video-verified
                             sync; the video_verified settings; --delay the audio delay,
                             --global-shift the shift in it, --role the source's name,
                             --report-folder for a report of every place's scores)
  ocr <track> [<out>]        an image subtitle track (.idx with its .sub, or .sup) read into
                             text by the OCR model (the ocr settings): <out> the subtitle
                             file to write (.ass, .srt); --track-json the track with everything
                             OCR knows of each line; --lang its language (eng); --logs-folder
                             for the report, --debug-folder for the debug folder;
                             --save-answers what the model said, --answers such a file to
                             read from instead of asking the model
  tool-run <program> [arguments]
                             run a program through the tool runner, logged as the app logs tools
  gpu-info                   start the GPU worker and report what it finds

options:
  --json                     one JSON record per event instead of text
  --config <file>            the settings file (default: .config/vsg.toml next to the programs)
  --log <file>               this run's log lines and results into this file too (added to its end)
  --set group.key=value      a setting for this run only; may be given more than once
  --frame <n>, --time <ms>, --start <ms>, --play-from <n>, --fonts <folder>
                             sub-frame: which frame, played to from which, and a folder of fonts
  --row <n>                  edit-row: the row of the set-up, 0 for the first
  --folder <folder>          edit-track, edit-row: where the track and the fonts are taken out to
                             and kept (default: a folder under the work folder, removed again)
  --role <name>              track-list, extract, attachments: the source the file is
                             ("Source 1", the default); correlate: the second file's
                             name in the log ("Source 2")
  --tracks <id,id,...>       extract: only these track ids (default: every track); stepping
                             place: the audio streams that get the edit
  --ref-track <n>            correlate: which audio stream of the first file (0, the
                             default, is its first)
  --tgt-track <n>            correlate: which audio stream of the second file
  --stepping-data <file>     correlate: when the delays come in steps, keep every window's
                             result and the groups of delays in this file, for stepping
  --groups <id,id,...>       stepping zones: only these groups of delays (default: all)
  --chapters-of <file>       stepping zones: the media file whose chapter marks are used
  --snap-to <video>          stepping cuts: Source 1's file, whose keyframes a cut may be moved to
  --keep <file>              stepping trial: where the trial track is left
  --separate                 correlate: first keep only the voices of both tracks, or
                             everything but them, as analysis.source_separation_mode says
                             (nothing is separated while that setting is "none")
  --rounding <how>           sub-convert: floor (the default), round or ceil: how a time
                             becomes centiseconds (ASS) or milliseconds (SRT)
  --delay <ms>               sub-convert: move every line by this many milliseconds first
  --rescale <W>x<H>          sub-convert: move the script onto a video of this stored size
                             (positions, sizes, clips and drawings with it); with
  --target-sar <a>:<b>       the shape of that video's pixels (1:1 when not given),
  --source-dar <a>:<b>       the display aspect of the video the script was made for and
  --source-size <W>x<H>      that video's stored size, when they are known
  --font-scale <x>           sub-convert: every style's font size times this (0.1 to 10)
  --frames-of <video>        sub-convert: the video the lines are shown on; its real frame
  --index-folder <folder>    times (its index kept in the folder) keep every line on its
                             frame when the times are rounded
  --remove-dialnorm          audio-cut: also set AC-3 / E-AC-3 dialogue normalisation to none
  --lang <code>              ocr: the track's language (eng, the default)
  --track-json <file>        ocr: also write the track with everything OCR knows of each line
  --logs-folder <folder>     ocr: where the report goes (default: beside the track)
  --debug-folder <folder>    ocr: where the debug folder is made (default: the logs folder)
  --save-answers <file>      ocr: write what the model said for every subtitle
  --answers <file>           ocr: read from such a file; the model is not started
  -v, --verbose              detail lines too
  -h, --help                 this text

Options come before the command; everything after tool-run's program is passed to it.
)";

json to_json(const vsg::EventLog &e) {
    return {{"event", "log"},
            {"level", vsg::level_name(e.line.level)},
            {"code", vsg::number(e.line.code)},
            {"source", e.line.source},
            {"text", e.line.text},
            {"heading", e.line.heading}};
}

json to_json(const vsg::EventProgress &e) {
    return {{"event", "progress"}, {"task", e.task}, {"done", e.done}};
}

json to_json(const vsg::EventSetting &e) {
    return {{"event", "setting"},
            {"name", e.name},
            {"kind", e.kind},
            {"value", e.value},
            {"default", e.default_value},
            {"choices", e.choices},
            {"help", e.help},
            {"changed", e.changed},
            {"range", e.least.empty() && e.most.empty() ? json(nullptr) : json::array({e.least, e.most})}};
}

json to_json(const vsg::EventTool &e) {
    return {{"event", "tool"},           {"name", e.tool.name},   {"path", e.tool.path},
            {"version", e.tool.version}, {"found", e.tool.found}, {"bundled", e.tool.bundled}};
}

json to_json(const vsg::EventTrackContent &e) {
    json tracks = json::array();
    for (const vsg::media::TrackContent &t : e.tracks)
        tracks.push_back({{"stream", t.stream},
                          {"kind", t.kind},
                          {"codec", t.codec},
                          {"form", t.form},
                          {"digest", t.digest},
                          {"bytes", t.bytes},
                          {"units", t.units},
                          {"odd", t.odd},
                          {"odd_why", t.odd_why}});
    return {{"event", "track_content"}, {"path", e.path}, {"tracks", std::move(tracks)}};
}

json to_json(const vsg::EventFile &e) {
    json streams = json::array();
    for (const vsg::media::StreamInfo &s : e.file.streams) {
        json j = {{"index", s.index},  {"kind", vsg::media::kind_name(s.kind)},
                  {"codec", s.codec},  {"language", s.language},
                  {"title", s.title},  {"default", s.is_default},
                  {"forced", s.forced}};
        if (s.kind == vsg::media::StreamKind::Video) {
            j["width"] = s.width;
            j["height"] = s.height;
            // An exact fraction, never a decimal.
            j["frame_rate"] = {{"num", s.frame_rate.num()}, {"den", s.frame_rate.den()}};
        }
        if (s.kind == vsg::media::StreamKind::Audio) {
            j["channels"] = s.channels;
            j["sample_rate"] = s.sample_rate;
        }
        streams.push_back(std::move(j));
    }
    json out = {{"event", "file"}, {"path", e.file.path}, {"format", e.file.format}, {"streams", std::move(streams)}};
    out["duration_ns"] = e.file.duration ? json(e.file.duration->value) : json(nullptr);
    return out;
}

json to_json(const vsg::EventGpu &e) {
    return {{"event", "gpu"},
            {"torch_version", e.torch_version},
            {"available", e.available},
            {"device_count", e.device_count},
            {"visible_devices", e.visible_devices},
            {"self_check_error", e.self_check_error}};
}

json to_json(const vsg::EventMuxOptions &e) {
    json delays = json::array();
    for (const vsg::mux::TrackDelay &d : e.options.track_delays) {
        json j = {{"index", d.index},
                  {"source", d.source},
                  {"type", vsg::mux::track_type_name(d.type)},
                  {"track_id", d.track_id},
                  {"delay_ms", d.delay.value},
                  {"reason", d.reason},
                  {"stepping_adjusted", d.stepping_adjusted},
                  {"frame_adjusted", d.frame_adjusted}};
        j["raw_delay_available_ms"] = d.raw_delay_available_ms ? json(*d.raw_delay_available_ms) : json(nullptr);
        j["sync_key"] = d.sync_key ? json(*d.sync_key) : json(nullptr);
        delays.push_back(std::move(j));
    }
    return {{"event", "mux_options"},
            {"tokens", e.options.tokens},
            {"options_file", e.options_file},
            {"track_delays", std::move(delays)}};
}

json to_json(const vsg::EventAudioDelay &e) {
    return {{"event", "audio_delay"},
            {"delay_ms", e.delay_ms},
            {"delay_ns", e.bake.delay.value},
            {"rate", e.bake.rate},
            {"samples", e.bake.samples.value},
            {"silence_added", e.bake.silence_added().value},
            {"trimmed_start", e.bake.trimmed_start().value},
            {"residual_ns", e.bake.residual_ns()},
            {"video_end_ns", e.video_end ? json(e.video_end->value) : json(nullptr)},
            {"max_output_samples", e.max_output_samples ? json(e.max_output_samples->value) : json(nullptr)},
            {"plan", e.plan}};
}

json to_json(const vsg::EventSteppingZones &e) {
    json zones = json::array();
    for (const vsg::stepping::TransitionZone &z : e.zones)
        zones.push_back({{"ref_start_s", z.ref_start_s},
                         {"ref_end_s", z.ref_end_s},
                         {"delay_before_ms", z.delay_before_ms},
                         {"delay_after_ms", z.delay_after_ms},
                         {"correction_ms", z.correction_ms}});
    return {{"event", "stepping_zones"},
            {"data_file", e.data_file},
            {"source_key", e.source_key},
            {"track_id", e.track_id},
            {"windows", e.windows},
            {"clusters", e.clusters},
            {"noise_points", e.noise_points},
            {"valid_clusters", e.valid_clusters},
            {"chapter_times", e.chapter_times ? json(*e.chapter_times) : json(nullptr)},
            {"zones", std::move(zones)}};
}

json to_json(const vsg::EventSteppingCuts &e) {
    const auto named = [](const std::vector<std::pair<std::string, double>> &levels) {
        json out = json::array();
        for (const auto &[label, db] : levels) out.push_back(json::array({label, db}));
        return out;
    };
    json zones = json::array(), points = json::array();
    for (const vsg::stepping::TransitionZone &z : e.zones)
        zones.push_back({{"ref_start_s", z.ref_start_s},
                         {"ref_end_s", z.ref_end_s},
                         {"delay_before_ms", z.delay_before_ms},
                         {"delay_after_ms", z.delay_after_ms},
                         {"correction_ms", z.correction_ms}});
    for (const vsg::stepping::SplicePoint &p : e.points) {
        json silence = nullptr, residual = nullptr, tracks = json::array();
        for (const vsg::stepping::TrackValidation &t : p.boundary.track_validations)
            tracks.push_back({{"track", t.track_name}, {"db", t.db}, {"speech", t.is_speech}, {"status", t.status}});
        if (p.silence_zone)
            silence = {{"start_s", p.silence_zone->start_s},
                       {"end_s", p.silence_zone->end_s},
                       {"center_s", p.silence_zone->center_s},
                       {"avg_db", p.silence_zone->avg_db},
                       {"duration_ms", p.silence_zone->duration_ms}};
        if (p.multitrack_residual) {
            const vsg::stepping::MultitrackResidual &r = *p.multitrack_residual;
            residual = {{"loudest_track", r.loudest_track},
                        {"loudest_db", r.loudest_db},
                        {"per_track_db_at_splice", named(r.per_track_db_at_splice)},
                        {"best_alternative_t_s", r.best_alternative_t_s},
                        {"best_alternative_worst_db", r.best_alternative_worst_db},
                        {"best_alternative_per_track_db", named(r.best_alternative_per_track_db)},
                        {"shift_ms_would_be", r.shift_ms_would_be},
                        {"improvement_db_would_be", r.improvement_db_would_be}};
        }
        points.push_back(
            {{"ref_time_s", p.ref_time_s},
             {"src2_time_s", p.src2_time_s},
             {"delay_before_ms", p.delay_before_ms},
             {"delay_after_ms", p.delay_after_ms},
             {"correction_ms", p.correction_ms},
             {"silence", std::move(silence)},
             {"score", p.boundary.score},
             {"near_transient", p.boundary.near_transient},
             {"zone_overflow_ms", p.boundary.zone_overflow_ms},
             {"video", p.boundary.video_scene ? json{{"cuts", p.boundary.video_scene->cuts.size()},
                                                     {"black_zones", p.boundary.video_scene->black_zones.size()}}
                                              : json(nullptr)},
             {"overlap_start_s", p.boundary.overlap_start_s ? json(*p.boundary.overlap_start_s) : json(nullptr)},
             {"overlap_end_s", p.boundary.overlap_end_s ? json(*p.boundary.overlap_end_s) : json(nullptr)},
             {"overlap_dur_ms", p.boundary.overlap_dur_ms},
             {"tracks", std::move(tracks)},
             {"overlaps_speech", p.boundary.overlaps_speech},
             {"video_snapped", p.video_snapped},
             {"video_snap_offset_s", p.video_snap_offset_s},
             {"multitrack_residual", std::move(residual)}});
    }
    return {{"event", "stepping_cuts"},     {"data_file", e.data_file},
            {"media_file", e.media_file},   {"track", e.track},
            {"sample_rate", e.sample_rate}, {"samples", e.samples.value},
            {"tracks", e.tracks},           {"zones", std::move(zones)},
            {"points", std::move(points)},  {"cuts_file", e.cuts_file.empty() ? json(nullptr) : json(e.cuts_file)}};
}

json to_json(const vsg::EventSteppingRefine &e) {
    const auto whole = [](const std::optional<int64_t> &v) { return v ? json(*v) : json(nullptr); };
    json points = json::array();
    for (const vsg::stepping::SplicePoint &p : e.points) {
        json refinement = nullptr;
        if (p.frame_refinement) {
            const vsg::stepping::FrameRefinementResult &r = *p.frame_refinement;
            refinement = {{"mode", r.mode},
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
        points.push_back({{"src2_time_s", p.src2_time_s},
                          {"ref_time_s", p.ref_time_s},
                          {"delay_before_ms", p.delay_before_ms},
                          {"delay_after_ms", p.delay_after_ms},
                          {"correction_ms", p.correction_ms},
                          {"frame_refinement", std::move(refinement)}});
    }
    return {{"event", "stepping_refine"},  {"cuts_file", e.cuts_file},
            {"src1_video", e.src1_video},  {"src2_video", e.src2_video},
            {"points", std::move(points)}, {"written", e.written.empty() ? json(nullptr) : json(e.written)}};
}

json to_json(const vsg::EventSteppingSeams &e) {
    json seams = json::array();
    for (const vsg::stepping::Seam &s : e.seams)
        seams.push_back({{"index", s.index},
                         {"delay_before_ms", s.delay_before_ms},
                         {"delay_after_ms", s.delay_after_ms},
                         {"found", s.found},
                         {"reason", s.reason},
                         {"before_end_s", s.before_end_s},
                         {"after_start_s", s.after_start_s},
                         {"quiet_ms", s.quiet_ms},
                         {"loudest_db", s.loudest_db},
                         {"stray", s.stray}});
    json pictures = json::array();
    const auto runs = [](const std::vector<vsg::stepping::PictureRun> &rs) {
        json out = json::array();
        for (const vsg::stepping::PictureRun &r : rs)
            out.push_back({{"first", r.first}, {"length", r.length}, {"brightness", r.brightness}});
        return out;
    };
    for (const vsg::EventSteppingSeams::Pictures &p : e.pictures) {
        json differences = json::array();
        for (const vsg::stepping::SequenceDifference &d : p.found.differences)
            differences.push_back({{"ref_alone", d.ref_alone},
                                   {"src_alone", d.src_alone},
                                   {"ref_resumes", d.ref_resumes},
                                   {"src_resumes", d.src_resumes},
                                   {"ref_runs", runs(d.ref_runs)},
                                   {"src_runs", runs(d.src_runs)}});
        pictures.push_back({{"done", p.done},
                            {"reason", p.reason},
                            {"expected", p.expected},
                            {"net", p.found.net()},
                            {"agrees", p.agrees},
                            {"ref_first", p.ref_first},
                            {"ref_frames", p.ref_frames},
                            {"src_first", p.src_first},
                            {"src_frames", p.src_frames},
                            {"paired", p.found.paired},
                            {"same", p.found.same},
                            {"noise", p.found.noise},
                            {"differences", std::move(differences)}});
    }
    return {{"event", "stepping_seams"},      {"data_file", e.data_file}, {"src1_file", e.src1_file},
            {"src2_file", e.src2_file},       {"track", e.track},         {"seams", std::move(seams)},
            {"pictures", std::move(pictures)}};
}

json to_json(const vsg::EventSteppingPlace &e) {
    json placements = json::array();
    for (const vsg::stepping::Placement &p : e.placements) {
        json quietest = json::object();
        for (const auto &[label, db] : p.quietest_db) quietest[label] = db;
        placements.push_back({{"index", p.index},
                              {"placed", p.placed},
                              {"reason", p.reason},
                              {"src_time_s", p.src_time_s},
                              {"correction_ms", p.correction_ms},
                              {"quiet_from_s", p.quiet_from_s},
                              {"quiet_to_s", p.quiet_to_s},
                              {"quietest_db", std::move(quietest)}});
    }
    return {{"event", "stepping_place"}, {"data_file", e.data_file}, {"src1_file", e.src1_file},
            {"src2_file", e.src2_file},  {"tracks", e.tracks},       {"placements", std::move(placements)},
            {"written", e.written}};
}

json to_json(const vsg::EventSteppingVerify &e) {
    json issues = json::array(), notes = json::array();
    for (const vsg::stepping::SpliceIssue &issue : e.issues)
        issues.push_back({{"transition_index", issue.transition_index},
                          {"src2_time_s", issue.src2_time_s},
                          {"before_failures", issue.before_failures},
                          {"after_failures", issue.after_failures},
                          {"details", issue.details}});
    for (const vsg::stepping::QualityNote &note : e.notes)
        notes.push_back({{"issue_type", note.issue_type}, {"severity", note.severity}, {"message", note.message}});
    return {{"event", "stepping_verify"},
            {"cuts_file", e.cuts_file},
            {"src1_file", e.src1_file},
            {"src2_file", e.src2_file},
            {"sample_rate", e.sample_rate},
            {"checked", e.checked},
            {"cuts", e.cuts},
            {"issues", std::move(issues)},
            {"notes", std::move(notes)}};
}

json to_json(const vsg::EventSteppingTrial &e) {
    json segments = json::array();
    for (const vsg::stepping::Segment &s : e.segments)
        segments.push_back({{"start_s", s.start_s}, {"delay_ms", s.delay.value}, {"delay_raw", s.delay_raw}});
    return {{"event", "stepping_trial"},
            {"data_file", e.data_file},
            {"cuts_file", e.cuts_file},
            {"src1_file", e.src1_file},
            {"src2_file", e.src2_file},
            {"segments", std::move(segments)},
            {"sample_rate", e.sample_rate},
            {"samples", e.samples.value},
            {"track", e.track.empty() ? json(nullptr) : json(e.track)},
            {"qa_threshold", e.qa_threshold},
            {"qa_min_accepted_pct", e.qa_min_accepted_pct},
            {"passed", e.outcome.passed},
            {"reason", e.outcome.reason},
            {"accepted", e.outcome.accepted},
            {"total", e.outcome.total},
            {"median_delay", e.outcome.median_delay},
            {"std_dev", e.outcome.std_dev}};
}

json to_json(const vsg::EventSteppingEdits &e) {
    json segments = json::array(), ops = json::array(), ignored = json::array();
    for (const vsg::stepping::Segment &s : e.segments)
        segments.push_back(
            {{"start_s", s.start_s}, {"end_s", s.end_s}, {"delay_ms", s.delay.value}, {"delay_raw", s.delay_raw}});
    // an edit as the reference files write it: ["S", samples] or ["T", start, end or null]
    for (const vsg::audio::EditOp &op : e.edits.ops) {
        if (const auto *silence = std::get_if<vsg::audio::Silence>(&op))
            ops.push_back(json::array({"S", silence->samples.value}));
        else if (const auto &take = std::get<vsg::audio::Take>(op); take.end)
            ops.push_back(json::array({"T", take.start.value, take.end->value}));
        else
            ops.push_back(json::array({"T", take.start.value, nullptr}));
    }
    for (const vsg::stepping::IgnoredStep &s : e.edits.ignored_steps)
        ignored.push_back({{"at_s", s.at_s}, {"step_ms", s.step_ms}});
    return {{"event", "stepping_edits"},
            {"segments", std::move(segments)},
            {"rate", e.rate},
            {"start_offset_ms", e.start_offset_ms},
            {"start_delay_ms", e.edits.start_delay_ms},
            {"start_samples", e.edits.start_samples.value},
            {"ops", std::move(ops)},
            {"ignored_steps", std::move(ignored)},
            {"plan", e.plan}};
}

json to_json(const vsg::EventAudioFrames &e) {
    return {{"event", "audio_frames"},    {"path", e.path},
            {"family", e.family},         {"rate", e.rate},
            {"units", e.units},           {"entry_units", e.entry_units},
            {"samples", e.samples.value}, {"end", e.end},
            {"file_size", e.file_size},   {"problems", e.problems}};
}

json to_json(const vsg::EventAudioOpus &e) {
    return {{"event", "audio_opus"},
            {"path", e.path},
            {"serial", e.serial},
            {"packets", e.packets},
            {"pre_skip", e.pre_skip ? json(e.pre_skip->value) : json(nullptr)},
            {"final_granule", e.final_granule.value},
            {"samples", e.samples ? json(e.samples->value) : json(nullptr)}};
}

json to_json(const vsg::EventAudioCut &e) {
    const vsg::audio::PassthroughCut &c = e.cut;
    return {{"event", "audio_cut"},
            {"source", e.source},
            {"delay_ns", e.delay.value},
            {"video_end_ns", e.video_end ? json(e.video_end->value) : json(nullptr)},
            {"kind", vsg::audio::kind_name(c.kind)},
            {"unit", vsg::audio::unit_name(c.kind)},
            {"rate", c.rate},
            {"sync_ms", c.sync.value},
            {"output", c.output ? json(*c.output) : json(nullptr)},
            {"units_total", c.units_total},
            {"dropped_start", c.dropped_start},
            {"dropped_end", c.dropped_end},
            {"first_kept_ns", c.first_kept.value},
            {"end_overrun_ns", c.end_overrun ? json(c.end_overrun->value) : json(nullptr)},
            {"longest_unit_ns", c.longest_unit.value},
            {"dialnorm_frames", c.dialnorm_frames}};
}

json to_json(const vsg::EventAudioFinish &e) {
    const vsg::audio::FinishResult &r = e.result;
    const vsg::audio::SourceFormat &f = r.format;
    return {{"event", "audio_finish"},
            {"source", e.source},
            {"out", r.out},
            {"delay_ns", e.delay.value},
            {"video_end_ns", e.video_end ? json(e.video_end->value) : json(nullptr)},
            {"codec", f.codec_name},
            {"rate", f.sample_rate},
            {"channels", f.channels},
            {"layout", f.channel_layout ? json(*f.channel_layout) : json(nullptr)},
            {"bits", f.bits},
            {"sample_fmt", f.sample_fmt},
            {"out_bits", f.out_bits()},
            {"requantized", f.requantized()},
            {"native_layout", r.native_layout()},
            {"samples", e.bake.samples.value},
            {"plan", e.plan},
            {"source_samples", r.expected.source_samples.value},
            {"output_samples", r.expected.output_samples.value},
            {"sha256", r.expected.sha256},
            {"tags", r.tags},
            {"encoded", r.check.has_value()},
            {"problems", r.check ? json(r.check->problems) : json(nullptr)},
            {"ok", r.ok()}};
}

json to_json(const vsg::EventDecoded &e) {
    return {{"event", "decoded"},         {"path", e.path},    {"stream", e.stream}, {"rate", e.rate},
            {"samples", e.samples.value}, {"sha256", e.sha256}};
}

// How steady a source's delays were: the record a job's result carries, under the Python app's names.
json stability_json(const vsg::analysis::SyncStability &s) {
    json out;
    out = {{"source", s.source}, {"variance_detected", s.variance_detected}, {"chunk_count", s.chunk_count}};
    if (s.reason) {
        out["reason"] = *s.reason;
    } else {
        out["max_variance_ms"] = s.max_variance_ms;
        if (s.std_dev_ms) {
            out["std_dev_ms"] = *s.std_dev_ms;
            out["mean_delay_ms"] = *s.mean_delay_ms;
            out["min_delay_ms"] = *s.min_delay_ms;
            out["max_delay_ms"] = *s.max_delay_ms;
        }
        out["outlier_count"] = s.outlier_count;
        out["outliers"] = json::array();
        for (const vsg::analysis::StabilityOutlier &o : s.outliers) {
            json one = {{"chunk_index", o.chunk_index}, {"delay_ms", o.delay_ms}, {"deviation_ms", o.deviation_ms}};
            if (o.cluster_id) one["cluster_id"] = *o.cluster_id;
            if (o.time_s) one["time_s"] = *o.time_s;
            out["outliers"].push_back(std::move(one));
        }
        out["cluster_count"] = s.cluster_count;
        out["is_stepping"] = s.is_stepping;
        if (s.is_stepping) {
            out["cluster_issues"] = json::array();
            for (const vsg::analysis::ClusterIssue &issue : s.cluster_issues)
                out["cluster_issues"].push_back({{"cluster_id", issue.cluster_id},
                                                 {"mean_delay", issue.mean_delay},
                                                 {"variance", issue.variance},
                                                 {"outlier_count", issue.outlier_count}});
        }
    }
    return out;
}

json to_json(const vsg::EventCorrelation &e) {
    json methods = json::array();
    for (const vsg::EventCorrelation::MethodRun &run : e.methods) {
        // one row per window: where it is (s), the delay in whole ms, the delay as measured, the confidence
        // (null when it is not a number), accepted
        json windows = json::array();
        for (const vsg::analysis::WindowResult &r : run.results)
            windows.push_back(json::array({r.start_s, r.delay.value, r.raw_delay_ms, r.match_pct, r.accepted}));
        methods.push_back({{"name", run.name}, {"windows", std::move(windows)}});
    }
    json delay = nullptr;
    if (e.delay)
        delay = {{"rounded_ms", e.delay->rounded.value},
                 {"raw_ms", e.delay->raw_ms},
                 {"method", e.delay->selection_method},
                 {"accepted_windows", e.delay->accepted_windows},
                 {"total_windows", e.delay->total_windows}};
    // what the results show
    const vsg::analysis::Diagnosis &d = e.diagnosis;
    json diagnosis = {{"kind", vsg::analysis::diagnosis_name(d.kind)},
                      {"ref_framerate", e.ref_framerate},
                      {"tgt_codec_id", e.tgt_codec_id}};
    if (d.kind == vsg::analysis::DiagnosisKind::PalDrift || d.kind == vsg::analysis::DiagnosisKind::LinearDrift)
        diagnosis["rate"] = d.rate;
    if (d.kind == vsg::analysis::DiagnosisKind::Stepping) {
        json clusters = json::array();
        for (const vsg::analysis::ClusterDiagnostic &c : d.cluster_details)
            clusters.push_back({{"id", c.cluster_id},
                                {"mean_delay_ms", c.mean_delay_ms},
                                {"std_delay_ms", c.std_delay_ms},
                                {"windows", c.chunk_count},
                                {"time_start", c.time_start},
                                {"time_end", c.time_end},
                                {"mean_match_pct", c.mean_match_pct},
                                {"min_match_pct", c.min_match_pct}});
        auto labels = [](const vsg::analysis::ClusterMembers &members) {
            json list = json::array();
            for (const auto &[label, windows] : members) list.push_back(label);
            return list;
        };
        diagnosis["cluster_count"] = d.cluster_count;
        diagnosis["clusters"] = std::move(clusters);
        diagnosis["valid_clusters"] = labels(d.valid_clusters);
        diagnosis["invalid_clusters"] = labels(d.invalid_clusters);
        diagnosis["noise_points"] = d.noise_points.size();
        diagnosis["correction_mode"] = d.correction_mode;
        diagnosis["fallback_mode"] = d.fallback_mode ? json(*d.fallback_mode) : json(nullptr);
    }
    const json stability = e.stability ? stability_json(*e.stability) : json(nullptr);
    json separation = nullptr;
    if (e.separation)
        separation = {{"mode", e.separation->mode}, {"model", e.separation->model}, {"applied", e.separation->applied}};
    return {{"event", "correlation"},
            {"separation", std::move(separation)},
            {"diagnosis", std::move(diagnosis)},
            {"stability", std::move(stability)},
            {"ref", {{"path", e.ref_path}, {"stream", e.ref_stream}, {"samples", e.ref_samples.value}}},
            {"tgt", {{"path", e.tgt_path}, {"stream", e.tgt_stream}, {"samples", e.tgt_samples.value}}},
            {"rate", e.windows.rate},
            {"window_samples", e.windows.window_samples},
            {"hop_samples", e.windows.hop_samples},
            {"scan_start", e.windows.scan_start},
            {"scan_end", e.windows.scan_end},
            {"total_windows", e.windows.total_positions},
            {"silent_windows", e.silent_windows},
            {"device", e.device},
            {"methods", std::move(methods)},
            {"delay_mode", e.delay_mode},
            {"delay", std::move(delay)}};
}

json to_json(const vsg::EventSubtitles &e) {
    return {{"event", "subtitles"},
            {"path", e.path},
            {"format", e.format},
            {"encoding", e.encoding},
            {"encoding_found", e.encoding_found},
            {"detector", e.detector},
            {"has_mark", e.has_mark},
            {"replaced", e.replaced},
            {"dialogue_lines", e.dialogue_lines},
            {"comment_lines", e.comment_lines},
            {"sections", e.sections},
            {"styles", e.styles},
            {"style_counts", e.style_counts},
            {"first_ms", e.first_ms},
            {"last_ms", e.last_ms},
            {"warnings", e.warnings},
            {"written", e.written.empty()
                            ? json(nullptr)
                            : json{{"path", e.written}, {"bytes", e.written_bytes}, {"rounding", e.rounding}}},
            {"delay_ms", e.delay_ms ? json(*e.delay_ms) : json(nullptr)},
            {"operations",
             [&] {
                 json all = json::array();
                 for (const auto &done : e.operations)
                     all.push_back({{"operation", done.operation},
                                    {"summary", done.summary},
                                    {"events", done.events_affected},
                                    {"styles", done.styles_affected}});
                 return all;
             }()},
            {"lines_moved", e.lines_moved},
            {"frame_grid", e.frame_grid.empty() ? json(nullptr) : json(e.frame_grid)},
            {"surgical", e.frame_grid.empty() ? json(nullptr)
                                              : json{{"events", e.surgical.total_events},
                                                     {"starts_adjusted", e.surgical.starts_adjusted},
                                                     {"ends_adjusted", e.surgical.ends_adjusted},
                                                     {"ends_coordinated", e.surgical.ends_coordinated},
                                                     {"durations_preserved", e.surgical.durations_preserved},
                                                     {"durations_changed", e.surgical.durations_changed}}}};
}

json fraction(const std::optional<std::pair<int64_t, int64_t>> &f) {
    return f ? json{f->first, f->second} : json(nullptr);
}
template <class T> json or_null(const std::optional<T> &value) {
    return value ? json(*value) : json(nullptr);
}

json to_json(const vsg::EventVideoProperties &e) {
    const vsg::media::VideoProperties &p = e.props;
    json mediainfo = nullptr;
    if (p.mediainfo)
        mediainfo = {{"fps", or_null(p.mediainfo->fps)},
                     {"fps_mode", or_null(p.mediainfo->fps_mode)},
                     {"scan_type", or_null(p.mediainfo->scan_type)},
                     {"scan_order", or_null(p.mediainfo->scan_order)},
                     {"original_fps", or_null(p.mediainfo->original_fps)},
                     {"codec", or_null(p.mediainfo->codec)}};
    return {{"event", "video_properties"},
            {"path", e.path},
            {"fps", p.fps},
            {"fps_fraction", {p.fps_fraction.first, p.fps_fraction.second}},
            {"original_fps", or_null(p.original_fps)},
            {"original_fps_fraction", fraction(p.original_fps_fraction)},
            {"is_vfr", p.is_vfr},
            {"is_soft_telecine", p.is_soft_telecine},
            {"interlaced", p.interlaced},
            {"field_order", p.field_order},
            {"scan_type", p.scan_type},
            {"content_type", p.content_type},
            {"is_sd", p.is_sd},
            {"is_dvd", p.is_dvd},
            {"duration_ms", p.duration_ms},
            {"frame_count", p.frame_count},
            {"width", p.width},
            {"height", p.height},
            {"detection_source", p.detection_source},
            {"codec_name", or_null(p.codec_name)},
            {"detection_confidence", or_null(p.detection_confidence)},
            {"mediainfo", std::move(mediainfo)},
            {"clock", fraction(e.clock)}};
}

json to_json(const vsg::EventVideoComparison &e) {
    const vsg::media::VideoComparison &r = e.result;
    return {{"event", "video_comparison"},      {"source", e.source_path},
            {"target", e.target_path},          {"strategy", r.strategy},
            {"pair_type", r.pair_type},         {"fps_match", r.fps_match},
            {"fps_ratio", r.fps_ratio},         {"content_type_match", r.content_type_match},
            {"needs_scaling", r.needs_scaling}, {"scale_factor", r.scale_factor},
            {"warnings", r.warnings},           {"detection_confidence", r.detection_confidence}};
}

json to_json(const vsg::EventFonts &e) {
    json fonts = json::array(), choices = json::array();
    for (const vsg::subtitles::FontFile &font : e.fonts)
        fonts.push_back({{"path", font.path},
                         {"family_name", font.names.family_name},
                         {"subfamily", font.names.subfamily},
                         {"full_name", font.names.full_name},
                         {"postscript_name", font.names.postscript_name},
                         {"valid", font.names.is_valid}});
    for (const vsg::subtitles::FontChoice &choice : e.choices)
        choices.push_back({{"shown", choice.shown}, {"path", choice.path}, {"libass_name", choice.libass_name}});
    return {{"event", "fonts"}, {"folder", e.folder}, {"there", e.there}, {"fonts", fonts}, {"choices", choices}};
}

json details_json(const vsg::subtitles::LibraryFont &font) {
    const vsg::subtitles::FontDetails &d = font.details;
    return {{"path", font.path},
            {"sha256", font.sha256},
            {"bytes", font.bytes},
            {"family", d.family},
            {"subfamily", d.subfamily},
            {"typographic_family", d.typographic_family},
            {"typographic_subfamily", d.typographic_subfamily},
            {"postscript_name", d.postscript_name},
            {"version_text", d.version_text},
            {"date", d.date},
            {"glyphs", d.glyphs},
            {"libass_name", font.libass_name},
            {"valid", d.is_valid}};
}

json to_json(const vsg::EventFontLibrary &e) {
    json fonts = json::array(), duplicates = json::array();
    for (const vsg::subtitles::LibraryEntry &font : e.plan.fonts) {
        json one = details_json(font.font);
        one["folder"] = font.folder, one["name"] = font.name, one["place"] = font.place();
        one["style"] = font.style, one["version"] = font.version, one["versions"] = font.versions;
        one["in_place"] = font.in_place;
        fonts.push_back(std::move(one));
    }
    for (const vsg::subtitles::LibraryDuplicate &twice : e.plan.duplicates)
        duplicates.push_back({{"path", twice.path}, {"same_as", twice.same_as}});
    return {{"event", "font_library"}, {"ocr_font", e.ocr_font},   {"folder", e.folder},      {"there", e.there},
            {"fonts", fonts},          {"duplicates", duplicates}, {"unread", e.plan.unread}, {"applied", e.applied},
            {"moved", e.moved},        {"removed", e.removed}};
}

json to_json(const vsg::EventFontsAdded &e) {
    json files = json::array(), renames = json::array();
    for (const vsg::subtitles::LibraryAdded &file : e.addition.files) {
        using enum vsg::subtitles::AddOutcome;
        const char *outcome = file.outcome == Added          ? "added"
                              : file.outcome == NewVersion   ? "new_version"
                              : file.outcome == AlreadyThere ? "already_there"
                              : file.outcome == SameVersion  ? "same_version"
                                                             : "unread";
        files.push_back({{"from", file.from}, {"outcome", outcome}, {"place", file.place}, {"beside", file.beside}});
    }
    for (const vsg::subtitles::LibraryRename &rename : e.addition.renames)
        renames.push_back({{"from", rename.from}, {"place", rename.place}});
    return {
        {"event", "fonts_added"}, {"folder", e.folder}, {"files", files}, {"renames", renames}, {"applied", e.applied}};
}

json to_json(const vsg::EventPreview &e) {
    return {{"event", "preview"}, {"video", e.video}, {"index_file", e.index_file}, {"built", e.built},
            {"frames", e.frames}, {"width", e.width}, {"height", e.height},         {"times_ms", e.times_ms}};
}

json to_json(const vsg::EventPreviewFrame &e) {
    // (the picture itself is the window's: here what it is of)
    return {{"event", "preview_frame"}, {"frame", e.frame},   {"time_ms", e.time_ms}, {"width", e.width},
            {"height", e.height},       {"pieces", e.pieces}, {"bytes", e.rgb.size()}};
}

json to_json(const vsg::EventSubtitleFrame &e) {
    return {{"event", "subtitle_frame"},  {"video", e.video},   {"subtitles", e.subtitles}, {"out", e.out},
            {"index_file", e.index_file}, {"frame", e.frame},   {"frames", e.frames},       {"time_ms", e.time_ms},
            {"width", e.width},           {"height", e.height}, {"pieces", e.pieces}};
}

json to_json(const vsg::EventFrameTable &e) {
    json gaps = json::array(), notes = json::array();
    for (const auto &gap : e.gaps)
        gaps.push_back({{"frame", gap.frame}, {"before_ms", gap.before_ms}, {"after_ms", gap.after_ms}});
    for (const auto &note : e.notes)
        notes.push_back({{"severity", note.warning ? "warning" : "info"}, {"message", note.message}});
    return {{"event", "frame_table"},
            {"path", e.path},
            {"index_file", e.index_file},
            {"built", e.built},
            {"rebuilt", e.rebuilt},
            {"frames", e.frames},
            {"label", e.label},
            {"nominal_frame_ms", e.nominal_frame_ms},
            {"first_ms", e.first_ms},
            {"last_ms", e.last_ms},
            {"regular_max_ms", e.regular_max_ms},
            {"gaps", std::move(gaps)},
            {"clock", fraction(e.clock)},
            {"notes", std::move(notes)}};
}

// A match as the Python app's "details" of it, under its names.
json match_json(const vsg::analysis::FrameMatchResult &m) {
    json d = {{"reason", m.reason},
              {"backend", m.backend},
              {"audio_correlation_ms", m.audio_correlation_ms},
              {"video_offset_ms", m.video_offset_ms},
              {"final_offset_ms", m.final_offset_ms}};
    if (!m.error.empty()) d["error"] = m.error;
    if (m.source_fps) d["source_fps"] = *m.source_fps;
    if (m.target_fps) d["target_fps"] = *m.target_fps;
    if (!m.report_path.empty()) d["report"] = m.report_path;
    if (!m.matched()) return d;
    const auto truth = [](const std::optional<bool> &ok) { return ok ? json(*ok) : json(nullptr); };
    const auto number = [](const std::optional<double> &x) { return x ? json(*x) : json(nullptr); };
    json positions = json::array();
    for (const vsg::analysis::MatchPosition &r : m.positions)
        positions.push_back({{"position_pct", r.position_pct},
                             {"src_start", r.src_start},
                             {"offset_frames", r.offset_frames},
                             {"offset_ms", r.offset_ms},
                             {"index_offset_frames", r.index_offset_frames},
                             {"divergence_frames", r.divergence_frames},
                             {"pts_based", r.pts_based},
                             {"score", r.score},
                             {"matches", r.matches},
                             {"total", r.total},
                             {"gradient", r.gradient},
                             {"time_s", r.time_s}});
    d.update({{"backend_display_name", m.backend_display_name},
              {"frame_offset", m.frame_offset},
              {"confidence", m.confidence},
              {"consensus_count", m.consensus_count},
              {"num_positions", m.num_positions},
              {"mean_score", m.mean_score},
              {"min_score", m.min_score},
              {"mean_gradient", m.mean_gradient},
              {"total_time_s", m.total_time_s},
              {"per_position_results", positions},
              {"pts_correction_applied", m.pts_correction_applied},
              {"src_start_pts_s", m.src_start_pts_s},
              {"tgt_start_pts_s", m.tgt_start_pts_s},
              {"pts_delta_s", m.pts_delta_s},
              {"pts_delta_frames", m.pts_delta_frames},
              {"timeline_src_ok", truth(m.timeline_src.ok)},
              {"timeline_src_missing_slots", m.timeline_src.missing_slots},
              {"timeline_src_first_gap_s", number(m.timeline_src.first_divergence_time_s)},
              {"timeline_tgt_ok", truth(m.timeline_tgt.ok)},
              {"timeline_tgt_missing_slots", m.timeline_tgt.missing_slots},
              {"timeline_tgt_first_gap_s", number(m.timeline_tgt.first_divergence_time_s)},
              {"timeline_correction_applied", m.timeline_correction_applied},
              {"timeline_correction_frames", m.timeline_correction_frames},
              {"timeline_divergence_inconsistent", m.timeline_divergence_inconsistent},
              {"index_consensus_frames", m.index_consensus_frames},
              {"positions_pts_based", m.positions_pts_based}});
    return d;
}

json to_json(const vsg::EventFrameMatch &e) {
    json out = {{"event", "frame_match"},
                {"source", e.source},
                {"target", e.target},
                {"total_delay_ms", e.total_delay_ms},
                {"global_shift_ms", e.global_shift_ms},
                {"match", match_json(e.match)},
                {"cross_match", nullptr},
                {"cross_check", nullptr}};
    if (e.cross_match) out["cross_match"] = match_json(*e.cross_match);
    if (e.cross_check) {
        const vsg::analysis::CrossCheck &c = *e.cross_check;
        out["cross_check"] = {{"backend", c.backend},
                              {"offset_ms", c.offset_ms},
                              {"agreed", c.agreed},
                              {"failed", c.failed},
                              {"failed_reason", c.failed_reason},
                              {"diff_frames", std::isfinite(c.diff_frames) ? json(c.diff_frames) : json(nullptr)},
                              {"tolerance_frames", c.tolerance_frames}};
    }
    return out;
}

json to_json(const vsg::EventOcr &e) {
    return {{"event", "ocr"},
            {"input", e.input},
            {"format", e.format},
            {"output", e.output},
            {"json", e.json_out},
            {"report", e.report_path},
            {"debug_dir", e.debug_dir},
            {"subtitles", e.subtitles},
            {"results", e.results},
            {"events", e.events},
            {"sized_lines", e.sized_lines},
            {"verification", e.verification},
            {"grouping", e.grouping},
            {"average_confidence", e.average_confidence},
            {"total_fixes", e.total_fixes},
            {"unknown_words", e.unknown_words},
            {"seconds", e.seconds},
            {"model_load_seconds", e.model_load_seconds},
            {"replayed", e.replayed}};
}

json to_json(const vsg::EventPictureMap &e) {
    json parts = json::array();
    for (const vsg::EventPictureMap::Part &part : e.parts)
        parts.push_back({{"from_s", part.from_s}, {"distance_ms", part.distance_s * 1000.0}});
    return {{"event", "picture_map"},
            {"source1", e.source1},
            {"other", e.other},
            {"stored_frames", e.stored_frames},
            {"halves", e.halves},
            {"other_frames", e.other_frames},
            {"lay",
             {{"scale_x", e.lay.scale_x},
              {"scale_y", e.lay.scale_y},
              {"shift_x", e.lay.shift_x},
              {"shift_y", e.lay.shift_y},
              {"gain", e.lay.gain},
              {"offset", e.lay.offset},
              {"whole", e.lay.whole},
              {"stills", e.lay.stills}}},
            {"parts", parts},
            {"distance_ms", e.distance_ms},
            {"distances_alike", e.distances_alike},
            {"distance_next_best_more", e.distance_next_best_more},
            {"held_to_distance", e.held_to_distance},
            {"strays_halves", e.strays_halves},
            {"clear_changes", e.clear_changes},
            {"frames_with_two_halves", e.frames_with_two_halves},
            {"map_file", e.map_file}};
}

json to_json(const vsg::EventPictureMapApply &e) {
    json flagged = json::array();
    for (const vsg::EventPictureMapApply::Flagged &line : e.flagged)
        flagged.push_back({{"line", line.line}, {"start_ms", line.start_ms}, {"text", line.text}, {"flags", line.flags}});
    return {{"event", "picture_map_apply"},
            {"map_file", e.map_file},
            {"subtitle", e.subtitle},
            {"out", e.out},
            {"report_file", e.report_file},
            {"lines", e.lines},
            {"not_placed", e.not_placed},
            {"read_back_wrong", e.read_back_wrong},
            {"other_changes", e.other_changes},
            {"on_second_half", e.on_second_half},
            {"flagged", flagged}};
}

json to_json(const vsg::EventVideoDiff &e) {
    const vsg::analysis::VideoDiffResult &r = e.result;
    return {{"event", "videodiff"},
            {"ref", {{"path", e.ref_path}, {"fps", e.ref_fps}, {"frames", r.ref_frames_extracted}}},
            {"tgt", {{"path", e.tgt_path}, {"fps", e.tgt_fps}, {"frames", r.target_frames_extracted}}},
            {"offset_ms", r.offset.value},
            {"raw_offset_ms", r.raw_offset_ms},
            {"matched_frames", r.matched_frames},
            {"inlier_count", r.inlier_count},
            {"inlier_ratio", r.inlier_ratio},
            {"mean_residual_ms", r.mean_residual_ms},
            {"confidence", r.confidence},
            {"speed_drift_detected", r.speed_drift_detected}};
}

json to_json(const vsg::EventTracks &e) {
    json tracks = json::array();
    for (const vsg::media::MkvTrack &t : e.info.tracks) {
        auto maybe = [](const std::optional<int64_t> &v) { return v ? json(*v) : json(nullptr); };
        tracks.push_back({{"id", t.id},
                          {"type", t.type},
                          {"codec", t.codec},
                          {"codec_id", t.codec_id},
                          {"language", t.language},
                          {"track_name", t.track_name},
                          {"default_track", t.default_track},
                          {"forced_track", t.forced_track},
                          {"audio_channels", maybe(t.audio_channels)},
                          {"audio_sampling_frequency", maybe(t.audio_sampling_frequency)},
                          {"audio_bits_per_sample", maybe(t.audio_bits_per_sample)},
                          {"minimum_timestamp_ns", t.minimum_timestamp.value},
                          {"container_delay_ms", t.container_delay.value}});
    }
    json attachments = json::array();
    for (const vsg::media::MkvAttachment &a : e.info.attachments)
        attachments.push_back(
            {{"id", a.id}, {"file_name", a.file_name}, {"content_type", a.content_type}, {"size", a.size}});
    return {{"event", "tracks"},
            {"path", e.path},
            {"file_name", e.info.file_name},
            {"container_type", e.info.container_type},
            {"tracks", std::move(tracks)},
            {"attachments", std::move(attachments)}};
}

json to_json(const vsg::EventFolders &e) {
    json folders = json::array();
    for (const vsg::EventFolders::Row &row : e.folders)
        folders.push_back({{"name", row.folder.name},
                           {"path", row.folder.path},
                           {"use", row.folder.use},
                           {"made_at_start", row.folder.made},
                           {"exists", row.exists}});
    return {{"event", "folders"}, {"settings_file", e.settings_file}, {"folders", std::move(folders)}};
}

json to_json(const vsg::EventLogsArchived &e) {
    return {{"event", "logs_archived"}, {"entry", e.entry}, {"folder", e.folder}, {"zip", e.zip}, {"files", e.files}};
}

json to_json(const vsg::EventJobStarted &e) {
    return {{"event", "job_started"}, {"entry", e.entry}, {"job", e.job},       {"number", e.number},
            {"total", e.total},       {"name", e.name},   {"folder", e.folder}, {"log_file", e.log_file}};
}

json to_json(const vsg::EventJobFinished &e) {
    json delays = json::array();
    for (const vsg::EventJobFinished::SourceDelay &d : e.delays)
        delays.push_back({{"source", d.source}, {"delay_ms", d.delay.value}, {"raw_ms", d.raw_ms}});
    return {{"event", "job_finished"},
            {"entry", e.entry},
            {"job", e.job},
            {"name", e.name},
            {"status", e.status},
            {"reached", e.reached.empty() ? json(nullptr) : json(e.reached)},
            {"output", e.output.empty() ? json(nullptr) : json(e.output)},
            {"flac_conversions", e.flac_conversions},
            {"flac_conversion_skips", e.flac_conversion_skips},
            {"flac_conversion_failures", e.flac_conversion_failures},
            {"error", e.error},
            {"delays", std::move(delays)},
            {"global_shift_ms", e.global_shift.value},
            {"raw_global_shift_ms", e.raw_global_shift_ms},
            {"stepping_sources", e.stepping_sources},
            {"stepping_detected_disabled", e.stepping_detected_disabled},
            {"stepping_detected_separated", e.stepping_detected_separated},
            {"stepping_noted",
             [&e] {
                 json all = json::array();
                 for (const auto &n : e.stepping_noted)
                     all.push_back({{"source", n.source},
                                    {"track_id", n.track_id},
                                    {"subs_only", n.subs_only},
                                    {"valid_clusters", n.valid_clusters},
                                    {"data_file", n.data_file.empty() ? json(nullptr) : json(n.data_file)}});
                 return all;
             }()},
            {"sync_stability",
             [&e] {
                 json all = json::array();
                 for (const vsg::analysis::SyncStability &s : e.sync_stability) all.push_back(stability_json(s));
                 return all;
             }()},
            {"notes", e.notes},
            {"audit",
             [&e] {
                 json issues = json::array();
                 for (const vsg::audit::Issue &issue : e.audit_issues)
                     issues.push_back(
                         {{"check", issue.auditor}, {"severity", issue.severity}, {"message", issue.message}});
                 return json{{"ran", e.audited}, {"issues", std::move(issues)}, {"not_built", e.audit_not_built}};
             }()},
            {"damaged_tracks", e.damaged_tracks},
            {"folder", e.folder},
            {"log_file", e.log_file},
            {"debug_folder", e.debug_folder.empty() ? json(nullptr) : json(e.debug_folder)}};
}

json to_json(const vsg::EventJobs &e) {
    json jobs = json::array();
    for (const vsg::jobs::Job &job : e.jobs) {
        json sources = json::array(); // in order: Source 1 first
        for (const vsg::jobs::Source &s : job.sources) sources.push_back({s.name, s.path});
        jobs.push_back({{"sources", std::move(sources)}});
    }
    return {{"event", "jobs"}, {"batch", e.batch}, {"folder", e.folder}, {"jobs", std::move(jobs)}};
}

json track_list_json(const std::vector<vsg::media::ListedTrack> &list);

json sources_json(const vsg::jobs::Job &job) {
    json sources = json::array(); // in order: Source 1 first
    for (const vsg::jobs::Source &s : job.sources) sources.push_back({s.name, s.path});
    return sources;
}

json source_settings_json(const std::vector<vsg::jobs::SourceSettings> &all) {
    json out = json::array();
    for (const vsg::jobs::SourceSettings &s : all)
        out.push_back(
            {{"source", s.source},
             {"correlation_ref_track", s.correlation_ref_track ? json(*s.correlation_ref_track) : json()},
             {"correlation_source_track", s.correlation_source_track ? json(*s.correlation_source_track) : json()},
             {"use_source_separation", s.use_source_separation}});
    return out;
}

json to_json(const vsg::EventSetup &e) {
    const vsg::jobs::Setup &s = e.setup;
    json tracks = json::array();
    for (const auto &[source, list] : s.tracks)
        tracks.push_back({{"source", source}, {"tracks", track_list_json(list)}});
    json choices = json::array();
    for (const vsg::jobs::ChapterChoice &c : s.chapter_choices)
        choices.push_back({{"source", c.source}, {"usable", c.usable}, {"why_not", c.why_not}, {"probed", c.probed}});
    return {{"event", "setup"},
            {"job_id", e.job_id},
            {"sources", sources_json(e.job)},
            {"listed", vsg::setup::available_sources(s.tracks)},
            {"tracks", std::move(tracks)},
            {"external", track_list_json(s.external)},
            {"rows", json::parse(vsg::setup::rows_text(s.rows))},
            {"attachment_sources", s.attachment_sources},
            {"chapter_source", s.chapter_source},
            {"chapter_choices", std::move(choices)},
            {"source_settings", source_settings_json(s.source_settings)},
            {"from_saved", s.from_saved}};
}

json to_json(const vsg::EventLayout &e) {
    return {{"event", "layout"},
            {"what", e.what},
            {"sources", sources_json(e.job)},
            {"file", e.file},
            {"layout", json::parse(vsg::setup::layout_text(e.layout))},
            {"issues", e.issues}};
}

json to_json(const vsg::EventLayoutStates &e) {
    json jobs = json::array();
    for (const vsg::EventLayoutStates::One &job : e.jobs)
        jobs.push_back({{"job_id", job.job_id},
                        {"name", job.name},
                        {"configured", job.configured},
                        {"issues", job.issues},
                        {"tip", vsg::setup::issues_tip(job.issues)}});
    return {{"event", "layout_states"}, {"jobs", std::move(jobs)}};
}

json to_json(const vsg::EventEditTrack &e) {
    json styles = json::array();
    for (const vsg::subtitles::EditorStyle &shown : e.view.styles) {
        const vsg::subtitles::Style &s = shown.style;
        const auto colour = [](const std::optional<std::string> &c) { return c ? json(*c) : json(nullptr); };
        // the values under the names the Python app gives them (SubtitleStyle.to_dict)
        styles.push_back({{"name", s.name},
                          {"lines", shown.lines},
                          {"values",
                           {{"name", s.name},
                            {"fontname", s.fontname},
                            {"fontsize", s.fontsize},
                            {"primary_color", s.primary_color},
                            {"secondary_color", s.secondary_color},
                            {"outline_color", s.outline_color},
                            {"back_color", s.back_color},
                            {"bold", s.bold},
                            {"italic", s.italic},
                            {"underline", s.underline},
                            {"strike_out", s.strike_out},
                            {"scale_x", s.scale_x},
                            {"scale_y", s.scale_y},
                            {"spacing", s.spacing},
                            {"angle", s.angle},
                            {"border_style", s.border_style},
                            {"outline", s.outline},
                            {"shadow", s.shadow},
                            {"alignment", s.alignment},
                            {"margin_l", s.margin_l},
                            {"margin_r", s.margin_r},
                            {"margin_v", s.margin_v},
                            {"encoding", s.encoding}}},
                          {"qt",
                           {{"primary", colour(shown.primary)},
                            {"secondary", colour(shown.secondary)},
                            {"outline", colour(shown.outline)},
                            {"back", colour(shown.back)}}}});
    }
    json lines = json::array();
    for (const vsg::subtitles::EditorLine &l : e.view.lines)
        lines.push_back({{"number", l.number},
                         {"layer", l.layer},
                         {"start", l.start},
                         {"end", l.end},
                         {"start_ms", l.start_ms},
                         {"end_ms", l.end_ms},
                         {"cps", l.cps.text},
                         {"cps_color", {l.cps.red, l.cps.green, l.cps.blue}},
                         {"cps_tip", l.cps.tip},
                         {"style", l.style},
                         {"actor", l.actor},
                         {"text", l.text},
                         {"comment", l.comment}});
    return {{"event", "edit_track"},
            {"file", e.file},
            {"track", e.track ? json(*e.track) : json(nullptr)},
            {"video", e.video},
            {"folder", e.folder},
            {"kept", e.kept},
            {"edit_file", e.edit_file},
            {"converted", e.converted},
            {"ocr", e.ocr},
            {"fonts_folder", e.fonts_folder},
            {"fonts", e.fonts},
            {"styles", std::move(styles)},
            {"lines", std::move(lines)},
            {"script", e.script},
            {"style_patch", e.style_patch.empty() ? json(nullptr) : json::parse(e.style_patch)},
            {"font_replacements", e.font_replacements.empty() ? json(nullptr) : json::parse(e.font_replacements)},
            {"filter_config", json::parse(e.filter_config)},
            {"script_edits", e.script_edits.empty() ? json(nullptr) : json::parse(e.script_edits)},
            {"preview_fonts", e.preview_fonts},
            {"kept_lines", e.kept_lines},
            {"flagged_lines", e.flagged_lines},
            {"filter_said", e.filter_said},
            {"saved", e.saved}};
}

json to_json(const vsg::EventExternalSubtitles &e) {
    return {{"event", "external_subtitles"}, {"tracks", track_list_json(e.tracks)}};
}

json to_json(const vsg::EventFavoriteColors &e) {
    json colors = json::array();
    for (const vsg::EventFavoriteColors::One &color : e.colors)
        colors.push_back(
            {{"id", color.id}, {"name", color.name}, {"hex", color.hex}, {"menu", color.menu}, {"row", color.row}});
    return {{"event", "favorite_colors"},
            {"file", e.file},
            {"colors", colors},
            {"changed", e.changed},
            {"touched", e.touched.empty() ? json(nullptr) : json(e.touched)}};
}

json romaji_json(const vsg::ocr::RomajiStatus &s) {
    return {{"list_exists", s.list_exists},
            {"words", s.words},
            {"jmdict_cached", s.jmdict_cached},
            {"state", s.state},
            {"status", s.status},
            {"button", s.button},
            {"word_count", s.word_count},
            {"list_path", s.list_path},
            {"cache", s.cache},
            {"validation", s.validation}};
}

json to_json(const vsg::EventFetched &e) {
    return {{"event", "fetched"}, {"url", e.url},     {"final_url", e.final_url},
            {"file", e.file},     {"bytes", e.bytes}, {"sha256", e.sha256}};
}

json to_json(const vsg::EventModels &e) {
    json rows = json::array();
    for (const vsg::EventModels::Row &row : e.rows) {
        json files = json::array();
        for (const vsg::EventModels::File &file : row.files)
            files.push_back({{"name", file.name},
                             {"state", file.state},
                             {"path", file.path},
                             {"url", file.url},
                             {"bytes", file.bytes},
                             {"have", file.have}});
        rows.push_back({{"id", row.id},
                        {"title", row.title},
                        {"use", row.use},
                        {"source", row.source},
                        {"folder", row.folder},
                        {"state", row.state},
                        {"said", row.said},
                        {"size", row.size},
                        {"bytes", row.bytes},
                        {"to_fetch", row.to_fetch},
                        {"files", files}});
    }
    return {{"event", "models"}, {"action", e.action}, {"models", rows}};
}

json to_json(const vsg::EventRomaji &e) {
    return {{"event", "romaji"}, {"folder", e.folder},   {"built", e.built},
            {"ok", e.ok},        {"message", e.message}, {"status", romaji_json(e.status)}};
}

json to_json(const vsg::EventOcrDictionaries &e) {
    json answers = json::array(), rules = json::array(), files = json::array(), lists = json::array();
    for (const auto &step : e.answers) {
        json said = json::array();
        for (const vsg::ocr::DictMessage &m : step)
            said.push_back({{"kind", m.kind}, {"title", m.title}, {"text", m.text}});
        answers.push_back(std::move(said));
    }
    for (const vsg::ocr::RuleRow &row : e.view.rules.rows)
        rules.push_back({{"user", row.user},
                         {"source", row.source},
                         {"pattern", row.pattern},
                         {"replacement", row.replacement},
                         {"type", row.type},
                         {"gated", row.gated},
                         {"description", row.description},
                         {"form",
                          {{"pattern", row.form.pattern},
                           {"replacement", row.form.replacement},
                           {"type", row.form.type ? json(*row.form.type) : json(nullptr)},
                           {"gated", row.form.gated},
                           {"description", row.form.description}}}});
    const auto words = [](const vsg::ocr::WordsView &view, const std::string &filter) {
        return json{{"filter", filter}, {"words", view.words}, {"shown", view.shown}, {"stats", view.stats}};
    };
    for (const vsg::ocr::SeFileRow &file : e.view.se.files)
        files.push_back({{"file", file.file}, {"type", file.type}, {"status", file.status}});
    for (const vsg::ocr::ListRow &row : e.view.lists.rows)
        lists.push_back({{"order", row.order},
                         {"name", row.name},
                         {"source", row.source},
                         {"words", row.words},
                         {"validates", row.validates},
                         {"protects", row.protects},
                         {"accept", row.accept}});
    const vsg::ocr::SeConfig &types = e.view.se.types;
    return {{"event", "ocr_dictionaries"},
            {"folder", e.folder},
            {"answers", answers},
            {"rules", {{"filter", e.view.rules.filter}, {"count", e.view.rules.count}, {"rows", rules}}},
            {"user", words(e.view.user, e.show.user_filter)},
            {"names", words(e.view.names, e.show.names_filter)},
            {"subtitle_edit",
             {{"folder", e.view.se.folder},
              {"types",
               {{"ocr_fix", types.ocr_fix_enabled},
                {"names", types.names_enabled},
                {"no_break", types.no_break_enabled},
                {"spell_words", types.spell_words_enabled},
                {"interjections", types.interjections_enabled},
                {"word_split", types.word_split_enabled}}},
              {"files", files},
              {"stats", e.view.se.stats}}},
            {"romaji", romaji_json(e.view.romaji)},
            {"word_lists", {{"rows", lists}, {"status", e.view.lists.status}}}};
}

json to_json(const vsg::EventJobPlan &e) {
    json delays = json::object(), container = json::object(), items = json::array();
    for (const auto &[source, delay] : e.delays) delays[source] = delay.value;
    for (const auto &[source, tracks] : e.container_delays) {
        json of_source = json::object();
        for (const auto &[id, delay] : tracks) of_source[std::to_string(id)] = delay.value;
        container[source] = std::move(of_source);
    }
    const auto record = [](const std::string &text) { return text.empty() ? json(nullptr) : json::parse(text); };
    for (const vsg::mux::PlanItem &item : e.items)
        items.push_back(
            {{"source", item.track.source},
             {"id", item.track.id},
             {"type", vsg::mux::track_type_name(item.track.type)},
             {"codec_id", item.track.codec_id},
             {"lang", item.track.lang},
             {"name", item.track.name},
             {"file", item.extracted_path ? json(*item.extracted_path) : json(nullptr)},
             {"original_file", item.original_extracted_path ? json(*item.original_extracted_path) : json(nullptr)},
             {"flac_converted", item.flac_converted},
             {"delay_baked", item.delay_baked},
             {"mux_sync_ms", item.mux_sync ? json(item.mux_sync->value) : json(nullptr)},
             {"dialnorm_removed", item.dialnorm_removed},
             {"keep_dialnorm", item.keep_dialnorm},
             {"container_delay_ms", item.container_delay_ms},
             {"aspect_ratio", item.aspect_ratio.empty() ? json(nullptr) : json(item.aspect_ratio)},
             {"is_default", item.is_default},
             {"is_forced_display", item.is_forced_display},
             {"apply_track_name", item.apply_track_name},
             {"perform_ocr", item.perform_ocr},
             {"convert_to_ass", item.convert_to_ass},
             {"convert_to_flac", item.convert_to_flac},
             {"rescale", item.rescale},
             {"size_multiplier", item.size_multiplier},
             {"style_patch", record(item.style_patch)},
             {"font_replacements", record(item.font_replacements)},
             {"script_edits", record(item.script_edits)},
             {"sync_to", item.sync_to ? json(*item.sync_to) : json(nullptr)},
             {"custom_lang", item.custom_lang},
             {"custom_name", item.custom_name},
             {"is_generated", item.is_generated},
             {"source_track_id", item.source_track_id ? json(*item.source_track_id) : json(nullptr)},
             {"filter_config", record(item.filter_config)},
             {"original_style_list", item.original_style_list},
             {"is_preserved", item.is_preserved},
             {"frame_adjusted", item.frame_adjusted},
             {"stepping_adjusted", item.stepping_adjusted}});
    json audio = json::array();
    for (const vsg::audio::TrackOutcome &r : e.audio_results) {
        json cut = nullptr;
        if (r.cut) {
            const vsg::audio::PassthroughCut &c = *r.cut;
            cut = {{"kind", vsg::audio::kind_name(c.kind)},
                   {"unit", vsg::audio::unit_name(c.kind)},
                   {"rate", c.rate},
                   {"sync_ms", c.sync.value},
                   {"output", c.output ? json(*c.output) : json(nullptr)},
                   {"units_total", c.units_total},
                   {"dropped_start", c.dropped_start},
                   {"dropped_end", c.dropped_end},
                   {"first_kept_ns", c.first_kept.value},
                   {"end_overrun_ns", c.end_overrun ? json(c.end_overrun->value) : json(nullptr)},
                   {"longest_unit_ns", c.longest_unit.value},
                   {"dialnorm_frames", c.dialnorm_frames}};
        }
        audio.push_back({{"label", r.label},
                         {"route", r.route},
                         {"codec_id", r.codec_id},
                         {"ok", r.ok},
                         {"detail", r.detail},
                         {"delay_raw_ms", r.delay_raw_ms ? json(*r.delay_raw_ms) : json(nullptr)},
                         {"mkvmerge_delay_ms", r.mkvmerge_delay ? json(r.mkvmerge_delay->value) : json(nullptr)},
                         {"samples_trimmed_start", r.samples_trimmed_start},
                         {"silence_samples_added", r.silence_samples_added},
                         {"samples_trimmed_end", r.samples_trimmed_end},
                         {"residual_ns", r.residual_ns},
                         {"output_samples", r.output_samples},
                         {"sample_rate", r.sample_rate},
                         {"channels", r.channels},
                         {"channel_layout", r.channel_layout},
                         {"native_layout", r.native_layout},
                         {"problems", r.problems},
                         {"cut", std::move(cut)},
                         {"preserved_original", r.preserved_original}});
    }
    json edls = json::object(), corrected = json::array(), issues = json::array();
    for (const auto &edl : e.stepping_edls) {
        json segments = json::array();
        for (const vsg::stepping::Segment &s : edl.segments)
            segments.push_back(
                {{"start_s", s.start_s}, {"end_s", s.end_s}, {"delay_ms", s.delay.value}, {"delay_raw", s.delay_raw}});
        edls[edl.source] = std::move(segments);
        if (edl.audio) corrected.push_back(edl.source);
    }
    for (const vsg::SteppingIssue &issue : e.stepping_issues)
        issues.push_back({{"source", issue.source},
                          {"issue_type", issue.issue_type},
                          {"severity", issue.severity},
                          {"message", issue.message}});
    return {
        {"event", "job_plan"},
        {"stepping", {{"edls", std::move(edls)}, {"corrected", std::move(corrected)}, {"issues", std::move(issues)}}},
        {"audio_results", std::move(audio)},
        {"flac_conversions", e.flac_conversions},
        {"flac_conversion_skips", e.flac_conversion_skips},
        {"flac_conversion_failures", e.flac_conversion_failures},
        {"passthrough_cut_failures", e.passthrough_cut_failures},
        {"passthrough_warnings", e.passthrough_warnings},
        {"attachments", e.attachments},
        {"tokens", e.tokens},
        {"chapters_xml", e.chapters_xml ? json(*e.chapters_xml) : json(nullptr)},
        {"chapter_source",
         {{"requested", e.chapter_source_requested},
          {"used", e.chapter_source_used},
          {"reason", e.chapter_source_reason}}},
        {"entry", e.entry},
        {"job", e.job},
        {"name", e.name},
        {"step", e.step},
        {"work_folder", e.work_folder},
        {"global_shift_ms", e.global_shift.value},
        {"delays", delays},
        {"container_delays", container},
        {"items", items}};
}

json to_json(const vsg::EventTrackNames &e) {
    return {{"event", "track_names"}, {"file", e.file}, {"names", e.names}, {"changed", e.changed}, {"audio", e.audio}};
}

json to_json(const vsg::EventTrackList &e) {
    return {{"event", "track_list"}, {"tracks", track_list_json(e.tracks)}};
}

json track_list_json(const std::vector<vsg::media::ListedTrack> &list) {
    json tracks = json::array();
    for (const vsg::media::ListedTrack &t : list)
        tracks.push_back({{"source", t.source},
                          {"original_path", t.original_path},
                          {"id", t.id},
                          {"type", t.type},
                          {"codec_id", t.codec_id},
                          {"lang", t.lang},
                          {"name", t.name},
                          // the Python app's record has "" where there is no channel count
                          {"audio_channels", t.audio_channels ? json(*t.audio_channels) : json("")},
                          {"description", t.description}});
    return tracks;
}

json to_json(const vsg::EventExtracted &e) {
    json tracks = json::array();
    for (const vsg::mux::ExtractedTrack &t : e.tracks)
        tracks.push_back({{"id", t.id},
                          {"type", t.type},
                          {"lang", t.lang},
                          {"name", t.name},
                          {"path", t.path},
                          {"codec_id", t.codec_id},
                          {"source", t.source}});
    return {{"event", "extracted"}, {"tracks", std::move(tracks)}};
}

json to_json(const vsg::EventAttachments &e) {
    return {{"event", "attachments"}, {"files", e.files}};
}

json to_json(const vsg::EventToolOutput &e) {
    return {{"event", "tool_output"}, {"output", e.output}};
}

json to_json(const vsg::EventResult &e) {
    return {{"event", "result"}, {"command", e.command}, {"status", vsg::status_name(e.status)}};
}

// One record as one line of plain ASCII: every character outside ASCII is
// written as a \u escape, so no line-ending character of any kind (U+0085,
// U+2028, ...) can appear inside a record and split it for a reader. Bytes
// that are not valid UTF-8 (a file name can hold any) become U+FFFD instead
// of stopping the output.
std::string one_line(const json &record) {
    return record.dump(-1, ' ', true, json::error_handler_t::replace);
}

void print_event(const Event &event, bool as_json) {
    if (as_json) {
        std::cout << one_line(std::visit([](const auto &e) { return to_json(e); }, event)) << '\n' << std::flush;
        return;
    }
    std::string text = vsg::event_text(event);
    if (text.empty()) return;
    // Log lines go to standard error, what was asked for to standard output.
    (std::holds_alternative<vsg::EventLog>(event) ? std::cerr : std::cout) << text << '\n' << std::flush;
}

int usage_error(const std::string &what) {
    std::cerr << "vsg: " << what << "\n\n" << kUsage;
    return 2;
}

} // namespace

// What a command takes after its name.
struct Command {
    const char *name;
    size_t min_args, max_args; // max of SIZE_MAX: any number
    const char *usage;
};

const Command kCommands[] = {
    {"version", 0, 0, "version takes no arguments"},
    {"settings", 0, 0, "settings takes no arguments"},
    {"set", 2, 400, "set takes a setting's name and its value (and more such pairs)"},
    {"tools", 0, 0, "tools takes no arguments"},
    {"gpu-info", 0, 0, "gpu-info takes no arguments"},
    {"probe", 1, 1, "probe takes one file"},
    {"checksum", 1, 1, "checksum takes one file"},
    {"tracks", 1, 1, "tracks takes one file"},
    {"track-list", 1, 1, "track-list takes one file"},
    {"folders", 0, 1, "folders takes nothing, or the word make"},
    {"analyze", 1, 64, "analyze takes Source 1 and the other sources (each a file or a folder)"},
    {"merge", 1, 64, "merge takes Source 1 and the other sources (each a file or a folder)"},
    {"jobs", 0, 64, "jobs takes Source 1 and, if wanted, more sources (each a file or a folder)"},
    {"setup", 1, 64, "setup takes Source 1 and the other sources"},
    {"layout", 1, 64, "layout takes Source 1 and the other sources"},
    {"layout-states", 1, 64, "layout-states takes Source 1 and the other sources"},
    {"layout-paste", 1, 64, "layout-paste takes the folders of Source 1 and the other sources, with --from <n>"},
    {"layout-remove", 1, 64, "layout-remove takes Source 1 and the other sources"},
    {"layout-clear", 0, 0, "layout-clear takes no arguments"},
    {"external-subtitles", 1, 400, "external-subtitles takes one or more subtitle files"},
    {"edit-track", 1, 2, "edit-track takes a file and, for a track inside it, the track's id"},
    {"edit-row", 1, 64, "edit-row takes Source 1 and the other sources, with --row <n>"},
    {"track-names", 0, 3, "track-names takes nothing, or add <name>, rename <old> <new>, remove <name> or find <text>"},
    {"audio-names", 0, 3, "audio-names takes nothing, or add <name>, rename <old> <new>, remove <name> or find <text>"},
    {"favorite-colors", 0, 4,
     "favorite-colors takes nothing, or add <name> <colour>, update <id> <name> [<colour>] or remove <id>"},
    {"ocr-dict", 0, 0, "ocr-dict takes no arguments (what to do and what to show: --steps <file>)"},
    {"romaji", 0, 9,
     "romaji takes nothing, or build or rebuild (and, after either, the addresses to fetch JMdict from)"},
    {"fetch", 2, 2, "fetch takes an http or https address and the file to write"},
    {"models", 0, 9, "models takes nothing, or verify or fetch (and, after either, the models meant)"},
    {"mux-options", 1, 1, "mux-options takes one file"},
    {"extract", 2, 2, "extract takes a file and a folder"},
    {"attachments", 2, 2, "attachments takes a file and a folder"},
    {"audio-delay", 2, 3, "audio-delay takes a delay in ms, a sample rate and, if wanted, the video's end in ns"},
    {"audio-frames", 2, 2, "audio-frames takes a codec family (ac3, truehd, dts, aac, mpa) and a file"},
    {"audio-opus", 1, 1, "audio-opus takes one file"},
    {"audio-cut", 4, 5,
     "audio-cut takes a kind, a delay in ms, the file, the file to write and, if wanted, the video's end in ns"},
    {"audio-finish", 3, 4,
     "audio-finish takes the file, a delay in ms, the FLAC to write and, if wanted, the video's end in ns"},
    {"decode", 1, 2, "decode takes a file and, if wanted, which audio stream (0 is the first)"},
    {"correlate", 2, 2, "correlate takes two files"},
    {"picture-map-apply", 3, 3, "picture-map-apply takes the map file, the subtitle file and the file to write"},
    {"picture-map", 2, 3, "picture-map takes Source 1, the other file and, if wanted, the folder to write the map in"},
    {"stepping", 2, 7,
     "stepping takes zones <data file>, cuts <data file> <source file> [<cuts file>], refine <cuts file> <Source 1's "
     "file> <source file> [<cuts file to write>], seams <data file> <Source 1's file> <source file>, place <data file> "
     "<Source 1's file> <source file> [<cuts "
     "file>], verify <cuts "
     "file> <Source 1's file> <source file>, trial <data "
     "file> "
     "<cuts file> <Source 1's file> <source file> [<match %> [<windows %>]], or edits <data file> <cuts file> <rate> "
     "[<start offset ms>]"},
    {"sub-info", 1, 1, "sub-info takes one subtitle file"},
    {"sub-convert", 2, 2, "sub-convert takes a subtitle file and the file to write"},
    {"video-props", 1, 2, "video-props takes a video and, if wanted, a second to compare it with"},
    {"frame-table", 2, 2, "frame-table takes a video and the folder its index is kept in"},
    {"sub-frame", 3, 3, "sub-frame takes a video, a subtitle file and the picture to write"},
    {"fonts", 0, SIZE_MAX, "fonts takes nothing, a folder, tidy [<folder>], or add <file or folder> [...]"},
    {"video-verify", 3, 3,
     "video-verify takes the source video, the target video and the folder their indexes are kept in"},
    {"ocr", 1, 2, "ocr takes an image subtitle track and, if wanted, the subtitle file to write"},
    {"tool-run", 1, SIZE_MAX, "tool-run takes a program and its arguments"},
};

// "1,2,5" as track ids; empty when it is not that.
std::optional<std::vector<int64_t>> parse_ids(std::string_view text) {
    std::vector<int64_t> ids;
    while (true) {
        const size_t comma = text.find(',');
        const std::string_view part = text.substr(0, comma);
        if (part.empty()) return std::nullopt;
        int64_t value = 0;
        for (char c : part) {
            if (c < '0' || c > '9' || value > 100'000'000) return std::nullopt;
            value = value * 10 + (c - '0');
        }
        ids.push_back(value);
        if (comma == std::string_view::npos) return ids;
        text.remove_prefix(comma + 1);
    }
}

int main(int argc, char **argv) {
    vsg::EngineOptions options;
    // what was asked, as typed, for the app log
    for (int i = 0; i < argc; i++) options.command_line += (i ? " " : "") + vsg::py::shell_quote(i ? argv[i] : "vsg");
    bool as_json = false;
    std::string role = "Source 1";
    bool role_given = false;
    int64_t ref_track = 0, tgt_track = 0;
    bool remove_dialnorm = false, separate = false;
    std::string rounding;
    vsg::Engine::SubtitleWork subtitle_work;
    std::optional<std::vector<int64_t>> track_ids;
    double global_shift_ms = 0;
    std::string report_folder;
    vsg::Engine::Ocr ocr_work;
    std::vector<std::string> words;
    std::string steps_path;
    std::string model_list;                         // models: a model list of one's own
    bool fonts_apply = false, fonts_delete = false; // fonts tidy: move the fonts; remove the files there twice
    std::string fonts_to;                           // fonts add: the library's folder
    std::string stepping_data, chapters_of;         // correlate: the file to keep a stepped analysis in; stepping zones
    std::string snap_to;                            // stepping cuts: Source 1's video
    std::string keep_file;                          // stepping trial: where the trial track is left
    bool tgt_track_given = false;
    std::vector<int64_t> stepping_groups;
    int64_t job_number = 0, paste_from = 0;
    std::optional<int64_t> edit_row;
    bool edit_ocr = false;
    std::string stop_after; // merge: the step every job ends after
    vsg::Engine::SubFrame sub_frame;
    std::string edit_folder;
    std::vector<int64_t> paste_onto;

    for (int i = 1; i < argc; i++) {
        std::string_view arg = argv[i];
        // Everything after the command's name belongs to the command: a
        // program run by tool-run gets its own options untouched.
        if (!words.empty()) {
            words.emplace_back(arg);
            continue;
        }
        auto value = [&](const char *name) -> const char * {
            if (i + 1 >= argc) {
                std::cerr << "vsg: " << name << " needs a value\n";
                return nullptr;
            }
            return argv[++i];
        };
        if (arg == "--json") {
            as_json = true;
        } else if (arg == "-v" || arg == "--verbose") {
            options.verbose = true;
        } else if (arg == "-h" || arg == "--help") {
            std::cout << kUsage;
            return 0;
        } else if (arg == "--config") {
            const char *v = value("--config");
            if (!v) return 2;
            options.config_path = v;
        } else if (arg == "--set") {
            const char *v = value("--set");
            if (!v) return 2;
            options.sets.emplace_back(v);
        } else if (arg == "--log") {
            const char *v = value("--log");
            if (!v) return 2;
            options.log_path = v;
        } else if (arg == "--remove-dialnorm") {
            remove_dialnorm = true;
        } else if (arg == "--separate") {
            separate = true;
        } else if (arg == "--rounding") {
            const char *v = value("--rounding");
            if (!v) return 2;
            rounding = v;
            if (rounding != "floor" && rounding != "round" && rounding != "ceil")
                return usage_error("--rounding takes floor, round or ceil");
        } else if (arg == "--delay") {
            const char *v = value("--delay");
            if (!v) return 2;
            double delay = 0;
            const char *end = v + std::strlen(v);
            const auto read = std::from_chars(v, end, delay);
            if (read.ec != std::errc() || read.ptr != end) return usage_error("--delay takes a number of milliseconds");
            subtitle_work.delay_ms = delay;
        } else if (arg == "--rescale" || arg == "--source-size" || arg == "--target-sar" || arg == "--source-dar") {
            // two whole numbers above 0: a size as 1920x1080, an aspect as 16:9
            const std::string name(arg);
            const char *v = value(name.c_str());
            if (!v) return 2;
            const std::string_view text = v;
            const size_t at = text.find(name == "--rescale" || name == "--source-size" ? 'x' : ':');
            const auto first = at == std::string_view::npos ? std::nullopt : vsg::py::to_int(text.substr(0, at));
            const auto second = at == std::string_view::npos ? std::nullopt : vsg::py::to_int(text.substr(at + 1));
            if (!first || !second || *first <= 0 || *second <= 0)
                return usage_error(name == "--rescale" || name == "--source-size" ? "a size is written as 1920x1080"
                                                                                  : "an aspect is written as 16:9");
            const std::pair<int64_t, int64_t> pair{*first, *second};
            if (name == "--rescale") subtitle_work.rescale_to = pair;
            if (name == "--source-size") subtitle_work.source_size = pair;
            if (name == "--target-sar") subtitle_work.target_sar = pair;
            if (name == "--source-dar") subtitle_work.source_dar = pair;
        } else if (arg == "--font-scale") {
            const char *v = value("--font-scale");
            if (!v) return 2;
            double scale = 0;
            const char *end = v + std::strlen(v);
            const auto read = std::from_chars(v, end, scale);
            if (read.ec != std::errc() || read.ptr != end) return usage_error("--font-scale takes a number");
            subtitle_work.size_multiplier = scale;
        } else if (arg == "--global-shift") {
            const char *v = value("--global-shift");
            if (!v) return 2;
            const char *end = v + std::strlen(v);
            const auto read = std::from_chars(v, end, global_shift_ms);
            if (read.ec != std::errc() || read.ptr != end)
                return usage_error("--global-shift takes a number of milliseconds");
        } else if (arg == "--frame" || arg == "--time" || arg == "--start" || arg == "--play-from") {
            const std::string name(arg);
            const char *v = value(name.c_str());
            if (!v) return 2;
            const auto number = vsg::py::to_int(v);
            if (!number || *number < 0)
                return usage_error(name + (name == "--frame" || name == "--play-from"
                                               ? " takes a frame's number, 0 for the first"
                                               : " takes a time in milliseconds"));
            (name == "--frame"       ? sub_frame.frame
             : name == "--play-from" ? sub_frame.play_from
             : name == "--time"      ? sub_frame.time_ms
                                     : sub_frame.start_ms) = *number;
        } else if (arg == "--font-file") {
            const char *v = value("--font-file");
            if (!v) return 2;
            sub_frame.font_files.emplace_back(v);
        } else if (arg == "--fonts") {
            const char *v = value("--fonts");
            if (!v) return 2;
            sub_frame.fonts_folder = v;
        } else if (arg == "--stop-after") {
            const char *v = value("--stop-after");
            if (!v) return 2;
            stop_after = v;
        } else if (arg == "--ocr") {
            edit_ocr = true;
        } else if (arg == "--report-folder") {
            const char *v = value("--report-folder");
            if (!v) return 2;
            report_folder = v;
        } else if (arg == "--track-json" || arg == "--lang" || arg == "--logs-folder" || arg == "--debug-folder" ||
                   arg == "--save-answers" || arg == "--answers") {
            const std::string name(arg);
            const char *v = value(name.c_str());
            if (!v) return 2;
            (name == "--track-json"     ? ocr_work.json_out
             : name == "--lang"         ? ocr_work.language
             : name == "--logs-folder"  ? ocr_work.logs_folder
             : name == "--debug-folder" ? ocr_work.debug_folder
             : name == "--save-answers" ? ocr_work.answers_out
                                        : ocr_work.answers_in) = v;
        } else if (arg == "--frames-of" || arg == "--index-folder") {
            const char *v = value(arg == "--frames-of" ? "--frames-of" : "--index-folder");
            if (!v) return 2;
            (arg == "--frames-of" ? subtitle_work.frames_of : subtitle_work.index_folder) = v;
        } else if (arg == "--role") {
            const char *v = value("--role");
            if (!v) return 2;
            role = v;
            role_given = true;
        } else if (arg == "--ref-track" || arg == "--tgt-track") {
            const char *v = value(arg == "--ref-track" ? "--ref-track" : "--tgt-track");
            if (!v) return 2;
            const auto index = vsg::py::to_int(v);
            if (!index || *index < 0)
                return usage_error(std::string(arg) + " takes an audio stream's number, 0 for the first");
            (arg == "--ref-track" ? ref_track : tgt_track) = *index;
            if (arg == "--tgt-track") tgt_track_given = true;
        } else if (arg == "--snap-to") {
            const char *v = value("--snap-to");
            if (!v) return 2;
            snap_to = v;
        } else if (arg == "--keep") {
            const char *v = value("--keep");
            if (!v) return 2;
            keep_file = v;
        } else if (arg == "--apply") {
            fonts_apply = true;
        } else if (arg == "--delete-duplicates") {
            fonts_delete = true;
        } else if (arg == "--library") {
            const char *v = value("--library");
            if (!v) return 2;
            fonts_to = v;
        } else if (arg == "--model-list") {
            const char *v = value("--model-list");
            if (!v) return 2;
            model_list = v;
        } else if (arg == "--stepping-data" || arg == "--chapters-of") {
            const char *v = value(arg == "--stepping-data" ? "--stepping-data" : "--chapters-of");
            if (!v) return 2;
            (arg == "--stepping-data" ? stepping_data : chapters_of) = v;
        } else if (arg == "--groups") {
            const char *v = value("--groups");
            if (!v) return 2;
            const auto numbers = parse_ids(v);
            if (!numbers) return usage_error("--groups takes groups' numbers separated by commas, like 0,2");
            stepping_groups = *numbers;
        } else if (arg == "--steps") {
            const char *v = value("--steps");
            if (!v) return 2;
            steps_path = v;
        } else if (arg == "--job" || arg == "--from") {
            const std::string name(arg);
            const char *v = value(name.c_str());
            if (!v) return 2;
            const auto number = vsg::py::to_int(v);
            if (!number || *number < 1) return usage_error(name + " takes a job's number, 1 for the first");
            (name == "--job" ? job_number : paste_from) = *number;
        } else if (arg == "--row") {
            const char *v = value("--row");
            if (!v) return 2;
            edit_row = vsg::py::to_int(v);
            if (!edit_row || *edit_row < 0) return usage_error("--row takes a row's number, 0 for the first");
        } else if (arg == "--folder") {
            const char *v = value("--folder");
            if (!v) return 2;
            edit_folder = v;
        } else if (arg == "--to") {
            const char *v = value("--to");
            if (!v) return 2;
            const auto numbers = parse_ids(v);
            if (!numbers) return usage_error("--to takes jobs' numbers separated by commas, like 2,3");
            paste_onto = *numbers;
        } else if (arg == "--tracks") {
            const char *v = value("--tracks");
            if (!v) return 2;
            track_ids = parse_ids(v);
            if (!track_ids) return usage_error("--tracks takes track ids separated by commas, like 1,3");
        } else if (arg.starts_with("-") && arg.size() > 1) {
            return usage_error("unknown option " + std::string(arg));
        } else {
            words.emplace_back(arg);
        }
    }
    if (words.empty()) return usage_error("no command given");
    const std::string &command = words[0];
    const std::vector<std::string> args(words.begin() + 1, words.end());

    const Command *known = nullptr;
    for (const Command &c : kCommands)
        if (command == c.name) known = &c;
    if (!known) return usage_error("unknown command " + command);
    if (args.size() < known->min_args || args.size() > known->max_args) return usage_error(known->usage);

    if (command == "version") {
        if (as_json)
            std::cout << one_line(json{{"event", "version"}, {"version", VSG_VERSION}}) << '\n';
        else
            std::cout << "vsg " << VSG_VERSION << '\n';
        return 0;
    }

    vsg::Engine engine([&](const Event &event) { print_event(event, as_json); });
    if (engine.init(options) != vsg::Status::Ok) return 1;

    vsg::Status status = vsg::Status::Failed;
    if (command == "settings") status = engine.settings();
    if (command == "set") {
        if (args.size() % 2 != 0) return usage_error(known->usage);
        std::vector<std::pair<std::string, std::string>> changes;
        for (size_t i = 0; i < args.size(); i += 2) changes.emplace_back(args[i], args[i + 1]);
        status = engine.set_settings(changes);
    }
    if (command == "tools") status = engine.tools();
    if (command == "gpu-info") status = engine.gpu_info();
    if (command == "probe") status = engine.probe(args[0]);
    if (command == "checksum") status = engine.checksum(args[0]);
    if (command == "tracks") status = engine.tracks(args[0]);
    if (command == "track-list") status = engine.track_list(args[0], role);
    if (command == "jobs") status = engine.jobs(args);
    if (command == "analyze") status = engine.analyze_sources(args);
    if (command == "merge") status = engine.merge_sources(args, stop_after, ocr_work.answers_in);
    if (command == "setup") status = engine.setup_sources(args, job_number, steps_path);
    if (command == "layout") status = engine.layout_sources(args, job_number);
    if (command == "layout-states") status = engine.layout_states_sources(args);
    if (command == "layout-remove") status = engine.layout_remove_sources(args);
    if (command == "layout-clear") status = engine.layout_clear();
    if (command == "external-subtitles") status = engine.external_subtitles(args);
    if (command == "edit-track") {
        std::optional<int64_t> track;
        if (args.size() > 1) {
            track = vsg::py::to_int(args[1]);
            if (!track || *track < 0) return usage_error(known->usage);
        }
        vsg::Engine::EditTrack work;
        work.file = args[0];
        work.track = track;
        work.folder = edit_folder;
        // --ocr: an image track, read by OCR first (--lang, --answers as for ocr)
        work.ocr = edit_ocr;
        work.ocr_language = ocr_work.language;
        work.ocr_answers = ocr_work.answers_in;
        if (!steps_path.empty()) {
            // steps done in the editor once the track is open (the same steps a row's --steps takes)
            std::ifstream in(steps_path, std::ios::binary);
            work.steps.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            if (!in || work.steps.empty()) return usage_error("--steps: the file cannot be read: " + steps_path);
        }
        status = engine.edit_track(work);
    }
    if (command == "edit-row") {
        if (!edit_row) return usage_error(known->usage);
        status = engine.edit_row_sources(args, job_number, static_cast<size_t>(*edit_row), edit_folder, steps_path,
                                         ocr_work.answers_in);
    }
    if (command == "track-names" || command == "audio-names") {
        const std::string action = args.empty() ? "list" : args[0];
        const size_t wanted = action == "list" ? args.size() : action == "rename" ? 3 : 2;
        if (args.size() != wanted) return usage_error(known->usage);
        status = engine.track_names(action, args.size() > 1 ? args[1] : "", args.size() > 2 ? args[2] : "",
                                    command == "audio-names");
    }
    if (command == "favorite-colors") {
        const std::string action = args.empty() ? "list" : args[0];
        const bool fits = action == "list"     ? args.size() <= 1
                          : action == "add"    ? args.size() == 3
                          : action == "update" ? args.size() == 3 || args.size() == 4
                          : action == "remove" ? args.size() == 2
                                               : true; // (the engine says what it takes)
        if (!fits) return usage_error(known->usage);
        status = engine.favorite_colors(action, args.size() > 1 ? args[1] : "", args.size() > 2 ? args[2] : "",
                                        args.size() > 3 ? args[3] : "");
    }
    if (command == "ocr-dict") {
        std::string request;
        if (!steps_path.empty()) {
            std::ifstream in(steps_path, std::ios::binary);
            request.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            if (!in || request.empty()) return usage_error("--steps: the file cannot be read: " + steps_path);
        }
        status = engine.ocr_dictionaries(request);
    }
    if (command == "romaji") {
        if (!args.empty() && args[0] != "build" && args[0] != "rebuild") return usage_error(known->usage);
        status = engine.romaji(args.empty() ? "status" : args[0],
                               std::vector<std::string>(args.begin() + (args.empty() ? 0 : 1), args.end()));
    }
    if (command == "fetch") status = engine.fetch(args[0], args[1]);
    if (command == "models") {
        if (!args.empty() && args[0] != "verify" && args[0] != "fetch") return usage_error(known->usage);
        status = engine.models(args.empty() ? "list" : args[0],
                               std::vector<std::string>(args.begin() + (args.empty() ? 0 : 1), args.end()), model_list);
    }
    if (command == "layout-paste") {
        if (paste_from == 0) return usage_error(known->usage);
        status = engine.layout_paste_sources(args, paste_from, paste_onto);
    }
    if (command == "folders") {
        if (!args.empty() && args[0] != "make") return usage_error(known->usage);
        status = engine.folders(!args.empty());
    }
    if (command == "mux-options") status = engine.mux_options(args[0]);
    if (command == "extract") status = engine.extract(args[0], args[1], role, track_ids);
    if (command == "attachments") status = engine.attachments(args[0], args[1], role);
    if (command == "audio-delay") {
        // The delay as Python's float() reads it; the others whole numbers.
        double delay_ms = 0;
        const char *end = args[0].data() + args[0].size();
        const auto read = std::from_chars(args[0].data(), end, delay_ms);
        const auto rate = vsg::py::to_int(args[1]);
        const auto video_end = args.size() > 2 ? vsg::py::to_int(args[2]) : std::optional<int64_t>();
        if (read.ec != std::errc() || read.ptr != end || !rate || (args.size() > 2 && !video_end))
            return usage_error(known->usage);
        status = engine.audio_delay(delay_ms, *rate, video_end ? std::optional(vsg::Ns(*video_end)) : std::nullopt);
    }
    if (command == "audio-frames") status = engine.audio_frames(args[0], args[1]);
    if (command == "audio-opus") status = engine.audio_opus(args[0]);
    if (command == "audio-cut") {
        double delay_ms = 0;
        const char *end = args[1].data() + args[1].size();
        const auto read = std::from_chars(args[1].data(), end, delay_ms);
        const auto video_end = args.size() > 4 ? vsg::py::to_int(args[4]) : std::optional<int64_t>();
        if (read.ec != std::errc() || read.ptr != end || (args.size() > 4 && !video_end))
            return usage_error(known->usage);
        status = engine.audio_cut(args[0], delay_ms, args[2], args[3],
                                  video_end ? std::optional(vsg::Ns(*video_end)) : std::nullopt, remove_dialnorm);
    }
    if (command == "audio-finish") {
        double delay_ms = 0;
        const char *end = args[1].data() + args[1].size();
        const auto read = std::from_chars(args[1].data(), end, delay_ms);
        const auto video_end = args.size() > 3 ? vsg::py::to_int(args[3]) : std::optional<int64_t>();
        if (read.ec != std::errc() || read.ptr != end || (args.size() > 3 && !video_end))
            return usage_error(known->usage);
        status = engine.audio_finish(args[0], delay_ms, args[2],
                                     video_end ? std::optional(vsg::Ns(*video_end)) : std::nullopt);
    }
    if (command == "decode") {
        const auto stream = args.size() > 1 ? vsg::py::to_int(args[1]) : std::optional<int64_t>(0);
        if (!stream || *stream < 0) return usage_error(known->usage);
        status = engine.decode(args[0], *stream);
    }
    if (command == "correlate")
        status = engine.correlate(args[0], ref_track, args[1], tgt_track, role_given ? role : "Source 2", separate,
                                  stepping_data);
    if (command == "stepping") {
        if (args[0] == "zones" && args.size() == 2) {
            status = engine.stepping_zones(args[1], stepping_groups, chapters_of);
        } else if (args[0] == "cuts" && (args.size() == 3 || args.size() == 4)) {
            status = engine.stepping_cuts(args[1], args[2], stepping_groups,
                                          tgt_track_given ? std::optional(tgt_track) : std::nullopt,
                                          args.size() == 4 ? args[3] : std::string(), snap_to);
        } else if (args[0] == "refine" && (args.size() == 4 || args.size() == 5)) {
            status = engine.stepping_refine(args[1], args[2], args[3], args.size() == 5 ? args[4] : std::string());
        } else if (args[0] == "seams" && args.size() == 4) {
            status = engine.stepping_seams(args[1], args[2], ref_track, args[3],
                                           tgt_track_given ? std::optional(tgt_track) : std::nullopt, stepping_groups);
        } else if (args[0] == "place" && (args.size() == 4 || args.size() == 5)) {
            status = engine.stepping_place(args[1], args[2], ref_track, args[3],
                                           tgt_track_given ? std::optional(tgt_track) : std::nullopt, stepping_groups,
                                           args.size() == 5 ? args[4] : std::string(), track_ids);
        } else if (args[0] == "verify" && args.size() == 4) {
            status = engine.stepping_verify(args[1], args[2], ref_track, args[3], tgt_track);
        } else if (args[0] == "trial" && args.size() >= 5) {
            const auto threshold = args.size() > 5 ? vsg::py::to_float(args[5]) : std::optional<double>(85.0);
            const auto needed = args.size() > 6 ? vsg::py::to_float(args[6]) : std::optional<double>(90.0);
            if (!threshold || !needed) return usage_error(known->usage);
            status = engine.stepping_trial(args[1], args[2], args[3], ref_track, args[4],
                                           tgt_track_given ? std::optional(tgt_track) : std::nullopt, *threshold,
                                           *needed, keep_file);
        } else if (args[0] == "edits" && (args.size() == 4 || args.size() == 5)) {
            const auto rate = vsg::py::to_int(args[3]);
            const auto offset = args.size() > 4 ? vsg::py::to_float(args[4]) : std::optional<double>(0.0);
            if (!rate || !offset) return usage_error(known->usage);
            status = engine.stepping_edits(args[1], args[2], *rate, *offset);
        } else {
            return usage_error(known->usage);
        }
    }
    if (command == "videodiff") status = engine.videodiff(args[0], args[1]);
    if (command == "picture-map-apply") status = engine.picture_map_apply(args[0], args[1], args[2]);
    if (command == "picture-map")
        status = engine.picture_map(args[0], args[1], args.size() > 2 ? args[2] : std::string());
    if (command == "sub-info") status = engine.subtitles(args[0], "", "");
    if (command == "sub-convert") {
        if (subtitle_work.frames_of.empty() != subtitle_work.index_folder.empty())
            return usage_error("--frames-of and --index-folder go together");
        subtitle_work.rounding = rounding;
        status = engine.subtitles(args[0], args[1], subtitle_work);
    }
    if (command == "video-props") status = engine.video_properties(args[0], args.size() > 1 ? args[1] : "");
    if (command == "frame-table") status = engine.frame_table(args[0], args[1]);
    if (command == "fonts") {
        if (!args.empty() && args[0] == "tidy") {
            if (args.size() > 2) return usage_error(known->usage);
            status = engine.fonts_tidy(args.size() > 1 ? args[1] : "", fonts_apply, fonts_delete);
        } else if (!args.empty() && args[0] == "add") {
            if (args.size() < 2) return usage_error(known->usage);
            status = engine.fonts_add(std::vector<std::string>(args.begin() + 1, args.end()), fonts_to);
        } else {
            if (args.size() > 1) return usage_error(known->usage);
            status = engine.fonts(args.empty() ? std::string() : args[0]);
        }
    }
    if (command == "sub-frame") {
        sub_frame.video = args[0], sub_frame.subtitles = args[1], sub_frame.out = args[2];
        status = engine.sub_frame(sub_frame);
    }
    if (command == "video-verify") {
        vsg::Engine::VideoVerify work;
        work.source = args[0];
        work.target = args[1];
        work.index_folder = args[2];
        work.total_delay_ms = subtitle_work.delay_ms.value_or(0.0);
        work.global_shift_ms = global_shift_ms;
        work.source_key = role_given ? role : "";
        work.report_folder = report_folder;
        status = engine.video_verify(work);
    }
    if (command == "ocr") {
        ocr_work.input = args[0];
        if (args.size() > 1) ocr_work.output = args[1];
        status = engine.ocr(ocr_work);
    }
    if (command == "tool-run") status = engine.tool_run(args);
    return status == vsg::Status::Ok ? 0 : 1;
}
