# CLAUDE.md

Guidance for Claude Code (and any AI agent) working in this repo. Claude Code
reads this file at the start of every session. Keep it accurate and tight: if
the code contradicts a claim here, fix the file as part of your change.

## What this is

**Video/Audio Sync & Merge**: a desktop app that syncs and merges subtitle
and audio tracks from several releases of one programme into an MKV file.
It is **analysis-first and manual-only**: it measures each source's delay
against Source 1 (by audio cross-correlation, or by the pictures), the user
picks which tracks go into the output, and `mkvmerge` muxes the result.
Nothing is ever picked for the user.

**The app is the native one at the repo's root: C++23 and Qt 6.** It is in
daily use (since 2026-12-05) and is where all work goes. It was ported piece
by piece from a PySide6 Python app, which is kept in `python/`, frozen, as
the reference it was matched against.

Read next, as the task needs:

| Document | What it is for |
|---|---|
| `docs/later.md` | **the list to work from**: what is not built, not fixed, not settled. Remove an entry when it is done or decided; add what is found in use |
| `docs/architecture.md` | what every module holds, in full: read it before adding to a module |
| `docs/plans/native-rewrite.md` | the record of the port: every piece, what was matched against the Python app and how ("Where it stands now" at its top) |
| `libs/README.md` | every library: release, source, checksum, how it was verified |
| `.github/README.md` | the README for people; keep it true when what the app does changes |
| `python/CLAUDE.md` | the Python tree's own rules; read only when working in `python/` |

## The rules that must not be broken

These are what keep the code base in one piece. Rules 1 to 5 are enforced by
`tests/test_layers.py` and the build's include paths: breaking one fails a
test. The others are convention, so nothing stops you but this list.

