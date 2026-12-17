# Later

What is not built, not fixed, or not settled, kept in one place so that it
is not lost while the app is in use. **This is the list to work from**, not
the rewrite plan (`docs/plans/native-rewrite.md`), which is the record of how
the port was done and will be retired.

How to keep it:

- An entry is **removed** when it is fixed, built, or decided for good (say
  so in the commit). An entry that is decided "leave it" moves to the last
  section, with the reason, so that it is not asked again.
- A new thing found while using the app is **added** under the section it
  fits, with the date and, where there is one, the file or job it showed on.
- Numbers in brackets like (K183) are the item's number in the plan's
  "Python behaviour kept as it is" list, where the full account is.

Last gone through: 2026-12-06.

## 1. Features not built

Each was set aside by the maintainer; none is needed for his usual jobs.

- **The picture map: what is left** (experimental; subtitles of another
  release onto an interlaced or telecined Source 1). Built: `vsg picture-map`
  (the map), `vsg picture-map-apply` (a text subtitle's times moved by it),
  and in a job behind `video_verified.picture_map` (off by default; Settings,
  Subtitles, the Video-Verified box): in video-verified mode, for a Source 1
  that is MPEG-2, interlaced or soft-telecined, every other source's frames
  are mapped onto it, its text tracks are moved by the map and its image
  tracks by the map's one move (a file with parts: the audio's delay). The
  research version it is held to is in
  `~/Desktop/Makemkv/Tests/Intelaced/picture_map_v1`. Not built: VobSub and
  PGS by the map itself; a real check of its own before it writes (the one
  there is loose: 80 % of the frames found, 20 clear changes); the check on
  the pictures and the flags for near-ties (on an encode about 1 frame in
  100 tips on a thousandth of a point of the laying); the pulldown check; a global
  shift (the map is not made then); a progressive Source 1 with an
  interlaced other source (never run); PAL; a debug folder of its own (its
  files go into `debug/sliding_verify`: each job's map in
  `<Source 1>_<source>_picture_map`, and for each text track a report to
  read, `<track>_picture_map.txt`, beside the JSON one). The gate is "Source 1 is stored as
  fields in any way": a purely soft-telecined Source 1 comes to the map too;
  to be narrowed if that proves a nuisance (maintainer, 2026-12-10). A line
  whose picture begins on a stored frame's second half is written for that
  half: exact with a deinterlacing player, one stored frame late without
  one (the woven frame shows without the line; seen on Samurai's episode
  titles). To try as a choice, not built: start such a line on the whole
  woven frame (then a half early when deinterlaced). A frame of three
  halves (soft telecine) is not thought through: a deinterlacer makes two
  fields of it, the second at the middle of its time. Run so
  far on Samurai (a whole season by the maintainer, 2026-12-10), Yumeria,
  Princess, and Rosario's first episode (1080i) through the commands. A
  line's times are put by one shift first and then on their frames
  (`video_verified.picture_map_shift_first`, on): judged by eye on a few
  lines only; a sign that comes on inside a shot where an encode has a
  frame out of place stays on the shift, up to a frame off (none seen). A
  progressive pair is not to come to the map but when its source is
  stepped, and only after that is proven on a stepped pair: every frame
  matched, nothing skipped but black frames at the joins (maintainer,
  2026-12-10; no such pair at hand).
- **Drift correction** (PAL and linear). Found and reported, not corrected.
  Disconnected in the Python app as well. Our FFmpeg already has Rubberband
  for it.
- **The two Post-Merge switches** (normalize timestamps, strip tags): greyed
  rows in the settings window.
