# Video/Audio Sync & Merge

A desktop app that syncs and merges audio and subtitle tracks from several
releases of the same programme into one MKV file. It measures how far each
source is from the reference, you choose which tracks go into the output,
and `mkvmerge` muxes the result.

It is **analysis-first and manual-only**: delays are worked out before
anything is cut or muxed, and no track is ever picked for you.

The app is written in **C++23 with Qt 6**. It was ported piece by piece from
a PySide6 Python app, which is kept in `python/` as the reference it was
matched against. That tree is frozen.

## What it does

- **Measures each source against Source 1**, by cross-correlating their
  audio over the whole file (several methods; a GPU worker does the sums),
  or by the pictures. Tracks in different languages can be measured after
  the voices are separated out.
- **Shows what it found**: one delay, delays in steps, or drift; where in
  the file each delay holds; how sure it is.
- **Makes the audio ready itself, to the sample.** Lossless tracks become
  FLAC with the delay in their samples; other codecs are cut in their own
  codec on whole frames. `mkvmerge` never cuts audio.
- **Corrects a stepped source**: one whose delay changes at a few places
  because its video has frames the reference has not, or lacks some. The
  place of each change is found in the audio to the millisecond, the two
  videos' pictures confirm the frame count where they can be compared, and
  the edit is made where every corrected track is silent.
- **Works on subtitles**: text tracks (ASS, SRT, WebVTT) moved, rescaled to
  another picture size, restyled; image tracks (PGS, VobSub) moved without
  touching a picture, or read into text by OCR. A style editor with a
  preview. Frame-exact timing against the real time of every video frame.
- **Chapters, fonts and attachments** carried over, moved and tidied.
- **Checks its own output**: the merged file is read back and held against
  the plan (delays, codecs, lengths, flags, chapters, attachments).

## The programs

| Program | What it is |
|---|---|
| `vsg-gui` | the window (Qt 6 Widgets): the queue of jobs, a job's set-up, settings, the editors |
| `vsg` | the command line: every piece of a job as its own command (`vsg --help`) |
| `vsg-gpu` | a worker the other two start for GPU work; the only program that links torch |

Both front ends are written against one engine (`src/engine/engine.h`) and
nothing below it, so anything the window does can be run and tested from
the command line.

## A job, in order

```
analysis (the delay of every source against Source 1)
-> tracks taken out
-> stepping correction (when a source's delay changes in steps)
-> audio made ready
-> subtitles worked on
-> chapters and attachments
-> mkvmerge
-> the final audit of the output
```

A job is set up in its window: which tracks go into the output, in which
order, which is default or forced, and each track's and source's settings.
That set-up is the job's layout; a batch's jobs can share one by copy and
paste. Each job writes into its own folder under the output folder, with
its own log.

## Building

Linux. Every library is built from source in `libs/` (see
`libs/README.md`), except Qt 6 and enchant, which are the host's. The
host also needs nasm, pkg-config, cmake, meson, ninja, gperf, perl and
python3. MKVToolNix is used as installed.

```bash
./build.sh            # debug build, into dist/debug/
./build.sh release    # release build
./build.sh torch      # fetch the pinned libtorch (needed only for vsg-gpu)
./build.sh test       # debug build, then the tests
```

```bash
dist/debug/vsg --help
dist/debug/vsg-gui
```

Without torch everything but `vsg-gpu` builds. The models the app uses
(OCR, frame matching, source separation, speech) are not in the
repository; the Models window or `vsg models fetch` gets them.

## Where things are

```
src/gui/        the window
src/cli/        the command line
src/engine/     commands and events; a job and its steps
src/analysis/   correlation, delays, drift and stepping
src/stepping/   stepping correction
src/audio/      the edit plan, cuts in a codec, the FLAC finisher
src/subtitles/  subtitle files, frame grids, moves, styles, fonts
src/ocr/        image subtitles into text
src/mux/        the merge plan, mkvmerge's options, chapters
src/audit/      the final audit
src/jobs/       jobs, layouts and the set-up's rules
src/media/      probing, tools, frames, subtitles drawn on a picture
src/net/        downloads
src/gpu/        vsg-gpu
src/base/       settings, logging, exact types, Python's text and number rules
libs/           every library, built from source
tests/          pytest, unit checks, and the reference data from the Python app
python/         the old Python app, frozen, kept as the reference
```

A module includes only modules below it; the build and a test enforce it.

## Documents

- `CLAUDE.md`: the rules of the code base and how to work in it.
- `docs/later.md`: what is not built, not fixed or not settled.
- `docs/plans/native-rewrite.md`: the record of the port, piece by piece,
  with what was matched against the Python app and how.
- `libs/README.md`: every library, its release and how it was verified.