1. **A module includes only the modules below it** (the table under "The
   modules"). Never add an include that points up or sideways to make
   something compile: the code is in the wrong module.
2. **A module below the engine cannot see the engine.** Plain inputs in, a
   result out. It knows nothing of jobs, steps, events or front ends.
3. **The front ends (`src/cli`, `src/gui`) call only the engine**
   (`src/engine/engine.h`) and `src/base`. Never a module directly.
4. **Each library is included by one module only**: torch in `src/gpu`; Qt
   in `src/gui`; FFmpeg, ffms2, zimg, libass in `src/media`; uchardet in
   `src/subtitles`; PCRE2, enchant in `src/ocr`; OpenCV in `src/ocr` and `src/analysis`; zlib in `src/ocr`
   and `src/base`; expat in `src/base`; libcurl in `src/net`.
5. **The engine includes no library** (the JSON header excepted, for worker
   messages).
6. **The engine decides, the modules do.** A step of the engine only says
   which module calls to make and in what order. If a piece of code could
   be run from the command line without a job, it belongs in a module.
7. **The GUI holds no rule.** What a window shows is an engine call's
   answer. A rule a window needs is written in a module, gets an engine
   call and a `vsg` command, and the window uses that.
8. **Every behaviour is a `vsg` command first.** Both front ends then have
   it, and it can be run and tested alone.
9. **`python/` is frozen.** No feature work, no fixes there. Do not read,
   search or load it at the start of a task: only when the maintainer asks,
   when a piece is being ported, or when native behaviour is compared with
   the Python app's.
10. **Do not add or bump a library, and do not restructure, without asking
    first** ("Working agreement").

## Commands

- **Build:** `./build.sh` (debug, into `dist/debug/`), `./build.sh release`.
- **Unit checks:** `make MODE=debug unit` builds `vsg-unit` (`./build.sh`
  alone does not rebuild it).
- **Tests:** `./build.sh test <pytest arguments>`, or, without the build,
  `VSG_MODE=debug build/venv/bin/python -m pytest -p no:cacheprovider
  tests/test_x.py`. **Run the tests of what a change added or touched, not
  the whole suite** (it takes half an hour in each build); the whole suite
  is run when the maintainer asks.
- **Format / lint:** `./build.sh format` (clang-format; it re-wraps lines),
  `./build.sh lint` (clang-tidy). Format the code you touched before a
  commit.
- **torch:** `./build.sh torch` fetches the pinned libtorch (version in
  `mk/torch.mk`) into `/opt/libtorch/<version>/`; `local.mk` (not committed)
  may set `TORCH_DIR`. Without torch everything but `vsg-gpu` builds.
- **Run:** `dist/debug/vsg --help`, `dist/debug/vsg-gui`. Options go
  **before** the command: `vsg --config x.toml --set group.key=value
  analyze a.mkv b.mkv`. `vsg --json` gives every event as a line of JSON.

## The modules

One engine, two front ends, one GPU worker. A module may include the
modules named after it and no others (this is `MAY_INCLUDE` in
`tests/test_layers.py`; the full description of each is in
`docs/architecture.md`).

| Module | What belongs in it | May include |
|---|---|---|
| `src/gui` | the Qt windows; no rules | engine, base |
| `src/cli` | the command line: arguments, usage text, events as text or JSON | engine, base |
| `src/engine` | commands and events; a job, its steps and their order; the workers' launcher | every module below |
| `src/audit` | the final audit of a merged output; where debug output goes | base, media, mux, audio, analysis, subtitles |
| `src/stepping` | stepping correction: seams, edit lists, checks against Source 1 | base, media, analysis, audio |
| `src/ocr` | image subtitles into text; the OCR folder's files; the dictionary editor's rules | base, media, subtitles |
| `src/analysis` | audio decode for correlation, delays, groups of delays, drift and stepping diagnosis, source separation's bookkeeping, the frame matcher | base, media |
| `src/audio` | the edit plan, sample arithmetic, cuts in a codec, the FLAC finisher, which way a track goes | base, media |
| `src/subtitles` | subtitle data and files, frame grids, moves, styles, fonts, the style editor's document | base, media |
| `src/mux` | the merge plan, mkvmerge's options, extraction, chapters, attachments | base, media |
| `src/jobs` | which files make a job, layouts, the rules of a job's set-up | base, media |
| `src/net` | downloads; the models' list | base |
| `src/media` | probing, the tool runner, mkvmerge -J, frames and their index, subtitles drawn on a picture | base |
| `src/gpu` | `vsg-gpu`: everything that needs torch | header-only files of base |
| `src/base` | log, folders, errors, message numbers, settings, exact types, processes, Python's text, number and JSON rules | nothing |

Also: `libs/` (every library, built from source), `mk/` (the build rules),
`tests/` (pytest driving `vsg --json`; `tests/unit/` for `vsg-unit`;
`tests/reference/` scripts that run the Python app; `tests/data/` their
output).

## Where does new code go?

Decide this before writing anything. When two rows fit, the lower module
wins: put the rule as low as it can live.

| What you are adding | Where it goes |
|---|---|
| A rule about subtitle text, times, styles or fonts | `src/subtitles` |
| A rule about audio samples, cuts or delays in a track | `src/audio` |
| How a delay is measured or chosen from the windows | `src/analysis` |
| Anything about a stepped source's correction | `src/stepping` |
| What the output's tracks, flags or mkvmerge options are | `src/mux` |
| What a job's set-up allows, a layout's contents | `src/jobs` |
| A check of the merged output | `src/audit` |
| Reading a media file, running a tool, decoding a frame | `src/media` |
| Anything that needs torch (a model, a GPU sum) | `src/gpu`, asked through the engine's worker launcher |
| Fetching a file | `src/net` |
| A setting, a message number, a text or number rule of Python's | `src/base` |
| The order things happen in a job; when a step is skipped or fails | `src/engine` (the step), calling the modules |
| What a command prints; how its arguments are read | `src/cli` |
| A control, a window, how an answer is drawn | `src/gui`, drawing an engine call's answer |

A file's header comment says what the file is for, in plain words. A new
file goes beside the files of its kind and is named for the thing, not for
the task that added it.

## How to add things

Each of these is a list of every place to touch. Doing some of them and
not the rest leaves a thing half-wired, which is the usual way a change
goes wrong here. `vsg stepping seams` (`src/stepping/seam.h`,
`Engine::stepping_seams`) is a small recent example of the first one.

### A `vsg` command

1. **The work, in a module**: a header that opens with what it is for, and
   its `.cpp`. A function that can fail returns `Result<T>`. What it says
   as it goes it writes into a `std::vector<std::string> &log` (or notes)
   that the caller logs: a module does not log by itself.
2. **A unit check or a test of the module's result** (`tests/unit/test_*.cpp`
   with `TEST(...)`, or a pytest that drives the command).
