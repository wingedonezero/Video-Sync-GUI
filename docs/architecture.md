# Architecture

What each module of the native app holds, in full. `CLAUDE.md` has the
rules, the short list of modules and the recipes for adding to them; this
is the long description, to be read when you need to know what is already
in a module before adding to it or looking for something.

Keep it true: when a module gets a new kind of thing, say so here in the
same change.

One engine, two front ends: `vsg` (command line) and `vsg-gui` (Qt 6
Widgets) are both written against `src/engine/engine.h` and nothing below
it. GPU work runs in `vsg-gpu`, a worker program the engine starts for one
task (or keeps running for a task that takes many requests); it is the only
program that links torch.

## The modules

Dependencies point down only (`tests/test_layers.py`, `MAY_INCLUDE`).

```
src/gui/     Qt front end          -+ both use only the engine's calls
src/cli/     command line          -+ and events
             (the GUI: the main window with the queue of jobs, the add
             pop-up, a details panel and the log, the jobs' layouts
             (Configured, copy and paste inside a batch); the settings window,
             laid out as the Python app's options window; a job's set-up
             window, laid out as its "Manual Track Selection", with a
             track's settings, a source's settings and the saved track
             names; the OCR dictionary editor, six tabs, opened from the
             settings window; the models window (what is installed, fetch,
             verify, stop), opened from there and from the Tools menu; the
             fonts window (the fonts folder by family, a font's versions
             newest first, tidied, added to), opened the same two ways; the style editor: a preview that plays and steps by
             frames, the track's lines, the Styles, Filtering and Fonts
             panels, the favourite colours and their window)
src/engine/  commands, events, the GPU worker's launcher (for one task, or
             kept running for a task that takes many requests), a queue of
             jobs worked through, a job's shell (its folder, its log, its
             work folder) and its first step, the analysis, which follows
             the source settings of the job's set-up; a merge job by its
             layout: what its steps hand to each other (job_run.h) and the
             steps after the analysis as far as they are built (merge.cpp:
             the extraction, the attachments, the plan made mkvmerge's
             options, mkvmerge run and the output put in its place;
             audio_step.cpp: every audio track sent its way, a stepped
             source's put right by its edit list; correction_step.cpp:
             every stepped source's edit list found and checked, at the
             audio step's start;
             subtitle_step.cpp: every subtitle row's way (a text track
             read, changed and written, in both sync modes; an image
             track read by OCR, or moved in the app); chapters_step.cpp:
             whose chapters the output gets and what moves them;
             audit_step.cpp: the output read back and held against the
             plan), a job's set-up
             and its layout as commands, a subtitle
             row's track made ready for the style editor (an image track
             read by OCR first, as the job will read it; taken out once,
             then held in memory), the editor's preview kept open for one
             picture after another, the fonts of the user's fonts folder,
             the OCR dictionary editor and the romaji list as commands
             (dictionaries.cpp), a file fetched as a command (fetch.cpp),
             the models checked and fetched (models.cpp), the fonts folder
             as a library and a job's fonts kept in it (font_library.cpp), stepping
             correction's parts as commands (stepping.cpp)
src/net/     a file fetched from a web address (http, https), written
             beside its place until it is whole, a large one gone on
             with after a stop; the models the app uses (models: each
             file's address, size and SHA-256, and what of a model is
             on the machine): the only module that includes libcurl
             (built with our OpenSSL; mk/curl.mk)
src/media/   probing, the tool runner (text, and output streamed in pieces),
             mkvmerge -J, hashing, a track's content as one checksum that
             does not depend on the file it sits in (track_content: bytes,
             NAL units, a script's lines), a video's frame index (ffms2), its
             pictures as RGB (ffms2, then zimg as VapourSynth's resize calls
             it), a frame's first plane as it is decoded, and its properties (ffprobe, mediainfo), subtitles drawn
             on a picture (libass called directly, with fonts of a folder
             and single font files handed over from memory; which frame a
             time means): the only module that includes FFmpeg, ffms2, zimg and
             libass;
             a whole video read through as brightness pictures of one size by
             the ffmpeg program (gray_pipe: for the picture map)
src/analysis/  the audio decode and the filters before correlation, which
             audio track is correlated, container delays, the correlation
             run over a file (windows, silence, results, summary), groups
             of delays, the diagnosis of drift and stepping, sync stability,
             choosing a delay from a run's results, the global shift,
             VideoDiff (the delay from the pictures), source separation
             (finding the model, the windows a track is done in), the frame
             matcher of video-verified sync (all but decoding frames and
             describing them: those come in as functions); the picture
             map, experimental (picture_map: on which half of which stored
             frame of an interlaced or telecined Source 1 every frame of
             another release begins; the rough distance by parts, the
             crossing off, one distance for the file; picture_lay: how the
             other picture lies on Source 1's, the one file here that
             includes OpenCV; picture_map_file: the map as a file)
src/stepping/  stepping correction (a source whose delay against Source 1
             changes at a few places): the analysis kept for it as a file
             (the Python app's, byte for byte) and read back, the stretches
             in which the delay changes, a small group given back at a
             chapter mark, the edit list for places to cut, the edits it
             makes of samples, edits carried out in memory; the place to
             cut in each stretch by the source's own audio (boundary:
             silence, sudden loud moments, the nearest zero crossing, a
             keyframe of Source 1's video, the other audio tracks at the
             place), the track probed and decoded for it (decode); scene
             cuts and black frames of the source's video (scene: each
             frame's brightness counted, read through media's frame
             reader) and the cut put where one meets a silence; every
             audio track asked whether anyone speaks at the place (speech:
             what the Silero model's numbers mean; the model runs in
             vsg-gpu, its numbers come in as a function); a place made
             exact by the two videos' pictures (frame_refine: windows of
             frames matched by their pHash descriptors, which come in as a
             function; the frames between sorted into before and after the
             seam); the two checks against Source 1 (verify: a second of
             the source on either side of each cut matched against Source
             1's audio; the trial track made of the edit list, and the
             verdict on its windows); the job runs them in the Python
             coordinator's order (src/engine/correction_step.cpp;
             docs/plans/native-rewrite.md, "Stepping correction");
             the app's own way of finding the cuts (seam: where the delay
             really changes, by the audio; sequence: the two videos' frames
             there lined up as sequences of pictures; place: the edit where
             every corrected track is quiet), on by
             analysis.stepping_seam_placement, the Python way kept with it off
src/audio/   the edit plan, exact sample arithmetic, mkvmerge's packet rules
             for raw audio, dialogue normalisation removal, Ogg Opus, the
             passthrough cuts, the FLAC finisher, which way a job's audio
             track goes and the delay it gets there (route: may it be FLAC,
             Source 1's audio after its pictures, the pictures' end)
src/subtitles/  subtitle data (everything an ASS, SRT or WebVTT file holds),
             reading and writing those files, finding a file's encoding
             (the only module that includes uchardet), frame grids (the real
             time of every frame, the constant-rate formula), exact moves by
             whole frames, rounding that keeps a time on its frame, moving a
             track by a delay (time-based sync), lines past the video's end,
             the frame audit (would rounding move a line to another frame),
             the style operations (rescale to another picture, style
             patches, fonts, sizes, the style filter), image subtitle
             tracks read into pictures and times (VobSub, PGS) and moved,
             a text track's times moved by the picture map
             (picture_map_move: times only, each inside the half of the
             frame its picture begins on)
             by a delay without touching a picture, font files (a font's
             widths and names, the file of a font by its name; its version,
             date and glyph count), the fonts folder kept as a library
             (font_library: a folder for each family, a file named after
             its font, a font's versions told apart and newest first, no
             file twice; a tidy, and fonts added from elsewhere), what the
             style editor shows of a track (the rows of its lines table,
             its styles with their line counts) and the editor's document
             (a style's controls, Reset, font replacements, the Fonts
             panel's lists and what Apply makes of them, the filter, the
             script edits: a resample, lines without their tags, lines
             given another style; the records it hands back, and the one
             function that makes the edited track of a file and those
             records; its steps as a file)
src/ocr/     an image subtitle track into text: the OCR model's answer
             into lines and boxes, the lines checked against the picture's
             pixels and grouped, the results made into a track (styles,
             events, repeats merged, positioned lines sized), the OCR
             folder's files (replacement rules, word lists, Subtitle Edit's
             lists) and which words are known, the fix-ups of a line (the
             user's rules, Subtitle Edit's fixes, the unknown words), a
             regular expression written for Python run with PCRE2
             (pyregex), the OCR report and the debug folder (its pictures
             drawn with OpenCV, saved as PNG with zlib), a whole track
             turned into text (track: every subtitle read, fixed up,
             recorded, made into a track), the spell checker (the
             host's enchant), the dictionary editor's rules (dict_edit:
             what its tabs show of the OCR folder, what each of its
             buttons does to the folder's files; its steps as a file),
             the romaji list (romaji: kana in Latin letters, the JMdict
             file read, the list built):
             the only module that includes PCRE2,
             enchant, OpenCV and zlib (the model runs in vsg-gpu; its
             answers come in as functions)
src/mux/     the merge plan, mkvmerge's options for it, extraction,
             which source can give the output its chapters, a chapter
             file made ready for the output (moved, snapped to
             keyframes, tidied up, renamed), which font files a job
             attaches and under which names (attachments: own names, a
             file once, one font in two files handed to the audit)
src/audit/   the final audit of a merged output: the output's track list,
             stream list, packets, chapters and (when asked) its cut
             audio tracks taken out again, held against the plan and
             against what the steps recorded (flags, order, names,
             languages, codecs, the video's properties, the audio's
             channels, quality, sync and length, the passthrough cuts,
             attachments, chapters, the subtitle formats, rescaled
             subtitles against Source 1's black bars, the frame match's
             confidence, the subtitle step's records, a stepping
             correction's places and the seams it left in the output); a
             check that is not built is named by it (the tools come in as
             functions); and the app's own check after those: every
             track's content read back as a checksum and held against its
             source, or against the file a step wrote of it
             (content_check);
             where a job's debug outputs go (debug_output), and the
             per-event report of an image track moved in the app
src/jobs/    which files make a job (a file: one job; a folder: a batch,
             matched by file name), the order the queue shows them in, a
             job's layout (its id, its file, the check that two jobs'
             tracks are the same, a paste onto another job) and the rules
             of its set-up (which tracks go into the output and what is
             ticked on each, a track's settings, a source's settings,
             subtitle files that are in no source, signs tracks; the steps
             of a set-up as a file; which track and which video a row's
             style editor opens on, its result put on the row, copy and
             paste of style edits; the checks of a configured job against
             its files' styles), the saved track names, the favourite
             colours (a style's colours kept under a name)
src/gpu/     vsg-gpu: the only sources that include torch (the correlation
             of audio windows, reading model weights, the HTDemucs network,
             source separation with it, the descriptors of pictures for
             the frame matcher: pHash and SSCD mixup, the OCR model:
             PaddleOCR-VL from its safetensors and tokenizer files, the
             Silero speech model, on the CPU; two videos' pictures held
             against each other point by point, for the picture map: no
             model)
src/base/    log (the app log apart from a job's log files), the folders
             the app keeps things in, errors, message numbers, settings,
             exact types, processes, the value a two-decimal number box
             holds (numbox),
             file mapping, shared memory, an XML file as a tree, a
             large one read piece by piece, and a tree written as XML
             (xml: the only file that includes expat), a zip file
             written from files and a gzip file read (zip: the only file
             of base that includes zlib), Python's text rules (pytext: its
             digits, spaces, rounding, lower case, case folding, ...), Python's JSON
             layout (pyjson),
             text encodings (encoding: the Encoding Standard's decoders,
             tables built from libs/encoding),
             numpy's sums (npmath) and random numbers (nprandom), Python's
             exact statistics (pystats), correctly rounded maths (crmath)
libs/        every library, built from source (libs/README.md)
mk/          the build rules
tests/       pytest (drives vsg --json), tests/unit/ (vsg-unit), tests/reference/
             (scripts that run the Python app) and tests/data/ (their output)
```