- **The frame sync exclusions window** (a job's set-up).
- **mpv as the style editor's player.**
- **The style editor's preview**: a video whose pixels are not square, and a
  script's "YCbCr Matrix".
- **The visual check of video-verified sync**, and its picture-size setting
  (two greyed rows).
- **Other backends and models**: four more frame-match backends (SSCD mixup
  and pHash are built, the two in use), the Roformer separation models,
  other OCR engines.
- **The fonts library, what is left of it** (built 2026-12-05:
  `src/subtitles/font_library.h`, `vsg fonts tidy` / `vsg fonts add`, a job
  keeping the fonts it finds, the Fonts window, the versions named in the
  style editor's list):
  - `vsg fonts add` and the window's Add take files and folders, not an MKV
    (a job takes the fonts out of its sources and keeps them by itself).
  - A tidy while configured jobs wait: a layout keeps the path of a
    replacement font's file, which a tidy may rename. No warning yet.
  - The settings window's fonts button is the Python window's "Scan", in the
    OCR tab; the Tools menu has the window too. A place beside "Fonts
    Directory" may be the better one.
  - The lists and the sample are drawn by Qt, so they show a font's shapes,
    not a subtitle line as libass lays it out. A file that is no font is
    still offered in "Default Font" under its file name, as in the style
    editor's list.
  - Not tried on real jobs yet: the first real batch with attachments will
    show what a job keeps.
- **One settings button**: "Remove Invalid Config Entries".
- **Taking the Python app's `settings.json` over**: the native app starts
  from the defaults; a command that reads the old file was offered, not
  built.

## 2. To work on later (known, decided to wait)

- **An output folder on another drive** (code review, 2026-12-17, #3; the
  maintainer's outputs are on the drive of the temp folder). The merged file
  is made in the temp folder and moved to the output folder; on another
  drive it cannot be moved and is copied straight over the final name
  (`merge_output`, `src/engine/merge.cpp`), so a copy cut short or a full
  drive leaves a part file there in the place of a good one. To do: copy to
  a name beside it, then rename it into place.
- **Removing one of two copies of a job in the queue** deletes the layout
  the other copy uses too (code review, 2026-12-17, #16; it needs the same
  job added twice). To do: delete a layout only when no job left in the
  queue uses it.
- **Outside subtitle files, the rest of what the code review found**
  (2026-12-17, #7, #8, #34; beside the pasted-layout entry above; the
  maintainer seldom adds outside files): two outside files of one name
  share one copy in the work folder (the second replaces the first, and
  both output tracks have its lines); a signs track made from the second
  outside file can take the first's file and timing (every outside track
  is "External", track 0); an outside WebVTT file is read but cannot be
  written, so a job that works on it fails at the subtitle step, after the
  analysis and the audio.
- **A signs track with no styles chosen** (code review, 2026-12-17; not a
  big deal for the maintainer). A row made by Create Signs Track keeps the
  styles picked in the style editor; merged before any are picked (the row
  says "Needs Config"), the job keeps every line, so the output has a
  second full dialogue track named as signs, and the job does not say so.
  And with the filter on "Include" and nothing ticked the editor shows no
  dialogue kept while the job keeps all of it (`kept_lines` in
  `src/subtitles/editor.cpp` against `apply_style_filter` in
  `style_ops.cpp`): one rule for both, and a note on the job (or the job
  refused) when the row was never set up. The "Needs Config" badge's rule
  is in the window (`SetupDialog.cpp`), against rule 7.
- **A layout pasted across a batch keeps the first episode's external
  subtitle file** (code review, 2026-12-17): `rows_for_target`
  (`src/jobs/layout.cpp`) gives a pasted row the other job's file only for a
  source of the same name, and an outside file's source is "External", so
  every pasted episode would get episode 1's subtitles, with no warning. The
  maintainer seldom adds outside files; to do if they come into use more,
  without changing layouts more than that needs: leave such a row out of
  pasted copies and say so, or take the other episode's file where its name
  follows the episode's.
- **A stepped source's subtitles moved part by part, by the pictures' map**
  (talked over 2026-12-06, not built; the maintainer used the fan subtitles
  of another source for the batch at hand). The picture comparison at the
  seams gives a map from the source's frames to Source 1's (DanMachi 1: level
  to frame 2805, then 1 frame, then 2 from frame 15562). Tried by hand on
  that episode's two PGS tracks: of 569 timed pieces, every one where the
  picture moves lands on its right frame when moved by the map (375 of 375),
  and on the wrong one when left; none lies across a seam. **But 4 pieces at
  the end are 11 frames off**: Source 1 holds its end card longer, after the
  last audio the analysis measures, so no seam is ever asked for there. What
  it needs to be safe, and only where the videos can be matched frame for
  frame: the map from the seams; then every subtitle piece's frame compared
  with its mapped frame on Source 1; where they differ, the offset looked for
  nearby and taken as a further part when it holds from there on; and when a
  piece still does not land on its picture, the track is not moved by parts
  at all and the job says so. Times only, no picture or palette touched, text
  and image tracks alike; the sections follow the pictures' seam, not the
  audio's (0.2 s apart on DanMachi 3 and 8). To settle when built: a piece on
  screen across a seam; a source that has frames more (time taken out can put
  two pieces out of order).
- **The seam's way through a whole job has no test on made files.** Its three
  parts are tested alone (`tests/test_stepping_seams.py`,
  `tests/unit/test_sequence.cpp`, `test_place.cpp`) and it is tried on real
  jobs. Wanted: one made stepped pair run as a job with
  `analysis.stepping_seam_placement` on (the cut in the made silence, the
  track corrected, the kept original a FLAC at 0), and one where a merged
  track sounds through the seam (the correction not made, the note there).
  The maintainer: not now (2026-12-06).
- **A finer check of a corrected track.** A cut is checked by six one-second
  windows round it and the trial by the analysis' windows; both passed a
  track with 12 s one frame off on the Python rule's cut (the six windows
  caught it, as a note; they now stop the correction). The seam scan run
  over the corrected track at every seam, and over the first part, would say
  it to the millisecond. Not built.
- **Audio taken out at a seam** (a source that has frames more after its
  start) is in the placement rule and its unit check, and has not come up on
  a real file: DanMachi only ever lacks frames.
- **`tests/test_stepping_speech.py` looks for the Silero model under the old
  Python app's folder** when `VSG_SPEECH_MODEL` is not set, and 24 of the 31
  stepped-job cases are then skipped without a word. Run them with
  `VSG_SPEECH_MODEL=<the app's .config/models/silero_vad/silero_vad.jit>`.
  Belongs with the machine's paths below.
- **A stepped source's subtitles moved by the edit list.** Never right in the
  Python app; ported as it is and **off unless set on**. What is wrong: a
  line is moved only by how much the delay changed since the first part, and
  mkvmerge is then told to apply no delay, so the source's own delay is lost
  unless it is 0 (K206); image subtitles (PGS, VobSub) are not moved by the
  edit list at all; with only subtitles of a stepped source in the output, a
  correction that ends without an edit list fails the job (K204). Smaller
  things about stepping's order in the job: K207.
- **GCC-SCOT and Whitened Cross-Correlation** were meant to differ from
  GCC-PHAT. As the code stands all three are the same division and give the
  same delay (K15).
- **Source separation**: the model is given 48 kHz audio as if it were
  44.1 kHz (K20). No problem seen; to be tested on real files, with and
  without resampling. With it: one bad five-minute piece drops the whole
  separation with only a log line (K21); a stem's level can step from one
  piece to the next (K22); the result passes through 16 bits (K23).
- **VideoDiff**: to be reworked to be more like video-verified sync. Until
  then it is as the Python app has it, with a silent fall-back to 23.976
  frames a second when ffprobe's rate cannot be read (K19).
- **Positive-only sync mode and the global shift**: the maintainer uses
  "allow negative" (Source 1's video stays at 0, everything else moves to
  it) and may remove the other mode. Known wrong in it: the unrounded shift
  ignores Source 1's container delays (K12); another source's chapters come
  out late by the shift (K180).
- **Spectrogram Correlation** can report a delay of 0 with high confidence
  on files the other methods agree about (K16). Only for multi-analysis.
- **An OCR line's box is only as good as the model's, where the model cuts
  it short** (2026-12-07, left as it is by the maintainer's word: the text
  is what matters, originals are kept and fan subtitles used where there
  are any). The model runs in 16-bit floats in both apps (its weights are
  published in 16-bit). On 256 real DVD pictures the fast way, the exact
  way and the same weights with 32-bit arithmetic read the same words on
  every one; of 434 boxes the fast way differs from 32-bit on 55 and the
  exact way on 53, by 1 to 3 of the model's thousandths (about half a
  pixel each): neither is the closer one. The box is then shrunk to the
  pixels inside it (`src/ocr/reading.h`, step 3) but never grown: on
  Magikano 1, subtitle 22, "of the Yoshikawa family" has ink to row 341
  and the model's box ends at 337 (fast) or 338 (exact), the tails of the
  letters cut off. If it is taken up: let the pixels set the edges both
  ways (grow to the ink, stopping at an empty row or column and at
  another line's box), which gives the same box however the model is run;
  as a script on real tracks first, to see how many boxes grow and
  whether any run into a neighbour. How common a cut-short box is has not
  been counted. Scripts: `ocr_precision_modes.py`, `ocr_attention_modes.py`
  in the maintainer's layouts folder.
- **How the OCR model is run** (exact, or the faster fused kernel); **the
  pixel-check counts**, kept only with debug output on (K75); **a fading PGS
  subtitle's end**. Parked 2026-11-28.
- **32-bit or 64-bit floats in the correlation**: measured, no delay
  differs; 32-bit kept for now.

**Agreed, small, not done yet (log lines only; they are in six of the test
references, so each needs those made again):**

- **A track that starts with silence logs "[DECODE RAW] WARNING: First bytes
  decode as ASCII"** (K14). The check looks for a text error message where
  audio should be, and all-zero bytes pass it. To fix: no warning when the
  bytes are all zero. It hides no real error: an error message is never all
  zero bytes.
- **The stepping diagnosis always says "All delays INCREASE (accumulating
  lag = missing content)"** (K17): it sorts the groups by delay before it
  looks at the jumps. To fix: look at the jumps in time order, so that the
  line says increase, decrease or both as the source really has it.

