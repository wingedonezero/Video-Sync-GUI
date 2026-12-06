# CLAUDE.md

Guidance for Claude Code (and any AI agent) working in this repo. Claude Code
auto-reads this file every session. Keep it accurate and tight — if you notice a
claim here that the code contradicts, fix the file as part of your change.

## What this is

**Video/Audio Sync & Merge** — a desktop app that manually syncs and merges
subtitle and audio tracks into MKV files. It is **analysis-first and
manual-only**: it computes track delays (audio cross-correlation, or the
pictures), the user explicitly picks which tracks go into the output, then
`mkvmerge` muxes the result. There is no automatic "merge plan" inference.

The app is the **native one at the repo root: C++23 and Qt 6** (`src/`,
`libs/`, `mk/`, `build.sh`, `tests/`). It was ported piece by piece from a
PySide6 Python app, which is kept in `python/` as the reference.

**`docs/later.md` is the list to work from**: what is not built, not fixed or
not settled. Remove an entry when it is done or decided, add what is found
while the app is in use. `docs/plans/native-rewrite.md` is the record of the
port ("Where it stands now" at its top; every piece's notes, what was matched
against the Python app and how); it will be retired once an architecture
document replaces it.

**The app is in daily use** (since 2026-12-05). The work now is what real
jobs show: a fix, or a thing the Python app never did. The README for people
is `.github/README.md`; keep it true when what the app does changes.

## The Python tree (`python/`): do not read it unless there is a reason

- `python/` is the old Python app, **frozen**: no feature work, no fixes. It
  stays so that the native code can be compared against it.
- **Do not read, search or load `python/` at the start of a task or by
  default.** Work from the native code, the plan and the tests. Open the
  Python code only when the maintainer asks for it, when a piece is being
  ported, or when native behaviour is being compared with the Python app's
  (a reference script, a suspected difference, a "kept as it is" item).
- The sections "Commands (Python app)" to "Type organization" further down
  describe that tree and apply only when working in it. Paths in them are
  relative to `python/`; its docs are in `python/docs/`.

## Native app (C++23, Qt 6)

One engine, two front ends: `vsg` (command line) and `vsg-gui` (Qt 6 Widgets)
are both written against `src/engine/engine.h` and nothing below it. GPU work
runs in `vsg-gpu`, a worker program the engine starts for one task; it is the
only program that links torch.

### Commands

- **Build:** `./build.sh` (debug → `dist/debug/`), `./build.sh release`.
- **Tests:** `./build.sh test` (debug build, then pytest over `tests/`);
  arguments go to pytest: `./build.sh test -k settings`.
- **torch:** `./build.sh torch` downloads the pinned torch (PyTorch's C++
  package, the libtorch ROCm zip; version in `mk/torch.mk`) into
  `/opt/libtorch/<version>/`. `local.mk` (not committed) may set `TORCH_DIR`
  to another copy. Without torch everything but `vsg-gpu` builds. The Python
  app runs an older torch than the native app: see "torch package" in
  `docs/plans/native-rewrite.md` before comparing GPU results between them.
- **Format / lint:** `./build.sh format` (clang-format), `./build.sh lint`
  (clang-tidy).
- **Run:** `dist/debug/vsg --help`, `dist/debug/vsg-gui`.

### Layout (dependencies point down only)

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
             mkvmerge -J, hashing, a video's frame index (ffms2), its
             pictures as RGB (ffms2, then zimg as VapourSynth's resize calls
             it), a frame's first plane as it is decoded, and its properties (ffprobe, mediainfo), subtitles drawn
             on a picture (libass called directly, with fonts of a folder
             and single font files handed over from memory; which frame a
             time means): the only module that includes FFmpeg, ffms2, zimg and
             libass
src/analysis/  the audio decode and the filters before correlation, which
             audio track is correlated, container delays, the correlation
             run over a file (windows, silence, results, summary), groups
             of delays, the diagnosis of drift and stepping, sync stability,
             choosing a delay from a run's results, the global shift,
             VideoDiff (the delay from the pictures), source separation
             (finding the model, the windows a track is done in), the frame
             matcher of video-verified sync (all but decoding frames and
             describing them: those come in as functions)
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
             tracks read into pictures and times (VobSub, PGS) and moved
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
             functions);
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
             Silero speech model, on the CPU)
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

### Rules (enforced: the build's include paths and `tests/test_layers.py`)