3. **The event** it answers with: a struct in `src/engine/events.h`, added
   to the `Event` variant's list at the end of that file.
4. **The engine call**: declared in `src/engine/engine.h` with a comment
   saying what it does; written in the engine's `.cpp` of its kind. It
   begins with `begin()`, sends its event with `send(...)`, and ends with
   `finish("<command name>", status)`. Errors go through `log_error`.
   Tools are run with `media::run_tool`.
5. **The event as text**: `text_of(const Event... &)` in
   `src/engine/text.cpp`.
6. **The event as JSON**: `to_json(const vsg::Event... &)` in
   `src/cli/main.cpp`.
7. **The command line**, all in `src/cli/main.cpp`: the usage text at the
   top (what `--help` prints), the row of `kCommands` (its argument counts
   and its short usage), and the call in `main`.
8. **A new option** is read where the others are and described in the
   options list of the usage text.
9. Run it on a real file, then the tests of what was touched.

### A message number

Every warning and error has one (`Msg` in `src/base/msg.h`), never reused.
Add it at the end of its group. Tests check the number, not the wording.

### A setting

1. A row in `src/base/settings.cpp`: group, key, kind, default, range or
   choices, and a help text that says what the setting does, its default
   and what to choose. The help text is the window's tooltip.
2. `tests/test_settings_file.py`: its default in the list.
3. **If the Python app has a setting of that name**, the settings window
   shows it by itself; take its name off `NOT_BUILT` in
   `tests/test_gui_settings.py`.
4. **If it is the app's own**: a row in `kNative` of
   `src/gui/SettingsLayout.cpp` (tab, box, label), its name in
   `NATIVE_ONLY` of `tests/test_gui_settings.py`, and the count of settings
   there raised by one.
5. Read it where it is used with `settings_.get_bool`, `get_number`,
   `get_int` or `get_text`. A module below the engine is handed the value;
   it does not read settings.

### A step of a merge