- **This machine's paths in the repo** (found 2026-12-05, set aside by the
  maintainer until the fonts library is done). No code, test script or build
  file names one. Seven reference data files do, in recorded log lines of
  the Python job that name the tools by full path (`tests/data/job.json`,
  `merge.json`, `job_stepping.json`, `merge_stepping.json`, `analyze.json`:
  1,746 lines; `video_verify.json`, `stepping_verify.json`: 6), and one line
  of `docs/plans/native-rewrite.md` names the Zetman folder. Likely, not
  proven: some of the tests that read those files pass only with the
  checkout at this path. The fix: the reference scripts write `{ROOT}` for
  the checkout's path and the tests put their own in; the data files get
  the same by a script (no Python job run again); the plan's line loses
  its path; then the tests of those files are run (some need the GPU).

- **The settings window against the Python window, what is left** (gone
  over 2026-12-05; the tips, the two lists, the grey lines and the rows
  that follow other rows were put back then):
  - Some lists show the setting's stored word where the Python window
    shows a fuller name ("none" for "None (Use Original Audio)", the
    backends' ids).
  - "Separation Model" lists the app's own separation models (one), not
    every model file a user puts into the folder.
  - Every setting's tip was written again as one text (what the option
    does, its choices, what to leave it at), from the Python window's tip
    and the app's own help. Written in one go and not yet read by the
    maintainer: a tip that is unclear or wrong is to be said and put right
    in `src/base/settings.cpp` (the same text is the comment in vsg.toml).