- **A module includes only modules below it.** A new module must be added to
  `MAY_INCLUDE` in `tests/test_layers.py` (the test fails until it is).
- **A module below the engine cannot see the engine.** Plain inputs in, a
  result out; this is what lets the command line run each piece alone.
- **The engine (and every step in it) gets no library's include path** (the
  JSON header excepted, for worker messages). A step
  only decides which module calls to make and in what order. If code could be
  run by the command line without a job, it belongs in a module.
- **torch only in `src/gpu`, Qt only in `src/gui`, FFmpeg, ffms2, zimg and
  libass only in `src/media`, uchardet only in `src/subtitles`, PCRE2,
  enchant and OpenCV only in `src/ocr`, zlib only in `src/ocr` and `src/base`, expat only in `src/base`,
  libcurl only in `src/net` (OpenSSL is under it and is included by nothing of ours).**
- **Front ends never reach past the engine.** New behaviour is an engine call
  plus events; both front ends then get it.
- **`src/gpu` uses only header-only files of `src/base`** (it is built apart,
  without sanitizers, and links none of the other programs' object code; the
  library objects it shares are CORE-MATH's log10 and log, for `crmath.h`).

### Code style

- **Errors are values:** a function that can fail returns `Result<T>`
  (`src/base/error.h`) with a message number from `src/base/msg.h`. Exceptions
  are for programming errors, not for a missing file or a failed tool.
- **Every warning and error has a message number** (`Msg`), never reused.
  Tests check the number, not the wording.
- **Maths functions whose last digit matters go through `src/base/crmath.h`**
  (`cr::sin`, `cr::tan`, `cr::log10`, ...: CORE-MATH, always the nearest
  double). The system's `sin`, `tan`, `exp`, `log10` are not always right in
  the last digit and change with the CPU. `sqrt` is exact as it is.
- **Exact types** (`src/base/types.h`): `Ms`, `Ns`, `Frames`, `Samples`,
  `Rational`. No floating point for anything on a discrete grid; no bare
  `int64_t` for a time or a count in an interface.
- **Events are typed structs** (`src/engine/events.h`); text and JSON are
  renderings (`src/engine/text.cpp`, `src/cli/main.cpp`). A new event needs
  both.
- **Processes go through `run_process`** (`src/base/process.h`): children die
  with the app, cancel is honoured, how a child ended is always reported.
- **No fused multiply-add** (`-ffp-contract=off`): float arithmetic gives the
  same bits whatever CPU the build targets.
- **Warnings are errors** (`-Wall -Wextra -Wconversion -Wshadow -Werror`);
  the debug build runs with the address and undefined-behaviour sanitizers.
- **The GUI is built with `QT_NO_KEYWORDS`:** write `Q_EMIT`, `Q_SIGNALS`,
  `Q_SLOTS`, so Qt's macros cannot rewrite names in our own headers.
- **Comments say why**, in plain words; headers open with what the file is for.
- **Tests never write to the system temp folder** (it may be a RAM disk):
  pytest's temp files go to `build/pytest-tmp`.
- **Run the tests of what a change added or touched, not the whole suite**
  (it takes half an hour in each build): `./build.sh test tests/test_x.py`
  or `-k`. The whole suite is run when the maintainer asks for it.
- **The app log is not a job log.** It takes warnings, errors, what
  libraries say and the lines written for it (`log_app`: a start, a
  command's end). What a command does step by step goes to the front end
  and, in a job, to the job's own log files. The command line adds to
  `logs/vsg.log`; the window starts a file at every start.
- **A folder the app uses is asked of `resolve_folders`** (`src/base/folders.h`),
  never put together from the program's folder in place: `.config` next to
  the programs (settings, logs, OCR lists, fonts, models), `sync_output`,
  `temp_work`. `vsg folders` lists them.
- **The GUI holds no rule.** What a window shows is an engine call's
  answer; a rule a dialog needs is written in a module, gets an engine
  call and a `vsg` command, and the window uses that.
- **A job writes into its own place**: a folder under the output folder (a
  batch's jobs share one, a job added alone has its own), its log there
  (a merged batch's logs are zipped into one file, `log.archive_logs`),
  what its debug settings ask for under `<its folder>/debug/`
  (`src/audit/debug_output.h`), its work folder under the temp folder,
  removed when the job ends
  (`src/engine/analyze.cpp`). A step's lines are the Python app's, in its
  order (but for the app's own lines: see "When the app goes its own
  way"); the reference for a step is the Python job itself, run on made
  files (`tests/reference/gen_analyze.py`; for a merge
  `tests/reference/gen_job.py`, which stops the Python job before the
  first step that is not built: move `STOP_BEFORE` on with each step;
  for a job with a stepped source `tests/reference/gen_job_stepping.py`,
  on `stepping_job_media.py`'s files, in the same way (and
  `gen_merge_stepping.py` for such a job merged to its output file);
  for a merge to its output file `tests/reference/gen_merge.py`, whose
  cases stay inside what is built and whose outputs are taken apart
  again, `job_media.output_facts`).
- **A step of a merge** is a function of the engine that takes the job's
  record (`src/engine/job_run.h`) and says how it ended; its check comes
  with it; `vsg merge --stop-after <step>` ends a job after it and keeps
  the work folder. What a step works out belongs in a module. A step
  that is not built yet is said by the job (message 567), never passed
  over in silence: a job that asks for it is not started, or its result
  carries a note.
- **A set-up is changed through the engine's rules** (`src/engine/setup.h`:
  plain calls, they hold nothing and run nothing). The window is given a
  set-up by `Engine::setup`, every click asks a rule what it means, and
  the rows are drawn again from the set-up; `vsg --steps <file> setup`
  does the same steps from a file. A new thing a user can do in the
  set-up is a rule in `src/jobs/setup`, a step of the steps file, and a
  control that calls it. A layout's file is the Python app's
  (`temp_work/job_layouts/<job id>.json`).
- **A check of the final audit** is a function of `src/audit` (a port of
  one Python auditor: its lines, in its order), a row of the table in
  `src/audit/audit.cpp`, and cases in `tests/reference/gen_audit.py`
  (the Python auditor class run on written jobs and tool answers). A
  check that is not built stays in the table without a function and in
  `NOT_BUILT` of `gen_audit.py`: the job then names it (message 567) and
  the merge test sets its lines aside. Building one takes it off both.
- **A new setting needs no change to the settings window** when its name
  is the Python app's (the key, or group and key): its row turns on by
  itself, and its name comes off `NOT_BUILT` in `tests/test_gui_settings.py`.
  A setting the Python window has no row for gets a place in
  `src/gui/SettingsLayout.cpp` (`kNative`).
- **The GUI is tested through `vsg-gui --test-script <file>`**: steps that
  do what a user would, and `state` (what the window shows, as JSON) or
  `snapshot` (a picture). A new control gets a step and a field of the
  state (`tests/test_gui_window.py`).

### When the app goes its own way

The port is done; what is added now is often not the Python app's. Such a
thing is the app's own, and is kept apart from what is held against Python:

- **Its own behaviour gets a setting when the Python way is still wanted
  for comparison** (`analysis.stepping_seam_placement`: on is the app's
  way, off the Python app's). The comparisons with the Python job then run
  with it off (`tests/test_job.py`'s `vsg` passes it), so the references
  stay valid and the Python way stays tested.
- **Its own log lines are set aside on both sides of a comparison**:
  `tests/helpers.py`, `is_own_line` (the delay timeline, the delay
  selection's lines). A new kind of own line in a step that is compared
  goes there.
- **It is recorded** under "Differences from the Python app, on purpose" in
  the plan: what it does, why, and what it was tried on. A Python rule put
  right is "Fixed here" instead (`tests/reference/fixed_here.py`).
- **A new method is proven on real files before it is built.** Write it as
  a script first (scripts and scratch files outside the repo), run it on
  the maintainer's real sources, show what it finds and where it fails,
  and build it only when it holds. The stepping rework went this way: the
  first forms were wrong in ways only real episodes showed.
- **Each part is a command first**, run on a real file, then wired into
  the job.

What real files have taught, so it is not found again:

- **The analysis says that a delay changes, not where.** Its windows are
  many seconds long and report a change up to half a window late. The
  place is found by `src/stepping/seam.h`, never by the window's time.
- **Audio follows the audio, subtitles follow the pictures.** A source's
  sound and picture are not always cut at the same point (0.2 s apart on
  real discs): an audio edit goes where the audio changes, a subtitle's
  section starts at the frame the pictures name.
- **An edit is made in silence, in every track that gets it**, the other
  languages' tracks too; where there is no such place the correction is
  not made (the maintainer's ruling).
- **A check on long windows passes a short error.** Twelve seconds one
  frame off went through the trial track's check. A check has to look as
  finely as the thing it guards.
- **A still picture cannot count frames.** Two rows of pictures slide
  against each other for nothing where nothing moves: measure each side of
  a seam on its own moving frames first.
- **A reference is made with the app's own environment**, not a copy (see
  "Porting a piece").

Working beside the maintainer's jobs:

- **He runs real jobs on the same GPU.** Look for a running `vsg-gpu` or
  `mkvmerge` before starting anything that needs the GPU, and wait or work
  on the CPU when there is one.
- **`./build.sh` does not rebuild `vsg-unit`** (`make MODE=debug unit`
  does), and **`./build.sh format` re-wraps lines**: an edit script that
  matches text across lines must be written against the file as it is now.
- **Tests are for results**: a behaviour gets one compact test; wording of
  a tooltip or a label gets none.

### Porting a piece of the Python app

1. Read the Python code and port it into a module, keeping its rules (a
   comment says which Python file it is a port of).
2. Write `tests/reference/gen_<piece>.py`: it runs the Python app on inputs
   that cover every rule and every edge (exact halves, empty, odd text), plus
   seeded random ones, and writes inputs and Python's outputs to
   `tests/data/<piece>.json`. Commit that file.
3. Write the test that requires the native output to equal Python's for every
   case. Then break the native rule on purpose once, to see the test fail.
4. Record the piece under "Ported and matched" in the plan.

A reference script is run with the environment the Python app really runs in
(the deployed app's own `.venv`), not with a copy that may have drifted: a
reference made with a newer `transformers` once matched the native OCR model
to a computation the app does not do (2026-12-05; `gen_ocr_model.py` now
checks the version).

Python's `round()` sends a half to the even neighbour, `str.strip()` removes
Unicode spaces, `splitlines()` breaks on more than "\n": match what Python
does, not what the names suggest. `src/base/pytext.h` holds these rules,
each checked against Python; use it instead of writing the rule again.
Text encodings are not Python's: bytes become text through the Encoding
Standard's decoders (`src/base/encoding.h`), and a subtitle file's encoding
is found by `src/subtitles/detect.h`.
numpy does not add an array up from left to right: a sum, mean, median or
std the Python app takes with numpy goes through `src/base/npmath.h`.
Python's `statistics.mean` and `stdev` are exact (they work in fractions):
`src/base/pystats.h`.
A file the Python app writes with `json.dump` is written through
`src/base/pyjson.h` (its layout, its numbers, its escapes).
A regular expression a user's file holds (the OCR rules) was written for
Python: it goes through `src/ocr/pyregex.h`, which reads it by Python's
rules (`re`, or the package `regex` for Subtitle Edit's lists) and has PCRE2
run it. Do not hand such a pattern to PCRE2 as it is: \w, \b, ignored case,
`$` and what counts as a valid pattern differ.

When the Python app's behaviour looks wrong, port it as it is and record it
under "Python behaviour kept as it is" in the plan; the maintainer decides.
A rule he has fixed is recorded under "Fixed here", and a reference that
is to hold it runs the Python app with that rule put right in place
(`tests/reference/fixed_here.py`): the Python tree itself stays as it is.
Tools are run with `media::run_tool`, never `run_process` directly, so every
tool run is logged the same way.

### Libraries

Sources in `libs/`, pinned, built by `./build.sh`; record every addition in
`libs/README.md` (release, source, checksum, how it was verified). Qt is the
host's, and so is enchant (the spell checker; `libenchant-2-dev`). torch is a
pinned prebuilt package outside the repo. MKVToolNix is the installed
MKVToolNix-Mod. Our `ffmpeg` is built with libass (and FreeType, FriBidi,
HarfBuzz, fontconfig from `libs/`): it has the `ass` and `subtitles`
filters (use `ass`: this build's `subtitles` leaves a line out when a file
has a line of no length, see the plan's later list); our own programs carry the same libass,
as one object with private names (`FONT_BUNDLE`, `mk/fontlibs.mk`), for the
style editor's preview; with SoXR (`libs/soxr`): `-resampler soxr`, for
`analysis.use_soxr`; and with Rubberband (`libs/rubberband`): the
`rubberband` filter, for the corrections to come. libcurl and OpenSSL (`libs/curl`, `libs/openssl`) are for the
app's downloads: the net module's code and both libraries are one object whose only open names are `vsg::net`'s
(`mk/modules.mk`), so the machine's own OpenSSL, which Qt may load, cannot meet ours. A download goes through
`net::fetch_file` (the engine: `fetch_to`), never a tool run, and **no test fetches from outside**: a test starts
its own server (`tests/web_server.py`), and `tests/conftest.py` sets `VSG_FETCH_ONLY_LOCAL`, with which the fetch
itself refuses every address that is not this machine's. A test of a fetch always names its addresses (a model list
of its own with `--model-list`, addresses after `romaji build`): nothing may be left to fall back to the app's. Tools of the host the build needs: nasm, pkg-config, cmake, meson,
ninja, gperf, perl, python3.

## The Python reference app

(Only for work in `python/`: see "The Python tree" at the top.)

## Commands (Python app)

- **Set up the environment (first run):** `python3 setup_gui.py` — a standalone
  GUI (run with *system* Python) that builds the `.venv`, installs dependencies,
  and fetches optional GPU / OCR / audio-separator packages and model weights.
  Skip this if `CLAUDE.local.md` says this machine is already set up.
- **All Python commands run from `python/`** (`cd python` first).
- **Run the app:** `./run.sh` (sets ROCm env vars, activates `.venv`, launches),
  or from inside the venv: `python main.py`.
- **Tests:** `pytest tests/` (single file: `pytest tests/test_pgs_timing.py`).
- **Format:** `ruff format .`
- **Lint (autofix + import sort):** `ruff check --fix .`
- **Type-check:** `pyright`
- **Pre-commit (runs ruff on commit):** install once with `pre-commit install`;
  run on demand with `pre-commit run --all-files`.

Per the gradual-migration policy below, run format/lint on the **files you
touched**, not the whole repo.

## Architecture (Python app, paths relative to `python/`)

### Job flow

`MainController` (`vsg_qt/main_window/`) discovers jobs and hands each to a
`JobWorker` (`vsg_qt/worker/`, a background `QThreadPool` task — nothing blocks
the UI thread). The worker runs the core pipeline:

```
analyze (compute SEC/TER delays) → global shift (remove negative offsets)
→ extract tracks → audio processing (stepping and lossless → FLAC through the
finisher, delay baked in to the sample, mkvmerge --sync 0; every other track
cut by the app in its own codec, whole frames, mkvmerge --sync >= 0) → subtitle transforms
→ chapters + attachments → mux (mkvmerge) → post-process/validate
```

`CommandRunner` (`vsg_core/io/`) is the single choke point that shells out to
external tools with streamed log/progress callbacks.

### Design invariants (don't break these without explicit approval)

- **Manual track selection only** — no auto-merge inference.
- **Analysis-first** — delays are computed *before* extraction/mux; a global
  *non-destructive* shift eliminates negative offsets.
- **UI guardrails:** REF video only (no SEC/TER video); exactly one Default per
  type (audio/subs); at most one Forced subtitle; SRT→ASS toggle enabled only
  for real SRT inputs.

### `vsg_core/` (backend)

- `analysis/` — audio cross-correlation + VideoDiff delay analysis, stream probing, source separation
- `audio_processing/` — sample-exact FLAC finisher: edit plan (start cut / silence / end cap) → one ffmpeg encode → verified output; passthrough cuts for tracks that keep their codec (`frames.py` = mkvmerge's packet rules, `passthrough.py`, `dialnorm.py`, `ogg_opus.py`), so mkvmerge never cuts audio itself
- `audit/` — append-only JSON audit trail of timing values at each pipeline step
- `chapters/` — extract / rename / shift chapters, snap to keyframes
- `correction/` — audio timing corrections: stepping (silence-gated segments; applied through `audio_processing/`). PAL / linear drift correction is disconnected (detected and reported only) — see `docs/plans/drift-correction.md`
- `extraction/` — extract tracks & attachments from MKV containers
- `io/` — `CommandRunner` (external-tool execution with streamed logging)
- `job_discovery.py` — find single-file or batch jobs; match files by name across folders
- `job_layouts/` — persist / reapply per-file track-layout templates
- `models/` — shared dataclasses & Literal type aliases (see *Type organization*)
- `mux/` — `OptionsBuilder` (generate `mkvmerge` JSON option tokens)
- `orchestrator/` — modular pipeline steps with per-step validation
- `pipeline_components/` — pipeline building blocks (log manager, validators, planners, executors, auditors)
- `pipeline.py` — `JobPipeline`: coordinates one sync job end-to-end
- `postprocess/` — final output validation / audio rebasing
- `reporting/` — batch reports + debug output management
- `subtitles/` — SubtitleData container, ASS/SRT parse+write, sync/stepping/style/font operations, OCR for image subs (VobSub/PGS), CFR/VFR frame timing
- `system/` — GPU/threading environment setup
- `config.py` — `AppConfig`: load/save `settings.json`, path resolution
- `font_manager.py` — font scan/parse (fontTools + fontconfig), replacement tracking
- `favorite_colors.py` — persisted subtitle style color favorites

### `vsg_qt/` (GUI)

`main_window/` (slim `MainWindow` shell + `MainController` logic), `worker/`
(`JobWorker` thread), and feature dialogs: `manual_selection_dialog/` (track
picker), `options_dialog/` (settings), `subtitle_editor/`, `track_settings_dialog/`,
`source_settings_dialog/`, `job_queue_dialog/`, plus resample / OCR-dictionary /
sync-exclusion / report / favorites / font-manager dialogs.

### External binaries (invoked via `vsg_core/io` `CommandRunner`)

`mkvmerge`, `mkvextract`, `ffmpeg`, `ffprobe`, and optionally the external
`videodiff` tool. VapourSynth (with the ffms2 source filter, whose index also
supplies each video's real frame timestamps) is a Python library, not a
subprocess.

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

## Environment gotchas

> Machine-specific paths and overrides (venv/model location, "setup already
> done", etc.) live in **`CLAUDE.local.md`** — gitignored, not committed, but
> auto-read if present. Check it for this machine's specifics.

- **Use the project `.venv`** (`run.sh` activates it). User config lives in
  `settings.json` in `python/` and is **gitignored** — it is per-user state,
  not committed.
- **GPU is AMD/ROCm on a dual-GPU box.** All GPU work MUST pin to device 0:
  `main.py` sets `HIP_VISIBLE_DEVICES=0` (via `setdefault`, so explicit overrides
  win) **before** torch/llama load, and subprocesses inherit it. Do not unset it
  — the iGPU SIGSEGVs on first kernel launch.
- **`main.py` sets critical env before any heavy import** (BLAS/OpenMP thread
  caps to 1 to avoid scipy/numpy segfaults in multi-job runs, plus the GPU pin).
  Don't reorder those lines or move imports above them.
- **Pinned deps — don't bump casually** (`pyproject.toml` explains why):
  `PySide6==6.8.2` matches the Debian 13 system Qt (Breeze theme + KIO);
  `av==16.1.0` because 17.x needs `sws_free_context()` absent from Debian
  FFmpeg 7.1.3 (and it's built `--no-binary av` for subtitle-filter support).

## Working agreement (process)

- **Discuss before non-trivial changes.** First: (1) explain the plan,
  (2) list impacted files/functions, (3) call out risks/tradeoffs, (4) get
  explicit approval. Small, local fixes (typos, an obvious bug in the same
  function) are fine — still say what you changed.
- **Work in your worktree, commit to a branch — never touch `main` directly.**
  Make edits in the workspace/worktree you were given (not the main checkout),
  and commit to a branch (it gets merged to `main` afterward). Commit or push
  only when asked.
- **Preserve behavior by default.** If a behavior change is needed, document
  what changes, why, and how it's validated.
- **Refactors keep feature parity** — improve architecture without changing
  external behavior; prefer incremental refactors over big rewrites (unless
  asked); remove single points of failure where feasible.
- **Dependencies are a discussion.** Propose options + tradeoffs; prefer fewer.
  Don't add or bump a library unprompted.
- **Research, don't assume.** When an API/behavior is uncertain, check official
  docs or upstream source. If you can't verify, say so and propose the safest path.
- **No giant diffs (gradual migration).** Format/lint and dict→dataclass
  conversions only in files you're already editing. Never mass-reformat the repo.
- **Validate risky changes** (parsing, timing, IO, concurrency, data
  transforms): add/extend tests or give a concrete validation plan (commands +
  expected output). See `tests/` for the existing timing/subtitle suites
  (PGS/VobSub timing, frame rounding, subtitle data, rescale tags).
- **On finishing:** summarize what changed and why, note any behavior changes,
  and give the format/lint/test commands for the touched files.

## Verification discipline

Habits that catch the class of subtle, long-lived bugs that look like someone
else's fault (a bad rip, a flaky tool) but turn out to be ours:

- **Validate against ground truth, not a model of it.** For timing / parsing /
  IO work, check the *real* output — extract the muxed file, read the actual
  container values — on *real* sample media, not just unit tests or an assumed
  formula. A test that exercises only your own approximation will happily agree
  with your bug.
- **A tolerance or fudge factor to make things "line up" is a red flag.** If a
  change needs a fuzzy margin to pass, the model underneath is probably wrong —
  find the exact invariant instead of widening the band.
- **Isolate before blaming an external tool or the source.** makemkv / mkvmerge
  / ffmpeg / the rip are rarely the actual cause; reproduce against ground truth
  and rule out our own math first.
- **Test the edges and every entry point.** Bugs hide in the few-percent cases
  (boundary/odd values, off-by-one, CFR vs VFR, empty input) and in paths that
  don't inherit the main one's setup (subprocesses, plugins, threads) — not in
  the typical file on the happy path.
- **For a discrete grid (frames, samples, ticks), compute it exactly** with
  integer arithmetic; don't approximate a quantized value with floats.

## Code style (Python app) — "Rust-like Python" (Python 3.11+)

Explicit, typed, structured. Prioritize correctness, clarity, and
maintainability over cleverness. Tooling is enforced — **Ruff format**
(line length 88, double quotes), **Ruff check** (incl. import sorting), and
**Pyright** (standard mode). Follow `pyproject.toml`; don't hand-format or
bikeshed formatting.

- **Explicit over implicit** — no stringly-typed APIs, no `**kwargs` passthrough soup.
- **Types on ALL functions**, public and private. No `Any` without a comment justifying it.
- **Structs over dicts** — dataclasses, not `Dict[str, Any]`.
- **Fail fast** — validate at boundaries, trust internal code.
- **Readable** — small functions, clear names; comments/docstrings explain
  *why*, not *what*, and only when the intent isn't obvious.

### Dataclasses

- New dataclasses: `@dataclass(slots=True)`.
- Immutable value objects (results, flags, computed data): add `frozen=True`.
- Keep mutable for builders/accumulators (Context, editor state).
- Canonical examples live in `vsg_core/models/`.

### Dict vs dataclass

- **New structured data → dataclass**, never raw dicts.
- **Existing dicts → convert only when you modify that code.** The repo still has
  ~140 legacy `Dict[str, Any]`; migrate gradually, don't sweep.
- **External JSON / tool output** (`mkvmerge -J`, `ffprobe`) → `TypedDict` at the
  parse boundary, convert to a dataclass internally.
- **Validated external input** (config, tool-output parsing that needs coercion)
  → Pydantic v2. Internal domain models & hot paths → stdlib dataclasses.
- **Simple key→value maps** are fine as `dict[str, ConcreteType]`.

### Serialized fields: Literal, not Enum

Fields that serialize to JSON (AppSettings, config) use **Literal type aliases**,
not Enums — JSON-native, no `.value`, type-checked. Shared aliases live in
`vsg_core/models/types.py` (e.g. `TrackTypeStr`, `AnalysisModeStr`, `SnapModeStr`).
All `AppSettings` fields must be JSON-native: `str` / `int` / `float` / `bool` /
`list` / `None`.

### Banned patterns (fix when you're already in that code)

| Bad | Good |
|-----|------|
| `Dict[str, Any]` | dataclass or `TypedDict` |
| `List[Dict[str, Any]]` | `list[SomeDataclass]` |
| `config: dict` | `config: AppSettings` |
| `**kwargs` passthrough | explicit parameters |

### Type organization

- **Shared across 2+ unrelated modules → `vsg_core/models/`**
  (`types.py` aliases, `media.py`, `jobs.py`, `settings.py`, `context_types.py`,
  `converters.py`).
- **Used in one subpackage → keep it local** (e.g.
  `vsg_core/subtitles/data.py`, `vsg_core/subtitles/edit_plan.py`).
- Rule of thumb: if you need to import a type into an *unrelated* module, move it
  to `models/`.

## Reference

- **`docs/plans/native-rewrite.md`** — the native rewrite: decisions, layout,
  dependency map, proof status.
- **`python/docs/README.md`** — exhaustive technical docs (analysis math, mkvmerge
  tokenization, pipeline phases, UI guardrails). Trust the code over its
  directory-tree section, which predates the current package split.