A function of the engine that takes the job's record
(`src/engine/job_run.h`) and says how it ended; its check comes with it.
`vsg merge --stop-after <step>` ends a job after it and keeps the work
folder. What the step works out belongs in a module. A step that is not
built is said by the job (message 567), never passed over in silence: a
job that asks for it is not started, or its result carries a note. Its
progress mark is in `src/engine/analyze.cpp`. A step's lines are the Python
app's, in its order, but for the app's own (see "When the app goes its own
way").

### A check of the final audit

A function of `src/audit` (a port of one Python auditor: its lines, in its
order), a row of the table in `src/audit/audit.cpp`, and cases in
`tests/reference/gen_audit.py` (the Python auditor class run on written
jobs and tool answers). What a step must hand the audit travels in the
job's record. A check that is not built stays in the table without a
function and in `NOT_BUILT` of `gen_audit.py`: the job then names it
(message 567); building one takes it off both.

A check that is the app's own (no Python auditor behind it) is not a row of
that table: it runs after the table's checks, behind a setting, so the
reference cases never see it (`src/audit/content_check.cpp`, the tracks'
content, behind `mux.verify_track_content`; `tests/test_job.py`'s `vsg`
turns it off for the comparisons with the Python job).

### Something the user can do in a job's set-up

A rule in `src/jobs/setup`, a step of the steps file
(`vsg --steps <file> setup`), an engine call in `src/engine/setup.h` (plain
calls: they hold nothing and run nothing), and a control that calls it. The
window is given a set-up by `Engine::setup`, every click asks a rule what
it means, and the rows are drawn again from the set-up. **The layout is the job's blueprint**: whatever a set-up or an
editor changes is saved in the layout and applied by the job from it.

### A window or a control

It shows an engine call's answer and holds no rule (rule 7). It gets a step
of `vsg-gui --test-script <file>` and a field of `state`
(`tests/test_gui_window.py`). The GUI is built with `QT_NO_KEYWORDS`:
write `Q_EMIT`, `Q_SIGNALS`, `Q_SLOTS`.

### A module

Only when nothing fits, and after asking. It needs a row in `MAY_INCLUDE`
of `tests/test_layers.py` (the test fails until it has one), its build
rule in `mk/modules.mk`, a row in the table above and a section in
`docs/architecture.md`.

### A library

Ask first. Its source goes in `libs/`, pinned, built by `./build.sh`;
record it in `libs/README.md` (release, source, checksum, how it was
verified). One module includes it (rule 4), and `LIBRARIES` in
`tests/test_layers.py` says which.

## Code style

Follow the code that is there. When this section and the code beside your
change disagree, do as the code beside it does and fix this section.

### Formatting

- **`./build.sh format` formats; you do not.** clang-format with the repo's
  `.clang-format` (LLVM style, 4 spaces, 120 columns, `const T &name` and
  `T *name`). Never hand-align, never argue with what it gives. It covers
  `src/` and `tests/unit/`, never `libs/`.
- **Warnings are errors** (`-Wall -Wextra -Wconversion -Wshadow -Werror`),
  and the debug build runs with the address and undefined-behaviour
  sanitizers. A conversion that narrows is written out with `static_cast`.
- `./build.sh lint` (clang-tidy, `.clang-tidy`) for a wider look.

### Names

- **Files**: `snake_case.h` and `.cpp` in every module; `PascalCase` only in
  `src/gui`, where a file is a Qt class (`SettingsDialog.cpp`).
- **Namespaces**: `vsg::<module>` (`vsg::stepping`, `vsg::audio`); the
  engine is in `vsg`.
- **Types** `PascalCase`; **functions and variables** `snake_case`;
  **constants** `kName`; **members** end in an underscore (`settings_`).
- **Header guards**: `VSG_<MODULE>_<FILE>_H`.
- **A name says the thing**, in the app's own words (a seam, a kept
  original, a set-up), not the task that added it and not a word made up
  for the occasion.

### Comments and wording

- **A header opens with what the file is for**, in plain sentences: what it
  does, and why it is done that way when that is not obvious. A port names
  the Python file it is a port of.
- **Comments say why**, not what the next line does.
- **Log lines, messages and help texts are written for the person using
  the app**: plain words, what was looked at, what was found, what was
  done. A setting's help text says what it does, its default and what to
  choose.

### Values, errors and numbers

- **Errors are values:** a function that can fail returns `Result<T>`
  (`src/base/error.h`) with a message number from `src/base/msg.h`.
  Exceptions are for programming errors, not for a missing file or a
  failed tool.
- **Every warning and error has a message number** (`Msg`), never reused.
  Tests check the number, not the wording.
- **Exact types** (`src/base/types.h`): `Ms`, `Ns`, `Frames`, `Samples`,
  `Rational`. No floating point for anything on a discrete grid; no bare
  `int64_t` for a time or a count in an interface.
- **Maths functions whose last digit matters go through
  `src/base/crmath.h`** (`cr::sin`, `cr::tan`, `cr::log10`, ...: CORE-MATH,
  always the nearest double). The system's are not always right in the last
  digit and change with the CPU. `sqrt` is exact as it is.
- **No fused multiply-add** (`-ffp-contract=off`): float arithmetic gives
  the same bits whatever CPU the build targets.
- **Events are typed structs** (`src/engine/events.h`); text and JSON are
  renderings of them. A new event needs both.

### Processes, logs and folders

- **Tools are run with `media::run_tool`**, which goes through
  `run_process` (`src/base/process.h`): children die with the app, cancel
  is honoured, how a child ended is always reported, and every tool run is
  logged the same way.