## The tools it runs

Run with `media::run_tool` (never `run_process` directly), so that every
tool run is logged the same way. Our own `ffmpeg` and `ffprobe` are built
from `libs/` and lie beside the programs; MKVToolNix is the host's.

- **MKVToolNix = the user's MKVToolNix-Mod** (MKVToolNix 103.0 + fixes,
  `mkvmerge v103.0.50`, installed as the system `mkvtoolnix` debs; full change
  list in its `MOD_CHANGES.md`). What matters here: video from elementary
  streams is timed exactly from the stream's own clock (stock 103.0 summed
  frame lengths cut to whole ns, storing ~1 frame in 20 one ms early). The app
  always muxes Source 1's video from an extracted raw stream, so the output
  carries the disc's frame times, and a rip made with the mod has the same
  times as its output (the frame table read from Source 1 matches the output
  frame for frame). Rips made with stock 103.0 are 1 ms early on those frames.
  Audio packetizing, negative `--sync` cutting and ms rounding are unchanged
  from 103.0. mkvextract now writes VC-1 as a `.vc1` elementary stream, not AVI.
  Don't add workarounds for 103.0's early frames.
- **FFmpeg = the user's FFmpeg fork** (9.0.2 + patches), picked via the
  `ffmpeg_dir` setting (put first on PATH; each job logs the build). The audio
  finisher's strict decoding relies on its fixes: DTS-HD MA lossy frames and
  TrueHD integrity failures are errors under `-err_detect explode` (stock
  FFmpeg only warns), and FLAC block size matches 7.1. PyAV and
  VapourSynth/ffms2 keep the system FFmpeg libraries.