- **Rescaled signs that land in the black bars** (Elf 17, 2026-12-05): a
  sign that followed a pan past the edge of its own 4:3 video was hidden by
  that edge; put on a 16:9 Source 1, the part past the picture is drawn in
  the bar. The Python app does the same (the rescaled file is byte for byte
  its). The final audit reports the moments. A fix was talked over and left:
  a clip to the picture's area on lines when a rescale adds bars (a line
  can carry one clip only: one with a drawn or an inverted clip of its own
  could not take it). It would alter a large share of a script's lines.

- **Attachments by checksum.** The audit holds a font in the output against
  its file by name and size only. The track content check
  (`mux.verify_track_content`) could take the attachments out of the output
  and compare them byte for byte; put off when the check was built
  (2026-12-06).
- **A video's damage in a source that has no checksum from its rip.** The
  track content check proves the output holds what the source held; it
  cannot say a web file or an encode was whole when it came. Only decoding
  it and watching for errors would, and not reliably. Not built.

## 3. To look at when it shows on a real file

- **One track added twice as two ordinary rows** (code review, 2026-12-17,
  #9; the maintainer does not add a track twice, the only double use being
  a signs track made with Create Signs Track, which has its own copy). The
  job takes a track out of its file once, and two rows of it work on that
  one file: the second reads what the first saved, a delay put in by the
  app is put in twice, and both output tracks carry the second row's
  version (`src/engine/merge.cpp`, the tracks taken out; the subtitle step
  saves over the file it read). Two outside files of one name share one
  copy in the work folder the same way (#7). To do if it is ever wanted:
  each row after the first its own copy.
Not met on the maintainer's files so far. When one shows, note the file here.

- **Track content check: codecs not tried yet** (`src/audit/content_check.cpp`,
  the lists `kTried` and `kTriedAsFile`). The audit says "has not been tried
  with this check yet" for a codec outside the lists, with what it found, and
  does not count it. When one shows on a real file: run the round trip
  (`checksum_trial.py`, `checksum_file_vs_track.py` in the maintainer's
  layouts folder: mkvextract, mkvmerge, compare), and add the codec when it
  holds. Not tried on real files: TrueHD, E-AC-3, VC-1, SRT, MP2, 32-bit
  PCM, MPEG-4 part 2 (all of these came through the same on the tests' made
  files), Vorbis and ALAC (which did **not** come through the same on the
  made files: look at why before adding them). A file a step writes that
  has no form yet: `.srt` (the text without numbers and times), `.aac` (a
  header on every frame that a Matroska track has not), `.eac3`, `.thd`.

- **The audit's "Display aspect ratio mismatch"** on a video whose shape the
  container stores as whole pixels ("16:9" against "427:240"): the two are
  compared as text (K183).
- **The audit's "Codec mismatch" on an untouched track**: seen on MP2, ALAC,
  SSA and MPEG-4 video from an AVI; a codec the check's list does not know
  (K182). When one shows: check that codec and add it.
- **The audio sync check on a Vorbis or ALAC track cut by mkvmerge**
  (K189).
- **A source ffprobe calls 20-bit made into a FLAC** (K11): the finisher
  asks for 20 bits and checks for 20, and this ffmpeg writes 24 whatever is
  asked, so the check would refuse it and the original track be kept. Never
  seen: disc audio is 16 or 24 bits, padded where need be.
- **A floating-point PCM track**: mkvextract cannot take it out, and the job
  fails (K167).
- **An audio track of another source that starts at another time in its
  file** than the track the delay was measured on: the difference is not
  applied; the audit reports it (K164).
- **One font in two files that differ**: both are attached and the audit
  reports the pair; which to keep waits for a real case.
- **A complaint from ffprobe in the same text as its answer**: fixed for
  the track list (the set-up window's details). The other places that read
  ffprobe's JSON (the audio step's look at a track, the final audit, the
  video properties) still take the mixed text as it comes; a file that makes
  ffprobe complain there would lose that answer.
- **A video that names no colour matrix** is read as BT.601 for frame
  matching (K47); **"Reverse PAL"** in the video properties looks the wrong
  way (K38, a log label).

## 4. Open questions

- **DanMachi 13 (US disc): all four audio tracks are tagged English**, so the
  analysis measures an English track against Source 1's Japanese. The step
  was still found (2026-12-06, analysis only); the job's correction of that
  episode has not been read. A file whose tags are wrong needs the track
  picked by hand in the source's settings.
- **DanMachi 8, Source 3 (the fan release whose subtitles are used): its
  video has one frame more than Source 1's (34097 against 34096)**, and
  video-verified sync finds it level at the first three places it looks
  (to 32 % of the file) and 1 frame off at the other six. It takes the
  -1 frame of the six ("LOW confidence, 6/9"), so the subtitles of the first
  third are a frame off, and the frame audit counts about 930 and 1035
  "duration issues" on the two tracks. One delay cannot be right for a
  subtitle source whose video steps: this is the same thing as "a stepped
  source's subtitles moved part by part" above, met on a source whose audio
  does not step (its audio is Source 1's). Seen 2026-12-06; not looked into
  further (where the frame is, whether other episodes have it).
- **Differences in the pictures after the last audio** (DanMachi: every
  episode's end card, 1 to 24 frames; seven episodes open with 23 or 24
  frames of the US disc's own). The audio is not corrected there, by the
  maintainer's word (nothing to hear); it matters only for subtitles (above).

- **Zetman 1, the last 13 seconds**: on the merged file the corrected
  English track measures -45 ms against Source 1 there, on two windows only
  (the edit list is the Japanese track's, put on every track of the source).
  Parts 1 to 3 are right. Not settled.

## 5. Not verified

- **Next, by the maintainer's word (2026-12-07):** set the tests' Python
  environment up again so that the references run on the deployed Python
  app's own venv, and delete the two doubled environments of about 30 GB
  that were kept for the port (the native app needs about 2 GB beside
  torch's 7). List what would be deleted and get a yes first.
- VobSub through a real job: once (Magikano 1, 2026-12-07: two VobSub
  tracks read by OCR again from an output the Python app made on
  2026-11-15). Against that output: the same text on all 571 pictures, the
  same counts in every log line (clean, empty, grouping, lines sized to
  their boxes, font size, confidence, unknown words), the dialogue track
  the same to the byte, the signs track one line 1 pixel lower (27 of 674
  of the model's boxes are 1 or 2 pixels off: the two apps run different
  torch packages), the same font file attached. The debug folder's list of
  unknown words comes in another order than the Python app's.
- The track content check has run on real jobs with H.264, FLAC, PGS and
  ASS only; see "Track content check: codecs not tried yet" in section 3.

- The whole test suite has not been run since 2026-12-04 (before stepping
  correction); only the tests of what each change touched. The release build
  was last made during stepping's part S6.
- In daily use since 2026-12-05: one batch of 26 jobs compared with the
  Python app's, and stepped jobs corrected the seam's way (DanMachi 1 to 6
  read; the rest of the batch and how the seams sound are the maintainer's
  to say). OCR and video-verified sync were tried on real discs.
- Since the kept original is made ready by the app (b8fef74da), the 31
  stepped-job comparisons and the 8 stepped merges with the Python app were
  not run again; they run the Python way, which that change does not touch.
- The seam's way has run on one show: two Blu-rays of one master, every seam
  in a silence. Not tried: a DVD pair (audio alone finds the seam there), two
  different masters, a seam with sound across it.
- Paths written and not proven by a test: a job stopped in the middle of a
  step, a tool that fails in a real job, real files of a kind no made test
  file has. (Each row of the plan's Done table ends with its own list.)

## 6. Kept as the Python app has it: not yet gone over

The plan's "Python behaviour kept as it is" list has 207 items. **Gone over
with the maintainer: the 26 that touch timing, the output or a job's fate**
(their outcome is in the sections above and below). The other items are
small oddities (how an odd or damaged file is read, what a log line says,
what a window does on an unusual click, OCR details kept exactly as they
were on purpose). They are being gone through five at a time.

Gone over so far, of the others: K1 to K11, K13, K14, K17, K18, K26 and
K27 (2026-12-05). Held there by the maintainer, who is starting to use the
app; the rest when he says.

## 7. Decided: leave as it is

So that these are not asked again. The reason is the maintainer's.

- A failed attachment extraction is not noticed by the extraction itself
  (K2): the job stops on a missing file before mkvmerge, and the audit
  counts the attachments.
- An SRT file's times "rounded down" (K33): only a lower function's default;
  a job always names the rounding, and SRT goes the way ASS goes.
- A LOW frame-match confidence is used like any other (K53): fine for
  progressive pairs, and the audit names it.
- 23.976 against 24 frames a second is let through the rate test (K57): **by
  design**, for releases that run a hair slow with every frame matching.
- An image subtitle row is passed through in plain time-based sync (K179):
  the maintainer uses video-verified sync for everything.
- A warning from mkvmerge fails the job (K1, K169).
- A summary line that cannot be reached (K18); every subtitle file written
  with a byte order mark (K26: minor); an ASS time's fraction read as
  hundredths whatever its digits, as libass reads it (K27).
- A WAV file whose samples start after its first 64 KB is not cut by the app
  (K10): the job says so with a warning ("not cut by the app (WAV fmt/data
  chunk not found)"), lists it, and mkvmerge moves the track as before.
- In a source without a video track, container delays are printed "-20.0ms"
  (K13): the maintainer's sources always have a video.
- A video row marked as a kept original would be left out of the merge (K3):
  cannot happen, a job has one video and nothing makes a kept copy of it.
- A tool's line that begins "Progress: " and does not end in a number is not
  shown (K4): mkvmerge and mkvextract print no such line.
- The batch report and its windows, the audit trail file, and 19 settings
  rows that switch nothing here are left out for good.
- From the code review of 2026-12-17:
  - Two jobs added alone whose Source 1 files have the same name
    (`ShowA/1.mkv`, `ShowB/1.mkv`) write into the same `output/1/`, the
    second replacing the first's file and log; two batches from folders of
    one name share a folder the same way. The maintainer adds single jobs
    for a film or a test episode, and knows it.
  - A batch's log zip has one name, so a rerun replaces it: the maintainer
    reruns a whole batch or one episode, never part of a batch.
  - Two copies of the app starting a job on a file of one name in the same
    second would share a work folder (`orch_<name>_<second>`), and the
    first to end would remove it under the other (#4): the maintainer runs
    one copy of the app.
  - Closing the window removes every saved layout of the temp folder, also
    any a command-line run made (#16): meant so (a layout lives as long as
    the window's queue, as in the Python app), and the maintainer runs one
    copy of the app.
  - A font picked in the style editor from the fonts library can be renamed
    there by a job that brings a second version of it, and that job then
    does not attach it: the maintainer's jobs take their fonts from the
    sources and the OCR font, and the library already holds the common ones.

## Fixed since the port (for the record)

Rules of the Python app that were wrong and are put right in the native app
(the plan, "Fixed here", has each): the zero-crossing snap of a stepping cut
(one sample), "convert to FLAC" on a stepped track, the job's font
replacement, the image track kept beside its OCR'd text moved like any image
row; a failed extraction's suggested command names the track's own id; the
track list reads ffprobe's answer when ffprobe also complains; a video's
level is shown as its codec counts it (HEVC 5.1, not "L1.5"); an Ogg Opus
file with a damaged, missing or cut-off page is refused instead of being cut
as it is; and earlier
ones (the style editor's script edits reaching the output, A_MS/ACM
extraction, fonts attached under their own names and once).