- **The app log is not a job log.** It takes warnings, errors, what
  libraries say and the lines written for it (`log_app`: a start, a
  command's end). What a command does step by step goes to the front end
  and, in a job, to the job's own log files. The command line adds to
  `logs/vsg.log`; the window starts a file at every start.
- **A folder the app uses is asked of `resolve_folders`**
  (`src/base/folders.h`), never put together from the program's folder in
  place: `.config` next to the programs (settings, logs, OCR lists, fonts,
  models), `sync_output`, `temp_work`. `vsg folders` lists them.
- **A job writes into its own place**: a folder under the output folder (a
  batch's jobs share one, a job added alone has its own), its log there (a
  merged batch's logs are zipped, `log.archive_logs`), what its debug
  settings ask for under `<its folder>/debug/`, made when something is
  written (`src/audit/debug_output.h`), and its work folder under the temp
  folder, removed when the job ends. A job's layout is kept apart from all
  of that (`temp_work/job_layouts/<job id>.json`), so outputs can be
  deleted and a job run again.

### Tests

- **A test's name is a sentence saying what must hold**
  (`test_a_silence_at_the_change_is_the_seam`).
- **pytest drives the real programs**: `vsg --json` through
  `tests/helpers.py`, the window through `vsg-gui --test-script <file>`
  (steps that do what a user would; `state` gives what the window shows as
  JSON, `snapshot` a picture). Small pure rules get a `TEST(...)` in
  `tests/unit/` (`vsg-unit`).
- **Tests are for results.** One compact test for a behaviour; none for the
  wording of a label or a tooltip.
- **Run the tests of what a change added or touched, not the whole suite.**
- **Break the rule once on purpose** to see a new test fail, then put it
  back.
- **Tests never write to the system temp folder** (it may be a RAM disk):
  pytest's temp files go to `build/pytest-tmp`.
- **No test fetches from outside this machine** (see "Libraries").
- **Reference data is made by a script and committed**
  (`tests/reference/gen_<piece>.py` writes `tests/data/<piece>.json`); it
  is never edited by hand.

### Commits

- **To the branch you were given, never to `main`**; commit or push only
  when asked.
- **The first line says what is now true**, in plain words, lower case, no
  prefix ("a job added alone leaves no empty debug folders behind"). The
  body says why, and what it was tried on.
- One change, one commit: a fix and its test together; documents with the
  change they describe.

## When the app goes its own way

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
  on the CPU when there is one. GPU work is pinned to one device (the
  `gpu.device` setting; `HIP_VISIBLE_DEVICES=0` when a script is run by
  hand). Machine-specific paths and overrides belong in `CLAUDE.local.md`
  (not committed), never in this file or in the repo's data.
- **The Python app runs an older torch than the native app**: see "torch
  package" in `docs/plans/native-rewrite.md` before comparing GPU results
  between them.
- **`./build.sh` does not rebuild `vsg-unit`** (`make MODE=debug unit`
  does), and **`./build.sh format` re-wraps lines**: an edit script that
  matches text across lines must be written against the file as it is now.
- **Tests are for results**: a behaviour gets one compact test; wording of
  a tooltip or a label gets none.

## Porting a piece of the Python app

1. Read the Python code and port it into a module, keeping its rules (a
   comment says which Python file it is a port of).
2. Write `tests/reference/gen_<piece>.py`: it runs the Python app on inputs
   that cover every rule and every edge (exact halves, empty, odd text), plus
   seeded random ones, and writes inputs and Python's outputs to
   `tests/data/<piece>.json`. Commit that file.
3. Write the test that requires the native output to equal Python's for every
   case. Then break the native rule on purpose once, to see the test fail.
4. Record the piece under "Ported and matched" in the plan.

**The references of a job** are the Python job itself, run on made files:
`tests/reference/gen_analyze.py` for the analysis; `gen_job.py` for a merge
up to a step (it stops the Python job before the first step that is not
built: move `STOP_BEFORE` on with each step); `gen_job_stepping.py` and
`gen_merge_stepping.py` for a job with a stepped source (on
`stepping_job_media.py`'s files); `gen_merge.py` for a merge to its output
file, whose outputs are taken apart again (`job_media.output_facts`).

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

## Libraries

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
- **No giant diffs.** Format only the code you touched (`./build.sh format`
  re-wraps whole files: look at what it changed). Never mass-reformat or
  reorganise the repo.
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
