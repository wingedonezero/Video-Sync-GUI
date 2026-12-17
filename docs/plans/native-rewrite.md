# Native rewrite (C++ / Qt 6)

Status: **everything the maintainer uses in the Python app is ported
and held against it** (2026-12-05). The Python app is in `python/`,
frozen, as the reference. The native tree builds `vsg`, `vsg-gui`,
`vsg-gpu`, `ffmpeg` and `ffprobe`. This file is the single page every
session starts from; update it when a decision changes or a piece is
proven. **"Where it stands now" below is the current state in one
list**; the sections after it are the record of how each piece was
built and what was found.

Started 2026-11-13.

## Where it stands

### Where it stands now (2026-12-06), in one list

**In use since 2026-12-05.** The maintainer installed the release build as
his app (the Python app is kept beside it) and runs real jobs with it;
what a job shows wrong is fixed as it is found. `docs/later.md` is the
list of what is open. What came of the first two days of use, each with
its own row under "Differences from the Python app, on purpose" or
"Fixed here":

- **Compared with the Python app on a real batch** (Outlaw Star, 26
  jobs): the logs' results, 212 debug reports and two outputs stream for
  stream are the same; 7.2 against 7.1 minutes a job.
- **The correlation held against the Python app on a second real batch**
  (DanMachi season 4, 22 episodes, 2 sources each, 2026-12-07): the
  Python app's own analysis (its job code, its settings file, its venv
  and ffmpeg) gives, with GCC-PHAT, every figure of the 22 real jobs'
  logs, the raw delays to six decimals; and with both GCC-PHAT and SCC
  run side by side, the native analysis and the Python analysis are the
  same in every figure on all 22. (In such a run both apps take the
  delay from SCC, the first method, so its last digit can read 0.000001
  ms off a merge's.) Scripts: `s4_python_analysis.py`,
  `s4_native_analysis.sh`, `s4_compare.py` in the maintainer's layouts
  folder.
- **About 40 real episodes merged** over four seasons of one show
  (2026-12-06 and 07), with stepping correction, PGS, ASS, FLAC and the
  track content check: every audit passed. VobSub has not been through a
  real job yet.
- **Fixed on real jobs:** multi-correlation ran in a merge; the OCR
  model's position table (boxes came out small on real PGS: the
  reference had been made with a newer `transformers` than the app's);
  the status line stuck at the audio step; a moved image track's reports
  overwrote each other across a batch; a batch's debug folders were not
  zipped; debug folders made though nothing was written into them.
- **Added, the app's own:** the fonts folder kept as a library (and its
  window); the settings window's lists, notes and every help text
  rewritten; the black-bar check by the subtitle renderer without drawing
  a frame; the correlation summary's delay timeline; the delay
  selection's lines said once and in full.
- **Stepping correction reworked (2026-12-06)**, on a real stepped show
  (DanMachi, 13 episodes, JP disc against US disc, 17 steps of 1 to 24
  frames). The Python rule put a cut 12.8 s late on episode 1: the
  analysis reports a change up to half a window late, and the place was
  looked for within 5 s of that. Now, with
  `analysis.stepping_seam_placement` on (the default):
  1. the seam is found in the measured track's audio, millisecond by
     millisecond (`src/stepping/seam.h`);
  2. where both videos can be matched frame for frame, their pictures
     round the seam are lined up as sequences and must count the frames
     of the audio's step (`sequence.h`);
  3. the edit is placed inside the seam where every audio track of the
     source that goes into the output is quiet (`place.h`);
  4. every cut is checked against Source 1, then the trial track.
  Any of these failing stops the correction for that source (a note on
  the job; its audio keeps the first part's delay). The original kept
  beside a corrected track is made ready by the app, its start to the
  sample. With the setting off the step is the Python app's, and the 31
  comparisons with the Python job run it so. **Run by the maintainer on
  episodes 1 to 6: every check passed, the final audit clean on episode
  1.** Commands: `vsg stepping seams`, `vsg stepping place`.
- **Not built of it:** a stepped source's subtitles moved by the
  pictures' map (see `docs/later.md`); a test of the seam's way through a
  whole job on made files.

**The kept-as-is items gone over with the maintainer (2026-12-05, in
rounds of five): the 26 that touch timing, the output or a job's fate.
The other items of the list (small oddities of files, logs and
windows) have not been gone over one by one.**

| Item | What | His word |
|---|---|---|
| 1 | A warning from mkvmerge fails the job | Stands (ruled earlier) |
| 3 | A kept video original would be left out | Leave: cannot happen |
| 4 | A "Progress:" line without a number is not shown | Leave: the tools print none |
| 5, 6, 7 | The failure report's track id; ffprobe's complaint costs the details; HEVC levels | **Fixed** ("Fixed here") |
| 8, 9 | An Ogg file's damaged or cut-off pages are taken as they are | **Fixed** ("Fixed here") |
| 10 | A WAV whose samples start after 64 KB is not cut | Leave: the job warns and mkvmerge moves it |
| 11 | A 20-bit source and FLAC | When it shows: never seen (disc audio is 16 or 24 bits) |
| 13 | "-20.0ms" in a source without video | Leave: his sources always have a video |
| 2 | A failed attachment extraction is not noticed | Leave: the job stops on a missing input file before mkvmerge, and the audit counts the attachments |
| 12 | The global shift's unrounded value | Leave: only in positive-only mode, which he does not use. His view: Source 1's video stays at 0 and the rest moves to it; positive-only mode and the global shift may be removed one day |
| 15 | GCC-SCOT and Whitened are GCC-PHAT | Parked: they were meant to differ; as the Python code stands they are the same division |
| 16 | Spectrogram Correlation's delay of 0 | Leave: a method for multi-analysis only; he uses GCC-PHAT or SCC |
| 19 | VideoDiff's frame rate fallback | Parked with VideoDiff's rework (to be made more like video-verified sync, not now) |
| 20 | Separation: 48 kHz as 44.1 kHz | Parked, to be tested on real files; no problem seen so far |
| 21 | One bad window undoes the separation | Leave: needs five minutes of true silence or a missing stem |
| 22, 23 | A stem's level steps at a window's edge; 16 bits | Leave: the library's rules; nothing for a delay |
| 33 | An SRT's times rounded down | Nothing to do: a job always names the rounding, SRT goes the way ASS goes |
| 38 | "Reverse PAL" looks the wrong way | Leave: a log label, never met |
| 47 | A video without a matrix read as BT.601 | Leave |
| 53 | A LOW match is used like any other | Leave: fine for progressive pairs, and the audit names it |
| 57 | 23.976 against 24 let through | By design: added by him for releases that run a hair slow with every frame matching |
| 164 | A track's own start counts only for Source 1 | Leave: disc tracks carry no delays of their own; the audit reports it |
| 167 | Floating-point PCM ends the job | Leave: never met |
| 172 | The job's font replacement changes nothing | **Fixed** ("Fixed here") |
| 178 | The image track kept beside its OCR'd text is moved by mkvmerge | **Fixed** ("Fixed here") |
| 179 | An image row is passed through in plain time-based sync | Leave: he uses video-verified sync for everything |
| 182 | The audit calls some untouched tracks transcoded | Leave until one is met; then that codec is checked and added |
| 180 | Another source's chapters under a global shift | Left as it is (2026-12-04): positive-only mode |
| 183 | The audit compares the video's display shape as text | Wait: not met on his files (mostly from discs); to be looked at when it shows |
| 189 | The audio sync check misjudges Vorbis and ALAC | Leave: he does not use them (disc audio and current web kinds) |
| 204 | A stepped source's subtitles alone and no edit list: the job fails | Leave: with the subtitles' move, to be worked on later |
| 206 | A stepped source's moved subtitles lose the source's delay | Off unless set on; to be worked on later with the rest of the subtitles' move |
| 207 | Stepping in the job: the order's small things | Leave: for when stepping is gone over again |

**Built, and the same as the Python app on committed reference data**
(the Done table has each part; "Ported and matched" the counts):

- the engine's modules: media, mux, audio (the FLAC finisher, the cuts
  in a track's own codec), analysis (correlation, the delay, drift and
  stepping diagnosis, VideoDiff, HTDemucs separation), subtitles (ASS,
  SRT, WebVTT, the frame grids, both sync modes, the style operations,
  VobSub and PGS), OCR (PaddleOCR-VL in the worker, the fix-ups, the
  report), chapters, attachments, the final audit (all 28 checks),
  stepping correction (parts S1 to S8);
- a whole job, from the analysis to the merged file and its audit, as
  a command (`vsg merge`) and in the window (Run Queue);
- the windows: the main window with its queue, the add pop-up, the
  settings window, a job's set-up (track, source and style settings,
  the style editor with its preview), the OCR dictionary editor, the
  models window;
- the downloads (the models, the JMdict file), by the app's own code.

**Not built, each set aside by the maintainer** ("Set aside for later"
has the notes):

1. Drift correction (PAL and linear): found and reported, not
   corrected. Disconnected in the Python app too.
2. The two Post-Merge switches (normalize timestamps, strip tags):
   greyed rows.
3. The frame sync exclusions window (the set-up's part 7).
4. mpv as the style editor's player; the preview's non-square pixels
   and a script's colour matrix.
5. The visual check of video-verified sync, and its picture-size
   setting (two greyed rows).
6. The frame matcher's other four backends (SSCD mixup and pHash are
   ported: the two in use); the other separation models (the
   Roformers); the other OCR engines.
7. The debug folders' zips (with a debug setting on, the Python app
   zips a batch's debug folders; here they stay folders).
8. Two settings buttons: "Scan" (the fonts folder read again) and
   "Remove Invalid Config Entries".
9. A command that takes the maintainer's Python `settings.json` over
   (offered 2026-12-02, not built): the native app starts from the
   defaults.

**Left out for good, by the maintainer's word** (list E and C of "What
is still missing"): the batch report and its windows, the audit trail
file, 19 settings rows that switch nothing here.

**Known not right, kept as the Python app has it:**

- "Python behaviour kept as it is" has 207 items. Most are small
  oddities. The ones that touch timing, the output or a job's fate,
  and so are worth going over first: 2 (a failed attachment extraction
  is not noticed), 12 (the global shift's unrounded value), 15 and 16
  (GCC-SCOT and Whitened are GCC-PHAT; Spectrogram Correlation's delay
  of 0), 19 (VideoDiff's frame rate), 20 to 23 (the separation: 48 kHz
  as 44.1 kHz, one bad window, level steps, 16 bits), 33 (an SRT's
  times rounded down), 38 ("Reverse PAL" looks the wrong way), 47 (a
  video without a matrix read as BT.601), 53 and 57 (a LOW match used;
  23.976 against 24 let through), 164 (a track's own start in its file
  counts only for Source 1), 167 (floating-point PCM ends the job),
  172 (the job's font replacement changes nothing), 178 and 179 (an
  image track kept or moved), 180 (another source's chapters under a
  global shift: left as it is), 182, 183 and 189 (the audit's false
  alarms and blind spots), 204 and 206 (stepping and subtitles).
- The move of a stepped source's subtitles by the edit list is off
  unless set on, and not right (206).
- Two rules were fixed against the Python app on the maintainer's
  word, and more are under "Fixed here".

**Done differently from the Python app, on purpose** ("Differences from
the Python app, on purpose" has every one with its reason): no
VapourSynth (frames by ffms2 and zimg directly); GPU work always in the
worker program; text encodings by the Encoding Standard; a job never
fetches a model (the models window and `vsg models` do); fonts attached
under their own names, once; the settings file written whole.

**Not verified:**

- The whole test suite was last run on 2026-12-04, before stepping
  correction (3,034 tests). Since then only the tests of what each
  part added or touched were run (the maintainer, 2026-12-05: no
  whole-suite runs unless asked). The release build was last made
  during S6.
- Nearly every row of the Done table ends with "Not checked by a
  test": mostly a job stopped in the middle of a step, a tool that
  fails in a real job, and real files of a kind no made file has.
- Real files: the OCR and video-verified pieces were tried on the
  maintainer's discs as commands; one real stepped pair (Zetman 1) was
  merged as a whole job. The app has had no daily use.
- Open on the real pair: the last 13 s of the corrected English track
  measure -45 ms against Source 1 on two windows (the edit list is the
  Japanese track's). Not settled.
- A fetch of the speech model with the app's own downloader has not
  been tried on the real server (needs the maintainer's word).

### Done

| Step | What exists |
|---|---|
| 1. Python moved | `python/` holds the whole Python app and its docs; its 368 tests pass from there |
| 2. Skeleton | `build.sh`, `Makefile`, `mk/*.mk`; debug (sanitizers) and release builds into `dist/<mode>/` |
| Libraries, first batch | `libs/`: FFmpeg fork (`n9.0.2-9-gcfc00ad114d`), zlib 1.4, tomlc17 R261109, nlohmann/json 3.12.0; see `libs/README.md` |
| torch hook-up | `mk/torch.mk`, `mk/gpu.mk`: `vsg-gpu` builds against torch when `TORCH_DIR` holds it; everything else builds without |
| `src/base` | log (sink, app log, job logs), errors as values, message numbers, settings file (TOML, self-updating, `.bak`), exact types, process runner, crash handler, worker message format |
| `src/media` | `probe_file` (FFmpeg libraries), `find_tool` |
| `src/engine` | typed events, `Engine` with `settings`, `tools`, `probe`, `gpu_info`; the GPU worker launcher |
| `src/cli` | `vsg`: `version`, `settings`, `tools`, `probe`, `gpu-info`; `--json`, `--config`, `--set`, `-v` |
| `src/gpu` | `vsg-gpu info`: torch on the GPU with a self check |
| `src/gui` | `vsg-gui`: the engine in its own thread, commands as buttons, events in a log view |
| Tests | 812 pytest tests: the layer rules, the settings file, the commands, unit checks, the comparisons with the Python app (see "Ported and matched"), and the real-tool checks. `./build.sh test` runs them against the debug build (one, the crash-handler test, needs a release build: `make MODE=release unit`, then `VSG_MODE=release python -m pytest tests`) |
| 3a. mkvmerge options (`src/mux`) | `build_mkvmerge_options`: track order, per-track delay with its reason, language, name, flags; the options file text; `vsg mux-options <plan.json>`. **Same as the Python app on 344 plans** (see "Ported and matched") |
| 3b. Tools, tracks, extraction | `src/base/pytext` (Python's text rules), `src/media/run_tool` (tool runner, the Python app's log format), `src/media/mkv_info` (`mkvmerge -J` with container delays), `src/mux/extract` (tracks and font attachments); `vsg tracks`, `vsg extract`, `vsg attachments`, `vsg tool-run`; `src/media/track_list` and `vsg track-list` (each track described in one line for the selection dialog) |
| 4a. Sample arithmetic and edit plan (`src/audio`) | `ms_to_ns`, `ns_to_samples`, `bake_delay`, `end_cap_samples`, `plan_for_delay`, `EditPlan` with its checks, the output length of a plan, the tags of a finished file, `SourceFormat`; `vsg audio-delay <ms> <rate> [<video end ns>]`. **Same as the Python app on 9,029 cases** |
| 4b. mkvmerge's packet rules (`src/audio/frames`) | `parse_frames` / `parse_frame_file` for AC-3 and E-AC-3, TrueHD and MLP, DTS (core, HD, coreless XLL and Express), AAC (ADTS), MPEG audio; `ac3_header`; `MappedFile` in `src/base`; `vsg audio-frames <family> <file>`. **Same as the Python app on 50,683 crafted cases and on 350 real files** |
| 4c. Dialogue normalisation removal (`src/audio/dialnorm`) | `crc16`, `ac3_crc1`, `ac3_crc2`, `checksums_ok`, `dialnorm_positions`, `remove_dialnorm_frame`. **Same as the Python app on 1,251 crafted cases and on 1,555,234 real frames.** No command of its own: the edit is part of the passthrough cut (4e) |
| 4d. Ogg Opus (`src/audio/ogg_opus`) | `parse_ogg_opus` / `read_ogg_opus`, `build_ogg_opus` / `write_ogg_opus` (one packet per page, pre-skip and end granule set), `opus_packet_samples`, `ogg_crc`; `vsg audio-opus <file>`. **Same as the Python app on 8,293 crafted cases and on 65 real files** |
| 4e. Passthrough cuts (`src/audio/passthrough`) | `cut_passthrough` for AC-3 / E-AC-3, TrueHD / MLP, DTS, AAC, MPEG audio (whole units, the first an entry unit), WAV (samples; RIFF and RF64) and Opus (samples, through pre-skip and end granule); `plan_frames`, `plan_samples`, `parse_wav_layout`, `wav_header`, `verify_frames`, `passthrough_kind`; the dialogue normalisation edit while cutting; every written file read again and checked; `vsg audio-cut <kind> <ms> <file> <out> [<video end ns>]` (`--remove-dialnorm`). **Same as the Python app on 7,280 crafted cases and on 282 cuts of 72 real files** |
| 4f. FLAC finisher (`src/audio/flac_encode`, `flac_verify`, `finisher`) | `finish`: read the source's format (ffprobe), scan the decoded source for what the output must hold, encode with one ffmpeg run, decode the FLAC and check it (samples by SHA-256, the file's own sample total and MD5, format, channel layout); `build_filter_graph`, `build_encode_command`, `ExpectedScan`, `check_output`, `parse_streaminfo`, `canonical_bytes`; `media::stream_tool` (a tool's output handed on in pieces) and `media::Sha256` / `Md5` (FFmpeg's); `vsg audio-finish <file> <ms> <out.flac> [<video end ns>]`. **Same as the Python app on 1,255 crafted cases and on 76 runs over 38 real files** |
| 5a. Delay selection (`src/analysis`) | `calculate_delay` (Mode (Most Common), Mode (Clustered), Mode (Early Cluster), First Stable, Average), `find_first_stable_segment_delay`; `py::sum` (Python's float sum). **Same as the Python app on 2,040 cases.** Run by `vsg correlate` since piece 5d |
| 5b. The logic around a run (`src/analysis/tracks`, `global_shift`) | `select_audio_track`, `format_track_details`, `container_delay_info`, `calculate_delay_chain`, `find_actual_correlation_track_delay`, `normalize_lang`, `audio_stream_for`, `calculate_global_shift`, `apply_global_shift_to_delays`. **Same as the Python app on 2,723 cases.** No command yet (comes with the correlation run) |
| Correctly rounded maths (`libs/core-math`, `src/base/crmath.h`) | `cr::sin`, `cos`, `tan`, `exp`, `log`, `log10`, `atan`, `hypot`: the double nearest the true value, the same on every machine. Checked against true values worked out to 400 bits on 12,944 values, 886 of them ones the system library gets wrong; the system library in their place fails 1,114 |
| 5c (first half). The band-pass filter (`src/analysis/filtering`) | `butter_bandpass` (scipy's `butter` for a band), `lfilter`, `apply_bandpass`; `cr::pow` added to the correctly rounded functions. **Equal to the exact design on 485 cases**; scipy on this machine equals it on 375 of 436 settings |
| 5c (second half). The low-pass filter and the decode (`src/analysis/filtering`, `decode`) | `firwin_lowpass` (scipy's `firwin`), `fir_filter`, `apply_lowpass`; `decode_command`, `DecodeSink`, `decode_audio`; `media::run_tool_bytes` (a tool with binary output, as the Python runner logs it); `vsg decode <file> [<stream>]`. **Low-pass equal to the exact design on 194 cases; decode same as the Python app on 142 cases and the same samples as ffmpeg run directly** |
| 5d (first part). The GPU correlation, two methods (`src/gpu/correlate`, `src/base/shared_block`) | `vsg-gpu correlate <request>`: per window, the delay and the confidence of GCC-PHAT and SCC (with the optional peak fit), following the Python code operation by operation; a request names the audio, the window starts and the methods, and may cap the worker's share of the card's memory. `SharedBlock`: memory the app fills and the worker reads, with no file and no copy, freed by the system when the last user lets go. **Same 64-bit values as the Python app on 521 windows in the suite, 2,256 made-up and 1,408 real windows outside it, with torch 2.12.1 and 2.14.1 alike** |
| 5d (second part). The correlation run over a file (`src/analysis/dense`, `src/base/npmath`), and `vsg correlate` | `plan_job` (which windows, which of them silent, which methods), `finish_job` (results, the log for one method and for several); `apply_filtering` (the filter by settings); `np::sum`, `mean`, `median`, `std` (numpy's way of adding up); `py::repr_float`. Settings: a number with a fraction as a new kind, and the 27 analysis settings a run reads, plus `gpu.memory_share`. `vsg correlate <file> <other file>`: decode, filter, windows, the worker with the audio in shared memory, the delay chosen. **The run without its GPU part same as the Python app on 154 runs (6,660 windows); whole runs on six real pairs (5,177 windows) the same to the last bit, with the delay chosen and every log line** |
| 5d (third part). The other four methods in the worker (`src/gpu/correlate`) | GCC-SCOT, the whitened method, onset detection and spectrogram correlation, with torchaudio's `Spectrogram` and `MelSpectrogram` written out (Hann window, mirrored ends, the transform, the mel filter bank) and the peak search of the two feature methods. **All six methods: same 64-bit values as the Python app on 545 windows in the suite, 1,408 real windows per method outside it, and eleven whole runs of `vsg correlate` on real files (12,369 windows), with torch 2.12.1 and 2.14.1 alike** |
| 5e. What a run's results say (`src/analysis/dbscan`, `dense_summary`, `diagnosis`, `sync_stability`, `src/base/pystats`) | `dbscan` (the groups of delays), `dense_summary` (the summary after a pass, with the groups and their transitions, now in the run's log), `diagnose_audio_issue` (one delay, PAL or linear drift, steps with each group's quality checks), `analyze_sync_stability` (over the run, or group by group for a stepped one); `pystats::mean` and `stdev` (Python's `statistics`, exact), `py::round_digits`. 20 more analysis settings. `vsg correlate` reports the kind of result and the stability record. **Same as the Python app on 1,442 cases, and twelve whole runs on real files with the summary, the diagnosis and the stability record the same** |
| 5f. VideoDiff (`src/analysis/videodiff`, `src/base/nprandom`) | `dhash` (a frame's 64-bit fingerprint), `extract_frame_hashes` (ffmpeg, every frame or a sample), `match_frames`, `ransac_offset`, `detect_speed_drift`, `analyze_frames`, `probe_fps`; `np::Generator` (numpy's `default_rng(seed).integers`: SeedSequence, PCG64, its way of drawing a bounded number). `vsg videodiff <file> <other file>` and four settings. **Same as the Python app on 535 cases and on four whole runs over real files, with one rule made fixed (which of several equally near frames is matched); see "Piece 5f"** |
| 5g (first part). Reading model weights (`src/gpu/checkpoint`) | `Checkpoint`: a file written by `torch.save` (a zip with nothing compressed, one pickle of protocol 2, one entry of numbers per tensor) read as it is, with no conversion step: the pickle as a tree of plain values, tensors copied out by name. `vsg-gpu weights <file>` lists a file's tensors and settings. **Every tensor of the seven installed separation models (1,097,161,752 numbers in 4,682 tensors) the same as `torch.load` gives, and the Demucs file's class and 62 settings** |
| 5g (second part). Separation with an HTDemucs model, in the worker (`src/gpu/htdemucs`, `separate`, `src/analysis/separation`) | `HTDemucs` (the network, from the weights file's own settings, operation by operation as the Python model), `vsg-gpu separate <request>` (a mono signal's vocals, or everything but them: the model run twice with fixed shifts over overlapping segments, the stems lowered to a peak of 0.9, cut to 16 bits and averaged), `plan_separation` (the windows a long track is done in). **The network: every one of 37 stages the same bytes as the Python model on five blocks of audio. The whole separation: every window's stems and the answer the same bytes as the Python app's on real audio of 0.3 s to 640 s, both modes, with torch 2.12.1 and 2.14.1 alike; with two things held still in Python, the random shifts and the attention kernel: see "Piece 5g"** |
| 5g (third part). Separation in `vsg correlate` (`src/analysis/separation`, `src/engine`) | `find_separation_model` (the model a settings name stands for, its weights file found and its checksum verified), `separation_timeout`, `separation_target`; the engine separates both tracks of a pair through the worker (audio in and out by shared memory, a time limit, cancel) and falls back to both tracks as they are when either fails. `vsg correlate --separate`, six settings (`source_separation_mode`, `_model`, `_model_dir`, `_timeout`, `correlation_method_source_separated`, `delay_selection_mode_source_separated`). **Whole runs on real files against the Python app: see "Piece 5g"** |
| 6a. Subtitle data, ASS, SRT and WebVTT files (`src/subtitles`, `src/base/encoding`) | `subtitles::Data` (everything a file holds, kept so that it can be written again with nothing lost) with its plain operations (style counts, the timing range, checks, sort, remove, shift, repeats removed); `read_ass`, `read_srt`, `read_vtt`, `read_file`; `ass_bytes`, `srt_bytes`, `write_file` (the one rounding of times, to centiseconds or milliseconds); the tag conversions between SRT, WebVTT and ASS. `decode_file` (what encoding a file is in: a byte order mark, UTF-16 by its zero bytes, UTF-8, else uchardet's judgement), `enc::decode` (the Encoding Standard's decoders, tables built from the standard's published files), `py::to_float`, digits of every script. `vsg sub-info <file>`, `vsg sub-convert <file> <out>`. **Same as the Python app on 628 cases (408 files read, 1,300 written) and on 262 real files (192,256 lines read, 1,572 files written); the decoders the same as a browser's on 79 sweeps of all 38 encodings and 21 single texts**. How the encoding is found is not the Python app's: see "Fixed here". Not in this piece: the JSON form of the data (`save_json`, `from_json`) and the per-line records of OCR, sync and stepping, which come with the pieces that fill them; rounding with a frame grid, which is 6b |
| 6b. Frame timing (`src/media/frame_index`, `video_properties`, `src/subtitles/frame_grid`, `surgical_rounding`, `libs/ffms2`) | `read_frame_index` (a video's ffms2 index read or built: every frame's time), `frame_times_ms`, `frame_index_name`; `FrameTable` (the real time of every frame), `FrameClock` (the constant-rate formula in whole numbers), `frame_at`, `FrameShift` (an exact move by whole frames, or frame by frame when a clock creeps), `check_timeline`, `timeline_notes`, `matched_frame_range` (whether two real timelines bear out a frame offset); `surgical_round_single` / `_event` / `_batch` (rounding that keeps a time on its frame); `video_properties`, `video_fps`, `compare_video_properties`, `frame_clock_rate` (from what ffprobe and mediainfo print); `pystats::fsum`, `fmean`, `median`. `vsg frame-table <video> <index folder>`, `vsg video-props <video> [<other>]`. **Same as the Python app on 1,444 cases of frame grids and rounding and 2,376 of video properties; the frame times of 10 real files (240,746 frames) and the properties of 11 identical to the Python app's**. Not in this piece: `build_frame_shift` and `apply_delay_to_events` (with 6c, where a line's sync record is), the parts of `frame_grids.py` that keep a job's tables (with the job), reading frames (6d) |
| 6c (first part). Moving a track, and saving it on its frames (`src/subtitles/sync`, `duration_audit`, the writers) | `apply_delay_to_events` (one delay, or an exact frame shift, each line's move recorded on it), `build_frame_shift` (when a verified frame match becomes an exact shift; the formula as the stand-in), `time_based_sync`; `ass_bytes` / `srt_bytes` / `write_file` with a frame grid (every line rounded so that it stays on its frame); `clamp_events_to_video_end`, `audit_subtitle_duration`; the records a track carries (`SyncRecord`, `SteppingRecord`, `OperationRecord`). `vsg sub-convert` with `--delay`, `--frames-of` and `--index-folder`. **Same as the Python app on 255 cases** |
| 6c (second part). The style operations (`src/subtitles/style_ops`) | `rescale_geometry` (a script mapped onto another video's picture by displayed shape, in exact fractions), `scale_override_tags` (every position, size, clip and drawing of a line's tags, `\\t()` blocks inside out), `scale_drawing`, `scale_effect`, `apply_rescale`; `apply_style_patch`, `apply_font_replacement`, `apply_size_multiplier`, `apply_style_filter`; `qt_color_to_ass`, `ass_color_to_qt`. `vsg sub-convert` with `--rescale`, `--target-sar`, `--source-dar`, `--source-size`, `--font-scale`. **Same as the Python app on 655 cases**. Not here: the `StyleEngine` class of `style_engine.py`, which is the style editor's working copy of a file and comes with the GUI |
| 6c (third part). Stepping, the JSON form, the diagnostics (`src/subtitles/stepping`, `json_form`, `diagnostics`) | `apply_stepping` (a track's lines moved by an audio edit list, judged by a line's start, middle or longest stretch); `json_text`, `save_json` (a track as the JSON document the Python app saves beside its output: what sync did to each line, the operations applied); `raw_ass_timestamps`, `timestamp_precision`, `parse_ass_time_text` (an ASS file's times as written, for the log). **Same as the Python app on 166 cases; the JSON documents byte for byte** |
| 6d (first part). A video's pictures (`src/media/frames`, `libs/zimg`) | `FrameReader` (a video opened with its ffms2 index; frame n as 8-bit RGB planes, in any order; the clip's frame count, size and rate; a frame's time; what the decoder says of it), made of ffms2 called as its VapourSynth plugin calls it and zimg called with the settings VapourSynth's `resize.Bicubic(format=RGB24, matrix_in_s="170m")` builds. No VapourSynth. `vsg-unit frames`. **Byte-identical to the Python app's `open_clip` on 2,536 frames of 104 videos made for the rules, and on 852 frames of six real files, in both builds** |
| 6d (second part). The frame matcher, all but the frames (`src/analysis/frame_match`) | `match_frames` (the places, the windows, the scores at every shift, each place's answer by the matched frames' real times, the vote, the confidence, the log, the report file), `probe_timeline`, `cosine_slide`, `score_gradient`, `cross_check` and `wants_cross_check` (a second backend as a check on the first), `frame_match_skip` (which sources are not matched). The videos and the descriptors come in through functions, so it runs without a video or a GPU. `vsg-unit frame-match`. **Same as the Python app on 134 made-up pairs of videos (every number to the last bit, every log line, 16 report files byte for byte) and on 329 cases of its parts** |
| 6d (third part). The frame descriptors, in the worker (`src/gpu/describe`) | `vsg-gpu describe <request>`: a descriptor for each of a list of pictures (their R, G and B planes as bytes, from a file or shared memory), by `sscd_mixup` (the TorchScript model run as it is, 512 numbers) or `phash` (a cosine transform's low terms against their median, `hash_size`² numbers), following the two Python backends operation by operation and batch by batch. **Byte-identical to the Python app's backends on 2,015 descriptors of 21 made videos (85 calls) and on 1,600 descriptors of four real files, the frames read by the native reader** |
| 6d (fourth part). The command (`Engine::video_verify`, `vsg video-verify`, `GpuSession`, `vsg-gpu describe-session`) | `vsg video-verify <source> <target> <index folder>`: both videos opened by the frame reader, a worker kept running for each backend's pass (the model made ready once, one request per batch of frames, the batches the Python backend's), the matcher, the second backend as a check; the `video_verified` settings; event `frame_match`. **Same as the Python app run for real (VapourSynth, its backends on the GPU) on 20 pairs of made videos: the delay, every field and score to the last bit, the log, the report** |
| 6d (fifth part). The frame audit (`src/subtitles/frame_audit`) | `run_frame_audit` (for every line: would centisecond rounding move its start or end to another frame; what each rounding mode would do; what the frame-keeping rounding will correct), `frame_audit_report` and its file name, `frame_audit_summary` (the lines the sync step logs); `py::is_alnum`. **Same as the Python app on 38 cases (1,326 lines, 588 of them issues): every count and issue, the log, the report before and after the save's figures; and `str.isalnum()` for every character.** Piece 6d is complete but for what is set aside |
| 6e (first part). Image subtitle tracks read (`src/subtitles/image_subs`, `vobsub`, `pgs`) | `parse_vobsub` (.idx and .sub: the index's lines, the packets, the control sequences, the run-length picture in the disc's colours, the end-time rules, the picture laid on the frame), `parse_pgs` (.sup: display sets, palettes and objects kept across an epoch, objects in pieces, crops, the picture composed on the frame, end times from the next set); `ImageSubtitle::image()` makes a subtitle's picture on demand. `vsg-unit image-subs`. **Same as the Python app's parsers on 56 small tracks written for the rules (159 subtitles, every picture byte for byte) and on 60 real tracks from discs (12,417 subtitles)** |
| 6e (second part). Image subtitle tracks moved by a delay (`src/subtitles/bitmap_audit`, `vobsub_timing`, `pgs_timing`) | `shift_vobsub` (only the .idx's timestamp lines are rewritten; "delay:" lines go), `shift_pgs` (only the segments' times are rewritten); one whole-millisecond delay per track, rounded down or up by which keeps more starts and ends on their intended frame (`choose_uniform_delay`, `FrameMapping`); the sanity counts and the read-only record of where every start and end lands. `vsg-unit bitmap-timing`. **Same as the Python app's code on 1,117 cases (the new file byte for byte, 4,469 audited starts and ends) and on 30 real tracks from discs moved 12 ways each (360 runs)** |
| 6f (first part). The OCR model in the GPU worker (`src/gpu/paddle_ocr`) | `vsg-gpu ocr`: PaddleOCR-VL 1.5 written on torch's own operations, reading `model.safetensors` and `tokenizer.json` as downloaded: the full frame laid on black, the image processor's sizing and 8-bit resize, the vision encoder, the projector, the language model with its cache, the answer a token at a time, the tokenizer's encoder (for the prompt) and decoder; both prompts ("Spotting:", "OCR:"). **Same as the Python backend on 21 frames of every size class, at every stage byte for byte, and on 60 real subtitles (40 VobSub, 20 PGS): every token** |
| 6f (second part). A subtitle picture read (`src/ocr/spotting`, `reading`: a new module) | `parse_spotting` (the model's answer into lines and boxes), `read_picture` (the pixel check, the second question when nothing was read, each box shrunk to its pixels, the lines grouped into bottom, top and positioned: `group_lines` for DVD, `group_lines_pgs` by the disc's objects), `line_colour`, `results_of` (one result per group, the fix-ups handed in as a function). `vsg-unit ocr-reading`. **Same as the Python pipeline on 256 subtitles (414 results)** |
| 6f (third part). OCR results made into a track (`src/ocr/output`; the OCR records in `src/subtitles/data`, `json_form`) | `track_from_results` (styles Default and Top, an event per result, `\an4\pos` for a positioned line, `\fscx`/`\fscy` to its disc box by a font's widths, a kept colour, the track's OCR record with its statistics), `merge_repeated_events`, `text_width`, `box_scale_percent`; a line's and a track's OCR record in the track data and its JSON form; `pystats::builtin_sum`. `vsg-unit ocr-output`. **Same as the Python app on 26 cases (726 results into 697 events): the JSON form and the ASS file byte for byte** |
| 6f (part 3b). Font files (`src/subtitles/font_file`) | `read_font_widths` (every character's width and the font's height as libass takes it, from the file's own tables), `read_font_names` (family, style, full and PostScript name), `scan_fonts`, `find_font_file` (the file of the font libass would call by a name). No font library. `vsg-unit font-files`. **Same as the Python app's readers (fontTools) on 74 made fonts, damaged ones among them, and on 2,827 real font files (the app's 239 and this machine's 2,588): every name and every width** |
| 6f (part 4a). The tools the dictionaries need (`src/base/pytext`, `src/ocr/xml`, `spell`; `libs/pcre2`, `libs/expat`) | `py::lower` (Python's `str.lower()` for any text), `parse_xml` / `read_xml_file` (an XML file as a tree, on expat, laid out as ElementTree lays it out), `SpellChecker` (the host's enchant: a language's dictionary, known or not, words added for a session, suggestions, which languages there are). PCRE2 10.49 and expat 2.11.0 built in `libs/`. `vsg-unit ocr-tools`. **Same as Python: `lower()` of every character and 632 texts; 40 XML documents, 18 of them faulty (the same words for each fault); this machine's enchant on 52 words, with pyenchant's suggestions** |
| 6f (part 4b). The OCR folder's files and the word lists (`src/ocr/dictionaries`, `subtitle_edit`, `word_lists`, `text_files`) | `load_replacements`, `load_plain_wordlist`, `ensure_default_files`; `se_available_files`, the five parsers of Subtitle Edit's lists, `load_se_dictionaries`, `load_se_config`; `ValidationManager` (the lists set up from `ocr_config.json` or the defaults, `is_known_word`, `is_protected_word`, `is_valid_fix_result`, the other languages' dictionaries, the counts for the log). `vsg-unit ocr-dicts`. **Same as the Python app on six made folders (63 words asked of each, with and without the spell checker) and on a copy of the app's own OCR folder (4,318 Subtitle Edit rules, 203,828 romaji words, 92 words asked)** |
| 6f (part 5). The fix-ups (`src/ocr/pyregex`, `postprocess`, `se_corrector`; `src/base/pytext`: letters and capitals) | `PyRegex`: a regular expression written for Python's `re` or for the package `regex`, read by Python's rules and run by PCRE2 (`search`, `match_end`, `find_all`, `sub` with a replacement template; `re_escape`). `PostProcessor`: garbage lines dropped, the user's rules of every kind, Subtitle Edit's fixes (`SeCorrector`), the confidence-gated rules, the unknown words listed. `py::is_alpha`, `py::is_upper`, `py::is_space_text`. `vsg-unit pyregex`, `vsg-unit ocr-fixups`. **Same as Python on 836 regular expression cases (496 patterns on 78 texts each; every character there is against 176 patterns one character wide; both modules' case pairs), on 18 runs of the fix-ups over four made folders, and on a copy of the app's own OCR folder (8,267 lines, with and without the spell checker; every one of its rules runs natively, Subtitle Edit's 32 regular expressions among them)** |
| 6f (part 6). The OCR report and the debug folder (`src/ocr/report`, `debug`, `record`, `annotate`, `png`; `src/base/pyjson`; `libs/opencv`) | `OcrReport` (every event, the unknown words with the spell checker's suggestions, the totals; the JSON file and the short summary), `OcrDebugger` (the debug folder: its text and JSON files and its pictures), `record_subtitle` (what one read subtitle leaves in both), `annotate_lines` and `draw_regions` (the pictures with boxes and labels, drawn with OpenCV), `write_png`, `py::JsonWriter` (Python's JSON layout, shared with the track's JSON form). OpenCV 5.1.0 in `libs/`, its core and image-processing modules built by `mk/opencv.mk`. `vsg-unit ocr-debug`. **Same as the Python app on 12 runs over 9 made tracks: all 1,516 files, the text and JSON files byte for byte, the 1,400 pictures pixel for pixel (labels included)** |
| 6f (part 7). A whole track: `vsg ocr` (`src/ocr/track`, the engine's `ocr` call, `vsg-gpu ocr-session`) | `vsg ocr <track> [<out>]`: a `.idx` (or its `.sub`) or `.sup` read by the track's parser, every subtitle put to the model in the GPU worker (kept running for the track), the lines fixed up, recorded and made into a track; the subtitle file, the track's JSON form, the report and the debug folder written. `run_track` in `src/ocr`; the `ocr` settings (14) and `fonts.directory`; `EventOcr`. What the model said can be saved (`--save-answers`) and a run made from such a file without the model (`--answers`). **Same as the Python app's `run_ocr_unified` on 28 cases over real VobSub and PGS files (given the same answers: the track, the report, the debug folder), and on four real tracks: from the Python model's answers every one of 523 files is the Python app's; with the native model the words are the same on all 97 subtitles and all 91 lines of the tracks are identical.** Piece 6f is complete |
| GUI, step 1. Which files make a job, and the main window with its queue (`src/jobs/discover`: a new module; `src/gui`) | `vsg jobs <source 1> [<source 2> ...]`, `Engine::jobs`, `EventJobs`: a file for Source 1 gives one job with every other source that is a file; a folder gives a batch, a job for every video in it with the files of the same name from the other folders; the jobs in the order the queue shows them (numbers in a name by value, letters without case). The main window (`vsg-gui`): the queue as a tree (a job added alone is a row; a batch is one row that opens into its jobs and stays together), the add pop-up (opened by the button, by a file or folder dropped on the window, or by paths on the command line), remove, clear, move up and down, a details panel (a source's tracks from `Engine::track_list`), the log; Qt's own messages into the log and the app log. Run queue, Analyze only, Stop, Settings, Configure and the layout actions are on the window, switched off. **Same as the Python app's `discover_jobs`, add-job dialog and queue order on 52 cases (507 jobs) over a made tree of 406 files, folders, links and pipes** |
| GUI, step 2. The folders and the app log (`src/base/folders`, `src/base/log`) | `vsg folders [make]`, `Engine::folders`, `EventFolders`: every folder the app keeps things in, from one place (`resolve_folders`): `.config` next to the programs (the settings file `vsg.toml`, `logs`, `ocr`, `fonts`, `models`), `sync_output` and `temp_work` beside it; the settings `paths.output_folder` and `paths.temp_root`. The window makes its folders when it opens, as the Python app does. The app log is apart from what a command does: the command line adds to one `logs/vsg.log` (the run's first line, warnings and errors, how the command ended; put aside at 2 MB, three old files kept), the window starts a file of its own at every start (`logs/vsg-gui_<date>_<time>.log`, the newest ten kept). In it too: what Qt and libraries say, and what anything writes straight to the terminal (`log_capture_stderr`), also the last words before a crash. `--log <file>` keeps a command's whole run (its lines and its results) in a file. Not a port: the Python app has no app log |
| GUI, step 3. The settings window (`src/gui/SettingsDialog`, `SettingsLayout`, `settings_layout.inc`) and `vsg set` | The window is the Python app's options window, tab by tab: its eight tabs, its groups, its headings, its rows and their labels, in its order (the layout table is made from the Python window itself). A row the engine has a setting for is a control that changes it (a tick box, a list, a number box, a text field with a Browse button for a folder or a program), with the engine's help as its tip; a row it has none for is greyed out and carries the Python window's tip, and every tab says how many of its rows are not built. The settings the Python window has no control for (the tools, the model folders, the GPU, VideoDiff, a few more) are in the tab each belongs to. Save stores through the engine (`Engine::set_settings`); what the engine refuses is said in the window, which stays open. `vsg set <group.key> <value> ...` does the same from the command line; a setting reports its range. **The window's rows are the Python window's on all 141 controls of its 8 tabs; every one of the engine's 99 settings is in it once.** 78 of the 141 are built, 63 are not (the list is in `tests/test_gui_settings.py`, `NOT_BUILT`) |
| GUI, step 4. A job's analysis: `vsg analyze`, Analyze Only and Stop (`src/engine/analyze.cpp`: the first step and the job's shell) | `vsg analyze <source 1> <source 2> ...`, `Engine::analyze` (a queue of jobs, top to bottom), `EventJobStarted`, `EventJobFinished`. For each job: its folder under the output folder and its own log there (every line with the time of day), the tools checked, its work folder under the temp folder (gone when the job ends), then the analysis step: the sync mode, Source 1's container delays, each source's audio track by the language settings, the measurement (`correlate`'s, or VideoDiff's when that is the method), stepping and drift notes, the delay chain, the global shift, the final delays. In the window: Analyze Only runs the queue, each row shows its status and its delays, Stop ends the running job and starts no other. Four settings added (`analysis.sync_mode`, `lang_source1`, `lang_others`, `stepping_enabled`) and VideoDiff as a method. **Same as the Python app's own job run to analyse only (`JobPipeline.run_job`, as its Analyze Only does) on 23 cases over made files: every log line in the same order, every delay and the record of how steady each source's delays were; 19 analysed, 4 failed as there** |
| GUI, step 5 (the job's set-up, parts 1 and 2). A job's layout and its set-up window (`src/jobs/layout`, `setup`; `src/mux/chapter_source`; `src/engine/setup.cpp`; `src/gui/SetupDialog`) | `vsg setup <sources>` (what the set-up opens with), `vsg --steps <file> setup` (steps done as a user does them, then saved), `vsg layout`, `layout-states`, `layout-paste --from <n>` (inside a batch), `layout-remove`, `layout-clear`; `Engine::setup`, `setup_save`, `layout`, `layout_states`, `layout_paste`, `layout_remove`, `layout_clear`; `EventSetup`, `EventLayout`, `EventLayoutStates`. The job's id (of its sources' whole paths: not the Python app's, see "Fixed here"), the layout file (`temp_work/job_layouts/<id>.json`, the Python app's names and values, written beside and moved into place), the two prints of a job's tracks, the exact check of a paste, a pasted layout's rows on the other job's files; the set-up's rules (video only from Source 1, one Default per type, at most one Forced, what a row keeps for its kind of track, a saved layout put back onto the tracks); which sources can give the chapters. The window: opened by a double click on a job (or Configure…), the sources' tracks on the left, the output on the right with a row per track (Default, Forced, Set Name), drag, Ctrl+Up/Down, Delete, the row's menu, attachments, chapters; OK saves the layout and the job's row says "Configured". What opens windows that are not built (track settings, style editor, source settings, external subtitles, signs tracks, copy and paste of style edits) is there, switched off. **Same as the Python app's own set-up window and layout code on 158 set-ups (1,259 steps; 153 layout files), 51 pastes, 33 files read, 36 track lists' prints, 35 ffprobe answers and 256 chapter checks; and on four set-ups over real files, listed by the Python app itself** |
| GUI, step 6 (the job's set-up, part 3). The queue with layouts (`src/gui/MainWindow`) | A job that has a saved layout says "Configured" as soon as it is in the queue (`Engine::layout_states` when jobs are added), and a batch's row says how many of its jobs are. Copy Layout (one configured job of a batch selected) and Paste Layout (jobs of that batch selected, or the batch's own row for all of them) on the Queue menu and the right-click menu, through `Engine::layout` and `layout_paste`: a job whose tracks are not the same is skipped and said in the log; how it went is on the status line. A job removed from the queue loses its layout, a cleared queue and a closed window all of them (`layout_remove`, `layout_clear`), as the Python app's queue does. Not a port of code but of what the Python queue window does; what a paste writes is what `vsg layout-paste` writes |
| GUI, step 7 (the job's set-up, part 4). Track settings and the saved track names (`src/jobs/setup`: the track settings' rules; `src/jobs/track_names`; `src/base/pytext`: `casefold`; `src/gui/TrackSettingsDialog`, `TrackNamesDialog`) | A row's "Settings..." opens the track's settings, laid out as the Python app's window: the language (its list of 27), a custom name, and for its kind of track to FLAC (a lossless codec that is not FLAC), OCR (an image track), to ASS (SRT), rescale and the size; OK puts the values onto the row (`track_settings_offer`, `track_settings_of`, `set_track_settings`, which the `options` step of a steps file goes through too). The saved track names: `vsg track-names [add \| rename \| remove \| find]`, `Engine::track_names`, `EventTrackNames`; kept in `track_names.json` beside the settings file as the Python app writes it; their window (search, Add, Rename, Remove, Use Selected) opens from a subtitle track's "Saved…" and from the settings window's "Manage Saved Track Names…". `py::casefold` (Python's `str.casefold()`). The frame sync exclusions' button is there, switched off (part 7). **Same as the Python app's own track settings window (opened by the row, its controls set, OK) on the settings steps of the reference's set-ups (123 of 137 then; 133 of 142 now), on what it offers for 108 kinds of track, and as its saved-names code on 38 changes to a list, 20 searches and 8 files; `casefold` on every character there is** |
| GUI, step 8 (the job's set-up, part 5). A source's settings, and the analysis that follows them (`src/jobs/setup`: the source settings' rules; `src/engine/analyze.cpp`; `src/gui/SourceSettingsDialog`) | A right click on a source in the set-up: "Configure Correlation Settings..." opens the source's settings, laid out as the Python app's window: which of the source's audio tracks is correlated (for Source 1: which is the reference for every comparison; "Auto" goes by the analysis language), and for another source whether both are separated first; Reset; "Clear Source Settings" for a source that has some; the rows of the source's audio tracks carry the mark (`source_settings_offer`, `source_settings_of`, `set_source_settings`, `clear_source_settings`; the steps `source-settings` and `clear-source-settings`). The analysis of a job reads its set-up's source settings: the chosen reference track for Source 1's container delay and the decode, a source's chosen track, and the method and delay mode for separated sources when the source asks for separation and a mode is set (Source 1 is separated once for a job). **Same as the Python app's own source settings window (opened by the set-up window, its controls set, OK) on the 83 source-settings steps of the reference's 142 set-ups and on what it offers and opens with in 13 cases; and as the Python app's own job on 5 more cases of the analysis reference (28 in all): every log line and delay** |
| GUI, step 9 (the job's set-up, part 6). Subtitle files that are in no source, and signs tracks (`src/jobs/setup`; `src/engine/setup.cpp`; `src/gui/SetupDialog`) | "Add External Subtitle(s)...": the files picked are looked at with ffprobe (`vsg external-subtitles <file> ...`, `Engine::external_subtitles`, `EventExternalSubtitles`; `external_track`, `probe_external_subtitle`) and those with a subtitle stream are listed under "External Subtitles" (each is track 0 of its own file: its codec, its language tag, its file's name without the ending as its name); taken into the output like a source's track, with a "Sync to Source" list on its row (`sync_to_choices`, `set_sync_to`). "Create Signs Track..." in a text subtitle track's menu (SRT, ASS, SSA; a source's or an external file's) adds a second row made of that track, marked "Generated ⚠️ Needs Config" (`add_generated_track`, `can_make_signs`). The steps `external`, `sync-to` and `signs` of a steps file. Which styles a signs track keeps is chosen in the style editor (part 8); until then the row stays as it is made. **Same as the Python app's own set-up window (its "Add External Subtitle(s)..." on 8 made files, with ffprobe's own answers; its "Sync to" list; its "Create Signs Track...") on the 89 such steps of the reference's 158 set-ups, opened again and pasted** |
| GUI, step 10 (the job's set-up, part 8a). A subtitle track made ready for the style editor (`src/jobs/setup`: `edit_request`; `src/subtitles/editor`; `src/engine/edit.cpp`) | What the set-up window's "Style Editor..." does before the editor opens, and what the editor then shows, with no window yet. `edit_request`: which file and track a subtitle row is (a subtitle file that is in no source: the file), which video the preview plays (the row's own source; Source 1 for such a file), an image track with OCR ticked marked "OCR first", one without refused with the Python window's words. `Engine::edit_track` / `edit_row` (`vsg edit-track <file> [<track id>]`, `vsg edit-row --row <n> <sources>`, `EventEditTrack`): the track taken out with mkvextract into a folder of its source, the source's fonts once, SubRip made into ASS in memory (`editor_data`), and `editor_view`: every row of the lines table (number, layer, times cut to centiseconds, characters per second with its colour and tip, style, actor, the text with its star) and every style with its line count, its values and its four colours as the Styles tab holds them; the script the preview will draw. An image track with OCR ticked is refused until part 8h. **Same as the Python app's own code**: its "Style Editor..." run on 100 rows; its editor's state, lines table and Filtering tab on 81 files (445 lines: made-up styles and lines, every border of the characters per second, SubRip made into ASS); 14 tracks made ready on made files (mkvextract's file byte for byte, the fonts by name and content, the table, the styles, the preview's script) |
| GUI, step 11 (the job's set-up, part 8b). The style editor's rules without its window, and the queue's checks (`src/subtitles/editor`; `src/jobs/setup`; `src/engine/edit.cpp`, `setup.cpp`; `src/gui/MainWindow`) | The editor's document (`EditorDoc`, `open_editor`): a track with the row's records of an earlier visit put on it. What the Styles tab's controls hold for a style and what a changed control writes (`style_form`, `apply_style_form`; `base/numbox.h`: the two-decimal number box, now also behind the size multiplier), Reset, the font replacements put on the styles (`set_font_replacements`), the filter (mode, styles, lines forced in and out, `kept_lines`), and the three records it hands back (`style_changes`, and the records as the layout's JSON and back). The steps of an editor steps file (`apply_editor_step`): `vsg --steps <file> edit-track <file> [<id>]` does them and shows the records; `vsg --row <n> --steps <file> edit-row <sources>` does them on a row of a saved set-up, puts the result on the row as OK does and saves the layout: a signs track can be set up from the command line. In the set-up: `set_style_edits` (OK), `copy_style_edits`, `paste_style_edits`, and the steps `style-edits`, `copy-style-edits`, `paste-style-edits`. The queue's checks (`check_layout`, `Engine::layout_issues`): run when a layout is saved or pasted and when the configured jobs are listed (`vsg layout-states`: each job's issues and tip); the main window shows "Configured ⚠️" with the reasons in the details and as the status's tip. **Same as the Python app's own code**: its Styles tab's controls on 15 styles; 56 editor sessions (334 steps, after each: the style changes, the font replacements, the filter, the lines kept) driven through its editor state and real tabs; what its set-up window puts on a row at OK in 96 cases; its copy and paste of style edits in 16; its queue's two checks on 26 layouts with given styles and on made files |
| GUI, step 12 (the job's set-up, part 8c). A frame with subtitles drawn on it, and what the lines table works out (`src/media/subtitle_draw`; `src/subtitles/editor`; `src/engine/edit.cpp`; `mk/fontlibs.mk`) | `SubtitleDrawer`: a script (an ASS file's text, from memory) laid out by libass, called directly, and its pieces put on an RGB picture as FFmpeg's filter puts them (`blend_mask`: `ff_blend_mask` for 8-bit pictures); `pass` for a frame that is played past (libass keeps a line where it put it while the line stays on screen). Which frame a time means: `frame_shown_at`, `first_frame_from` (where a line that starts then is first seen), on the frame index's times in whole milliseconds. `vsg sub-frame <video> <subtitle file> <out.png>` (`--frame`, `--time`, `--start`, `--play-from`, `--fonts`; `Engine::sub_frame`, `EventSubtitleFrame`); the video's frame index is kept in `vs_indexes` under the work folder, as in the Python app. libass and the font libraries under it are now in our programs too, joined into one object whose inner names are private (`FONT_BUNDLE`), so that they meet neither OpenCV's own FreeType and HarfBuzz nor the machine's, which Qt loads. For the lines table: `overlapping_lines`, `has_effect_tags`, `flagged_lines`, `next_flagged`, `filter_said`. **The picture: the same bytes as our `ffmpeg` gives with its `ass` filter**, on a video whose pictures are RGB as stored, for 10 frames gone to directly (ffmpeg seeking to the frame) and 5 played to (ffmpeg run from the start): plain and stacked lines, a fading sign, a half see-through drawing, a turned line running off the picture, a boxed line, karaoke, a line left of the picture, and a line in a font that only the fonts folder gives (the machine's own FFmpeg 7.1 gave the same bytes on the frame it was tried on). The cutting of a piece at the picture's edge, which libass never asks for, on 8 made pieces. **The table: same as the Python app's own table and state** on 32 tables (overlaps of every line, 40 texts for the effect tags, the flagged lines, "Next" from every line, the count line) |
| GUI, step 13 (the job's set-up, part 8d). The style editor's window: preview, lines, Styles tab (`src/gui/StyleEditorDialog`, `SetupDialog`, `MainWindow`; `src/engine/preview.cpp`, `engine/editor.h`) | A subtitle row's "Style Editor..." asks the engine for the row's track (`edit_row`, into a folder of this set-up window's visit) and opens the editor on it: the preview on the left (Play, one frame back and one frame on, a slider, the time and the frame number), the panel on the right (Styles; Filtering and Fonts are there, switched off), the lines table below with its characters-per-second colours. A click on a line shows the first frame the line is on, picks its style and marks the lines on screen with it. A changed control is a step of the editor done by the engine's rule (`apply_editor_step`), the controls then show what the document holds, and the preview is drawn again from memory. OK puts the three records on the row (`set_style_edits`); Cancel leaves the row. "Copy Style Edits" and "Paste Style Edits" in a row's menu. The preview's pictures come from a session the engine keeps open while the window is (`Engine::preview_open`, `preview_show`, `preview_close`; `EventPreview`, `EventPreviewFrame`): a frame that is played to is laid out after those before it, a frame that is gone to afresh. What the editor took out of the files goes when the set-up window closes (`edit_close`); the frame index stays. **The picture in the window is, byte for byte, what `vsg sub-frame` draws** for the document's script and the frame, gone to and played to; the lines, styles and controls are what `vsg edit-track` gives, and the style changes OK saves are those of the same steps done by `vsg --steps`. On a real episode (1440 by 1080, 10-bit HEVC, 3,157 lines, debug build): 7 s to open the first time (the frames indexed), under 2 s after that, and playing at full speed (122 frames in 5 s, none left out) |
| GUI, step 14 (the job's set-up, part 8e). The style editor's Filtering panel (`src/gui/StyleEditorDialog`, `SetupDialog`) | The panel where a signs track is told which lines it keeps: include or exclude, a tick for every style with its line count, Select All and Select None, the count line ("Result: N events kept, M events removed"). "Preview filter in events table" greys the lines the filter drops; "Flag excluded lines with effects" puts ⚠️ on the dropped lines that hold an effect tag, says how many there are, and "Next ▶" goes from one to the next. A line's own menu in the table: "Force include (keep)", "Force exclude (remove)", "Clear filter override" ("Change style..." is there, switched off until its part). The style of the picked line is in bold in the list. "Edit Generated Track..." in a signs row's menu opens the editor on this panel; OK puts the filter on the row, which is then "Generated" and says what it keeps, and the styles its source uses are kept with it for the queue's check. Every change is the engine's step (`apply_editor_step`); what the table marks is the engine's (`kept_lines`, `flagged_lines`, `next_flagged`, `filter_said`). **Same as `vsg --steps ... edit-track` for the same steps**: the lines kept and flagged, the count line and the filter that is saved, on the made files |
| GUI, step 15 (the job's set-up, part 8f). The style editor's Fonts panel (`src/gui/StyleEditorDialog`; `src/subtitles/editor`: `font_choices`, `font_rows`, `picked_fonts`, `replacement_font_files`; `src/engine/preview`: `Engine::fonts`; `src/media/subtitle_draw`) | The panel that puts another font in a style's place: a row for every style that names a font (the font the file has for it), each with a list of the fonts of the user's fonts folder, every entry drawn in its own typeface; "Apply Replacements" makes the picks the document's (a pick alone changes nothing), "Refresh Fonts" reads the folder again, "Clear All" takes every replacement away. The preview is then drawn with the replacement fonts: their files are read and handed to libass from memory, nothing is copied anywhere. OK puts the replacements on the row ("Styled \| Fonts: 1") and into the layout. New commands and options: `vsg fonts [<folder>]` (the folder's fonts and the list the panel offers), `vsg sub-frame --font-file <file>` (may be given more than once), `preview_fonts` in `edit-track`'s answer. **Same as the Python tab** for what the lists offer, which entry a style with a replacement shows and what Apply hands back: 15 cases run on Python's own `FontsTab` (`tests/reference/gen_editor_rules.py`, the made fonts of `tests/data/fonts/find` and two named with a bracket, `tests/data/editor_fonts`). **Same as our ffmpeg's `ass` filter, byte for byte**, for a script drawn with a single font file against the same font in a fonts folder; **the window's picture is `vsg sub-frame`'s byte for byte** after Apply, after Clear All and when a row with a replacement is opened again. 30 of 30 deliberate breaks were caught by a test. Not checked by a test: how a dropped-down list is drawn (looked at in a picture: each font in its own typeface), and the words "Fonts folder: (not set)" in the window (the default fonts folder is always there; `vsg fonts` on a folder that is not there is tested) |
| GUI, step 16 (the job's set-up, part 8g, first half). The favourite colours (`src/jobs/favorite_colors`; `Engine::favorite_colors`; `src/gui/FavoriteColorsDialog`, `StyleEditorDialog`) | Colours kept under a name for a subtitle style's colours, in `favorite_colors.json` beside the settings file (the Python app's file: its layout, its keys; whatever else an entry holds is kept). In the style editor a star beside each of a style's four colours asks for a name and keeps the colour, and a menu beside the star gives a favourite to that colour (a style change like any picked colour) and opens "Manage Favorite Colors": the list with a hint of each colour, a name or a colour changed and saved, "Add Color...", "Delete" (it asks first). New command: `vsg favorite-colors [add <name> <colour> \| update <id> <name> [<colour>] \| remove <id>]`. **Same as the Python app's own `FavoriteColorsManager` and windows**: 10 files as they may be found (none, good, entries that are no favourites, no JSON) read and added to, 35 steps of adding, changing and removing with the file's text after each (an id and a time put aside: they are random and of the moment), what the Styles tab's menu and the manage window's rows show (the real widgets), and what the two windows make of a typed name (`tests/reference/gen_favorite_colors.py`). 46 of 46 deliberate breaks were caught by a test. Not checked by a test: the three small windows themselves (the name asked for by the star, the colour picker, Delete's question; a test gives their answer), and a time written without its fraction when the microsecond is nought |
| GUI, step 17 (the job's set-up, part 8g, second half). The script edits: Resample, Strip Tags, a line's style (`src/subtitles/editor`: `ScriptEdits`, `apply_script_edits`, `strip_style_tags`, `resample_script`, `strip_tags`, `restore_tags`, `set_line_style`; `src/jobs/layout`, `setup`; `src/gui/StyleEditorDialog`) | What the style editor does to the script itself is a record on the row and in the layout like the style changes (`script_edits`: `{"resample": [w, h], "stripped_lines": [...], "line_styles": {"5": "Signs"}}`; a row without any has no such name in its layout file, which is then the Python app's as before), and one function makes the edited track of a file and its records: the editor's document is made by it anew after every such edit, and the job is to make its track by it. "Resample..." (a small window: the script's size, a size to type, "From Video") resamples the script from the file, whatever it was resampled to before, and the style values that were changed go along; the script's own size takes the resample away. "Strip Tags" takes the style tags out of the lines that are selected (the table now selects several: Ctrl, Shift) and says how many lost one. A line's menu: "Change style..." and, new, "Restore stripped tags". The panel says the script's resolution and whether it is resampled; the row says "Resampled 1920x1080" and "Line edits: N". Steps: `resample`, `strip-tags`, `restore-tags`, `line-style`. A paste onto another job keeps the resample (with the style changes it belongs to) and drops the line edits (line numbers are the other file's, as with a filter's forced lines); "Copy / Paste Style Edits" carries the resample along. **Same as the Python editor byte for byte** for what its preview is drawn from: the strip rule on 53 texts (the real Styles tab) and what it says, and 15 editor sessions (after every step: the script, the lines the filter keeps, every line's style); two more sessions are apart on purpose (below). **And in all 17 sessions the track made anew of the file and the saved records alone is the editor's, byte for byte**: what the job will put in the output is what the preview showed. Through `vsg edit-row` the same holds for a layout file read back; in the window the pictures are `vsg sub-frame`'s. 42 of 42 deliberate breaks were caught by a test. Not checked by a test: the list a line's "Change style..." asks with (a test gives its answer); that a signs track's kept style list is the file's own when lines were given another style; a layout file with script edits read by the Python app |
| GUI, step 18 (the job's set-up, part 8h). An image track in the style editor (`src/engine/edit.cpp`, `engine.cpp`: `ocr_track`; `src/gui/SetupDialog`, `MainWindow`) | A VobSub or PGS row with "Perform OCR" ticked is read by OCR before the editor opens, and the editor then works on that text like on any track (styles, fonts, filter, script edits; its result is the row's and the layout's). The reading is the OCR command's own (`Engine::ocr` split in two: `ocr_track` reads the track, `ocr` writes its files), with the ocr settings in effect and in the track's own language, as the job will read it; neither the report nor the debug folder is written. The text is kept in the visit's folder (never beside a file of the user's) and read from there when the row is opened again in the same set-up; the folder goes when the set-up closes. While it is read the set-up window says how far it is ("Reading the track with OCR… 42%") and has a "Stop"; a stopped reading leaves the set-up as it was ("Stopped."). Without the tick the window says the Python window's words ("This is an image-based subtitle..."). New: `vsg --ocr [--lang <l>] [--answers <file>] edit-track <track file>`; `vsg --answers <file> --row <n> edit-row <sources>`. **Same as the OCR command, and so as the Python app's OCR, for the same answers of the model**: the editor's script is the track `vsg ocr` writes, on a PGS and a VobSub track, given as files and taken out of a Matroska file; the window's lines are the command's and its picture is `vsg sub-frame`'s byte for byte. "Stop" was pressed on the real model's reading (the test is skipped where the model or the graphics card is not there). 12 of 12 deliberate breaks were caught by a test. Not checked by a test: the line that says how far the reading is (it is gone when the reading ends) |
| The job, part J1. The frame of a merge job, and its extraction step (`src/engine/analyze.cpp`: `run_job`, `merge`; `src/engine/merge.cpp`: `extraction_step`; `src/engine/job_run.h`; `src/mux/plan.h`) | `vsg merge <sources>` (`Engine::merge`, `merge_sources`): every job by its saved layout (none: "Manual layout required for merge."), the rows in the user's order; the analysis told which tracks are merged (whether a global shift is needed, and a delay required for every source); then the steps of a merge as far as they are built, each with its check, a failure said as the Python job says it. So far the extraction: pictures of another source than Source 1 left out, every source's container delays (Source 1's sound from where its pictures start) and the shape its pictures are shown in, the tracks the rows name taken out, a subtitle file from outside copied in, every row a plan item with what is ticked on it and the style editor's records (the script edits among them), a signs track given a copy of the track it is made of; the check that every row has its file. `--stop-after <step>` ends every job after a step and keeps its work folder; without it the job runs every step there is, says that the rest is not built, and leaves nothing. An `EventJobPlan` after the last step that ran; the job's result is "Partial" with the step it reached. A stepped source whose sound is merged gets one delay and a warning until stepping correction is ported (the maintainer, 2026-12-03). **Same as the Python job's own steps** (`tests/reference/gen_job.py`: the set-up made in the Python window, the layout read as its queue reads it, `Orchestrator.run` stopped before the audio step) on 16 jobs over made sources with MPEG-2 pictures, PCM, AC-3 and FLAC sound, ASS, SSA, SubRip, PGS and VobSub tracks, fonts and chapters: 1,166 log lines in order, 46 plan items field for field, the delays and container delays, and the 49 files left in the work folder byte for byte; three jobs end with the Python job's error. 3 of 3 deliberate breaks were caught by a test (a handful from here on, and the part's own tests only: the maintainer, 2026-12-03; the whole suite is run once at the end of the job's steps). Not checked by a test: Stop pressed during the extraction; a signs track taking over a delay or a "Sync to" from the track it is made of (no made file gives a subtitle track either); a size multiplier of 0 in a layout file |
| The job, part J2. The audio step (`src/engine/audio_step.cpp`: `audio_step`, `job_frame_table`; `src/audio/route`: the rules it asks) | Every audio track of a merge goes one way, as in the Python job: into **FLAC** with its whole delay in the samples (a track the user ticked that can be one, or a FLAC that needs a change: a cut at the start or digital silence, and with "Trim audio to the video end" the end cut at the sample where Source 1's pictures end), **cut in its own codec** by whole units with what is left of the delay for mkvmerge (AC-3 and E-AC-3, with the dialogue normalisation taken out when that is set; TrueHD, DTS, AAC, MPEG audio; PCM and Opus to the sample), or **left as it was taken out** (Vorbis, a codec the app does not cut, a FLAC that needs nothing). A track that was to be FLAC and cannot be is listed with the reason; a failed encode keeps the original, cut in its codec, and is listed; a refused cut leaves the track to mkvmerge and is listed; the cut file is held against mkvmerge's reading of the file it was cut from. Source 1's frame times are read once in a job, their index kept in the work folder (`job_frame_table`, for the later steps too). The check after it: one outcome for every audio track, a converted track has its FLAC and its original, a ticked track is converted or listed. The rules are a module's (`src/audio/route`: whether a track may be FLAC and why not, where Source 1's audio starts after its pictures, where the pictures end in the output, a track's exact delay and what mkvmerge would have made of it, the cut file's check); the step is their order. `vsg merge --stop-after audio`; `EventJobPlan` carries every track's outcome and the step's lists. Two settings came with it: `mux.trim_audio_to_video_duration` and `analysis.drift_correction_enabled` (which only words a log line, as in the Python app); their rows of the settings window are live. In the analysis a drifting source whose audio is merged is now noted for the step to say, as the Python job does, and a stepped source is no longer said to give "no audio or subtitle tracks" when it does. **Same as the Python job's own steps** (`tests/reference/gen_job.py`, moved on to stop before the subtitle step) on 27 jobs over made sources, among them one file with the sound in eleven codecs, one whose FLAC track does not decode and whose AC-3 track has a broken frame, and a source that runs past the pictures' end: 3,093 log lines in order, 121 plan items field for field, the outcome of 81 audio tracks (the way, the delay, the samples cut or added, the units dropped at either end), the five lists, and the 162 files left in the work folder byte for byte, the FLACs and the cut files among them (an Ogg file without its serial number, which mkvextract draws anew at every run). The rules alone: the same answers as the Python step's own functions on 2,091 questions (`tests/reference/gen_audio_route.py`). 5 of 5 deliberate breaks were caught by a test. Run for this part: its own tests and those of what it touched (110), not the whole suite. Not checked by a test: the line for a drifting source (no made sound drifts and still matches: with the noise the sources are made of, a track at another speed matches in no window); Stop pressed during the step; frame times that cannot be read (the warning, and no trim); a real cut file that mkvmerge reads otherwise than its extraction (the rule is held on 144 made listings); E-AC-3 with Atmos, whose dialogue normalisation is kept (no made file has Atmos); the new warning for a stepped source that gives only subtitles (no made stepped file has any) |
| The job, part J3. Attachments, the merge, the output: the first whole merged file (`src/engine/merge.cpp`: `attachments_step`, `plan_step`, `merge_output`; `src/engine/analyze.cpp`: the rest of `run_job`; `src/gui/MainWindow`: Run Queue) | `vsg merge <sources>` now ends in an output file: after the audio step the fonts of the sources chosen for it are taken out, the plan is made mkvmerge's options (the builder of 3c) with the check that every file they name is there, the options are written as `opts.json` (and into the log when `log.show_options_json` or `log.show_options_pretty` is set), mkvmerge is run, and its file is moved into the job's folder under Source 1's file name (an older file of that name is replaced). The result is "Merged" with the output's path and the audio step's lists; an `EventJobPlan` with mkvmerge's options ends every merged job; `--stop-after attachments` and `plan` end a job there. **Not built yet, and what a job does about each:** the subtitle step (a subtitle row goes into the output as it was taken out and mkvmerge moves it, which is what the Python step does with a row that asks for nothing more; a job with a row that asks for more (OCR, conversion to ASS, Rescale, a size multiplier, style or font changes, script edits, a signs track) is not started, and says which row), chapters (the output has none; said, and noted on the job, unless the set-up asked for none), the final audit (said, and noted on every merged job). **Guard**: a job whose output would be written over one of its own sources is not started (the maintainer, 2026-12-03). **Run Queue** in the window is switched on: every job of the queue that is set up is merged, a job that is not is passed over and says so on its row (`Engine::merge(..., skip_unconfigured)`), the status bar counts both, a merged job's panel shows its output. **Same as the Python job** (`tests/reference/gen_merge.py`: the Python worker's own `JobPipeline.run_job` to its output file, the final audit's place taken by a look at the job) on 11 made jobs, with no chapters asked for and no subtitle row that asks for more than to be passed on: 1,718 log lines in order, mkvmerge's options (793 tokens), the result, and the output file taken apart again: what mkvmerge lists of it (the container, 65 tracks with every property but the unique ids and the dates, 4 attachments, no chapters), every track's data taken out again byte for byte and the time of every block. Among them one file with eleven audio codecs merged twice (cut at the start; moved later), text and image subtitle tracks passed on, a job whose end is trimmed, and a job the Python app fails: mkvmerge ends with a warning for a broken AC-3 frame, and the job is failed and its output dropped. 5 of 5 deliberate breaks were caught by a test. Run for this part: its own tests and those of what it touched (143), not the whole suite. Not checked by a test: Stop pressed while mkvmerge runs; an output folder on another disk than the work folder (the copy instead of the rename); an attachments step that fails; a batch run from the window (the window's test has jobs added alone) |
| The job, part J4. The subtitle step, text tracks (`src/engine/subtitle_step.cpp`: `subtitle_step`, `subtitle_track`, `source1_grid`; `src/engine/merge.cpp`: the replacement fonts of `attachments_step`) | Every subtitle row of a merge goes its way, as in the Python job: a row that asks for nothing is passed on as it is and mkvmerge moves it; every other text row (ASS, SSA, SubRip, WebVTT) is read, filtered when it is a signs track, synced (time-based: left to mkvmerge, or with "Apply delay directly to subtitle file" moved here by the unrounded delay, and the delay then taken away from mkvmerge), cut at the video's end when "Clamp Subs to Video End" is set, given its font names, its style changes, the Rescale tick (onto Source 1's picture, with the shape of both videos' pixels) and the size multiplier, and written once with the rounding that is set; SubRip ticked for it is written as ASS. Source 1's video is looked at once in a job (its length, its frame rate), and its real frame times are read where the Python job reads them. **The style editor's script edits** (Resample, Strip Tags, a line's style) are made on the track before anything else, by the editor's own function (`apply_script_edits`): the track the job writes is the track the editor showed, byte for byte (not the Python job's: there they never arrive). The font files the rows' font replacements name are copied into the work folder and attached. The check after the step: a row converted to ASS is ASS, every row has its file. `vsg merge --stop-after subtitles`. Three settings came with it (`subtitle.rounding`, `subtitle.clamp_to_video_end`, `subtitle.time_based_use_raw_values`); their rows of the settings window are live. A job is now refused only for a track read by OCR, and for an image track whose delay is to be put into the track (part J6). **Same as the Python job** on 36 jobs stopped after the subtitle step (`tests/reference/gen_job.py`, stopped before the chapters; a job with an OCR row a step earlier): 4,592 log lines in order, 150 plan items, 216 files left in the work folder byte for byte, the written subtitle files and the dump of everything a track holds among them (its work folder's path and the time of day left out); 21 tracks worked on, 8 passed on. And on 13 whole merges (`gen_merge.py`), two of them with worked-on subtitles (restyled with a font of the user's, SubRip as ASS, a signs track with its lines chosen; the delay put into the lines): the output files taken apart again. The rows' style records are put on by hand in the reference, as the style editor would have left them (no step of the set-up window makes them). 5 of 5 deliberate breaks were caught by a test. Run for this part: its own tests and those of what it touched (446), not the whole suite. Not checked by a test: a line moved before 0 (no made track has a line early enough for the made delays; the warning and the mismatch lines after it are ported by reading); a WebVTT row in a job; Stop pressed during the step; a track that cannot be read or written |
| The job, part J5. Video-verified sync in the job (`src/engine/subtitle_step.cpp`: `video_verified_pass`, the sync paths of `subtitle_track`, `frame_audit`; `src/engine/engine.cpp`: `match_videos`) | With `subtitle.sync_mode` set to video-verified, the subtitle step first matches every other source that gives subtitle rows against Source 1's pictures, once for the source (the measurement of `vsg video-verify`, split out as `match_videos`: the first backend's pass, a second backend's as a check when one is named); MPEG-2 and interlaced video is not matched and keeps the audio's delay, as in the Python job. The delay found is the source's delay for its subtitles, and for them only: the audio keeps its own. Every text track is then moved in its lines: a track of a matched source by that delay, by whole frames on both videos' real frame times where the match bears it out ("Exact frame snap"), else by the one delay; Source 1's own tracks by the global shift alone. After the move the frame audit says how many lines the rounding would put on another frame, and the track is written with Source 1's frame grid, which keeps each on its frame ("[FrameAudit] Corrected"). mkvmerge is told no delay for a moved track. A job with an image subtitle row is not started in this mode yet (such a track is moved in the app: part J6). One setting came with it (`subtitle.sync_mode`); a Python setting's row in the settings window now goes first to the native setting named by its group ("subtitle_sync_mode" is `subtitle.sync_mode`, the audio's "sync_mode" stays `analysis.sync_mode`). **Same as the Python job** on 41 jobs stopped after the subtitle step (5,954 log lines, 173 plan items, 251 files left byte for byte), five of them video-verified over made sources whose pictures are MPEG-4 (matched) or MPEG-2 (left alone): pictures that say what the sound says (six frames) and one frame more (seven: -291.667 ms against the sound's -250), a job moved later by a global shift, a file's own subtitles; and on 15 whole merges, two of them video-verified (the outputs taken apart again). The pictures are described by their perceptual hash in these jobs (whole numbers; the SSCD backend's pass is held against Python by `tests/test_gpu_video_verify.py`). How long the matcher's passes took is left out of the line comparison. 5 of 5 deliberate breaks were caught by a test. Run for this part: its own tests and those of what it touched (134), not the whole suite. Not built with it, each a setting that stays greyed: the frame audit's report file (`video_verified_frame_audit`) and the matcher's report in a job (`video_verified_debug_report`), which go where the debug folders go (part J9), and the visual check (`video_verified_visual_verify`, pictures of both videos side by side: not ported). Not checked by a test: a second backend as a check inside a job (in the command it is); a pass that cannot match and falls back; a formula's grid where real frame times cannot be read; Stop pressed during a pass |
| The job, part J6. Image subtitle tracks in the job (`src/engine/subtitle_step.cpp`: `ocr_row`, `image_track`) | The last two ways of a subtitle row, as in the Python job. **Read by OCR** (the row's tick): the track is read as `vsg ocr` reads it (the user's OCR settings, the track's language, the report into the app's logs folder), the text takes the row's place as ASS and goes the text tracks' whole way (the script edits, a signs track's filter, the sync, the style changes), and the image track itself is kept beside it, named "Original" (or "<name> (Original)"), placed after the last subtitle track and moved by mkvmerge. The user's default OCR font, when one is set and found in the fonts folder, is put among the row's font replacements for the styles Default and Top, which is what gets its file attached; a replacement the style editor made for a style stands. A reading that fails leaves the image track as it is. **Moved in the app** (an image row without OCR, whenever the delay is put into the tracks: video-verified sync, or "Apply delay directly"): a PGS track's segments or a VobSub track's index get the delay as one whole number of milliseconds, chosen where Source 1 has a frame grid so that most starts and ends stay on the frame they were meant for (by the matched frame offset where a frame match is borne out by both videos' real frame times; else by the delay in whole frames, or by where the exactly shifted time lands), an event that would start before 0 dropped; the pictures are not touched; mkvmerge is told no delay. What the move did is kept for the final audit. With this no job is refused for its subtitle rows any more. One setting came with it (`subtitle.bitmap_frame_alignment_audit`). `vsg merge --answers <folder>` reads a job's OCR rows from kept answers (`<track file name>.answers.json`) in the model's place, for the tests. **Same as the Python job** on 50 jobs stopped after the subtitle step (7,696 log lines, 209 plan items, 320 files left byte for byte) and on 18 whole merges (the outputs taken apart again). Nine of the jobs are this part's: tracks read by OCR (with the user's font attached, with a font no one has, with the debug folder, in video-verified mode), and tracks moved by the sound's delay, on a file's own frames, by whole frames after a frame match (six frames, and seven against the sound's six), with a global shift, and beside MPEG-2 pictures that are not matched. The OCR model's place is taken on both sides by the same written answers, as in `tests/reference/gen_ocr_command.py`. Set aside in the comparison: what an OCR run says as it goes and of the lists it loaded (the Python app writes that to its application log), and the dump of a track read by OCR (Python lists a line's unknown words in the order of a set). 5 of 5 deliberate breaks were caught by a test. Run for this part: its own tests and those of what it touched (8 test files), not the whole suite. Not built with it: the per-event report of a moved image track (`bitmap_timing_debug_report`, with the debug folders: part J9). Not checked by a test: the model itself run inside a job (the tests read from kept answers; the model is held against Python by its own tests); a named image track kept as "<name> (Original)"; an OCR that fails in a job; a font the style editor already replaced for Default or Top; an image track whose index or pictures cannot be read; an event dropped for starting before 0; Stop pressed during a reading |
| The job, part J7. Chapters (`src/mux/chapters`, `src/engine/chapters_step.cpp`, `src/base/xml`) | The output gets its chapters, as in the Python job. **The rules** (`src/mux/chapters`): the chapter file `mkvextract <file> chapters -` prints is read, its times are moved (by another source's offset first, then onto keyframes when that is on, then by the global shift in whole milliseconds, which is what mkvmerge moves the video by), tidied up (sorted by start, a chapter at the same start as the one before dropped, every chapter ending where the next begins and the last at Source 1's length), renamed "Chapter NN" when that is on (each keeps its first name's language), and written again for mkvmerge. The snap is to Source 1's keyframes as its file stores them: the keyframe before, or the nearest, within the threshold; a chapter already on a keyframe's frame keeps its exact time. **The step**: the set-up's choice is followed: "None" (no chapters), Source 1's, or another source's. Another source's are taken only when its video goes together with Source 1's (the check of `mux::chapter_donor_refusal`); they are moved by what puts that source on Source 1's pictures: the frame match already made for its subtitles, a frame match made now for the chapters alone when the sync mode is video-verified, else the delay measured on the sound; and its first chapter, when it stood at 0, stays at 0. A source that is not in the job, whose video is refused or that has no chapters gives way to Source 1's, said in the log, in the plan and as a note on the job. A chapter file that cannot be read never ends a job (message 503/504): the output is then without chapters. **The XML reader** moved from `src/ocr` to `src/base` (the one reader for the OCR lists and the chapters, as proposed under the maintainer's answers, point 2), with a writer beside it; expat is now base's library. Five settings came with it (`chapters.rename_chapters`, `snap_chapters`, `snap_mode`, `snap_threshold_ms`, `snap_starts_only`): the settings window's Chapters tab is whole. `vsg merge --stop-after chapters`; the plan event carries the chapter file and whose chapters were asked for and are used. **Same as Python**: the rules on 277 chapter files written byte for byte and 110 questions about times and ffprobe's answers (`tests/reference/gen_chapters.py`, `vsg-unit chapters`); the job on 61 jobs stopped after the chapters step (9,754 log lines, 235 plan items, 400 files left byte for byte, 52 of them chapter files) and on 22 whole merges, four of them with chapters (the outputs taken apart again, their chapters read back with mkvextract). Eleven of the jobs are this part's: Source 1's chapters snapped (to the keyframe before; to the nearest, ends too, with a global shift) and renamed, none, another source's by the sound's delay (earlier and later than Source 1, and with a global shift), by its pictures (as measured for its subtitles, and measured for the chapters alone), one without chapters, one with MPEG-2 pictures, one the job has not. Set aside in the comparison: the chapter ids (mkvmerge draws them when the made files are written). 5 of 5 deliberate breaks were caught by a test (one only after a job was added for it: a chapter source later than Source 1). Run for this part: its own tests and those of what it touched (10 test files), not the whole suite. Not checked by a test: a chapter file mkvextract cannot give or that is no XML, inside a job (the rules' own test has the faulty files); Stop pressed during the step; a frame match for the chapters that finds nothing |
| The job, part J8, first go. The final audit: its frame and the checks that need only the plan, the output's track list and ffprobe's stream list (`src/audit`, `src/engine/audit_step.cpp`) | Once the output is in its place it is read back (mkvmerge -J, ffprobe's streams) and held against what the job planned, as the Python job does: every check in Python's order, every line of the log Python's, every finding an issue of the job's result and a note on the job (the main window: "Merged · 2 notes", and the notes in the panel). The audit changes nothing and never ends a job. **The frame**: the opening and closing lines with the count, the output read back (when its track list cannot be read nothing is checked, and the job says so), the plan put in the output's order (a kept original after the last track of its kind), the track count, ffprobe told to look longer into a file when a delay above 5 seconds was applied or a source's track starts that late, each source asked once for the whole audit. **The 20 checks built**: the flags (one default per kind, one forced subtitle track), the track order, the languages, the names, the codecs (no track transcoded; a track read by OCR or written as ASS is ASS), the FLAC conversions (each converted track is a FLAC in the output; failures; channel layouts that are not FLAC's own), the attachments (each planned file there, by name and size), the video's properties against Source 1's (size, field order, the container's field order and 3D mode, transfer, primaries, colour space, range, chroma location, pixel format and chroma subsampling, shape, frame rate, the HDR10 mastering and light level records), Dolby Vision, Atmos and DTS:X, the channels and their layout, sample rate and bit depth, drift that was found (it is never corrected), stepping found in a separated source, the global shift, and what the subtitle step recorded (lines that end after the video, the sync's record, the frame audit with Source 1's timeline notes, image tracks moved in the app, lines put at 0). **Not built yet** (seven checks: they log their heading, and the job says once, with message 567 and a note, how many are not built): Audio Sync Delays, Audio Cut in Its Codec, Audio Duration vs Video, Subtitle Formats, Rescaled Subtitles vs Black Bars, Sliding-Window Verification Confidence, Chapters: the second go. The Stepping Correction Quality check says nothing of a job without a stepped source, as in Python; for a job with one it is named as not built (the third go, with stepping correction, as the parts of two built checks that look at a corrected track). New: the module `src/audit` (plain data in, lines and issues out; the tools come in as a function), the engine's `audit_step`, message numbers 520 and 521, `audit` in a finished job's JSON (`ran`, `issues`, `not_built`); a plan item now records that its sync ran and which lines were put at 0, and the job keeps the order its audit records were made in. **Same as Python**: the rules on 448 cases (`tests/reference/gen_audit.py`, the Python auditor classes run on written jobs and tool answers; `vsg-unit final-audit`): every line in order (a tool run is a line, so which file is asked when, and with which arguments, is compared) and every issue; 424 cases of one check alone, 24 of the whole audit, 240 of them seeded random track lists. And on the 22 whole merges of `tests/data/merge.json`, whose reference now runs Python's real audit: the audit's lines under the built checks' headings and their findings (29 of Python's 59 findings on those jobs are of built checks: 15 VideoMetadata, 11 CodecIntegrity, 2 SubtitleDuration, 1 FrameAudit). Set aside in the comparison: what Python's seven unbuilt checks say under their headings, their 30 findings, and the audit's closing count (it counts those too). 5 of 5 deliberate breaks were caught by a test. Run for this part: its own tests and those of what it touched (7 test files), not the whole suite. Not checked by a test: an output whose track list cannot be read, in a real job (the rules' test has it); Stop pressed during the audit; drift, stepping flags and a separated source's stepping in a real job (no made file drifts or steps; the rules' test has them); lines put at 0 in a real job |
| The job, part J8, second go. The final audit's other seven checks (`src/audit`: `sync_checks.cpp`, `passthrough_check.cpp`, `match_checks.cpp`, `chapter_checks.cpp`, `subtitle_file_checks.cpp`) | With these the audit runs every check the Python job runs on a job without stepping correction, and its closing count is Python's. **Audio sync**: each audio track's delay as the container states it and as its first packet has it (ffprobe), against the delay the job worked out; for a delay before 0 where those are allowed, against what cutting whole frames leaves of it; and a track of another source that starts at another time in its file than the track that source was measured on is named, with the difference (the case of "Python behaviour kept as it is", item 164). **Audio length**: each audio track's end against the video's (the last packets, ffprobe): a track trimmed to the video's end ends there, a track cut in its codec one unit's rest after it, any other is reported when it runs 0.6 s past. **Tracks cut in their codec**: each one's first frame at the delay mkvmerge was given, from the track list; or, with the new setting `mux.verify_passthrough_frames` (the Python window's "Verify audio cut in its codec"), every cut track taken out of the output again with mkvextract and held against the file the app wrote: byte for byte (AAC by its payloads, Opus by its packets, PCM by its samples), the first frame at exactly the given delay, every frame of a codec cut by bytes within half a millisecond of its exact time. **Frame match confidence**: for every source whose pictures were matched, the confidence, a correction for files that start at different times, whether frame numbers and times agree in both files, the second backend's word; a source the matcher could not run for is always a finding. **Chapters**: whose chapters were used against whose were asked for, a first chapter put back at 0, and the output's chapters against the chapter file the job made (count, starts, the rename, no two at one time, order). **Subtitle formats**: every subtitle row is in the output, a track read by OCR is text and one written as ASS is ASS, a rescaled script has the video's size, a size multiplier shows in the styles' sizes, and OCR's pixel check counts. **Rescaled subtitles against black bars**, for a track whose rescale put black bars beside the picture: Source 1's keyframes are decoded (ffmpeg, streamed) and the brightest value of every column and row kept, to see that the bars are black where the rescale put them; then the written track is drawn on a black picture of Source 1's size (our ffmpeg's `ass` filter, with the output's attached fonts) and the bars read for any subtitle pixel. New for it: a tool can be run in a given folder (`ProcessOptions::cwd`, `media::stream_tool`'s `folder`), a plan item keeps where a rescale put the picture and what OCR's pixel check counted, the job keeps the track each source was measured on and the order its frame matches were made in. The settings window's Merge Behavior tab has the frame-by-frame setting live (98 of the Python app's 141 settings). **Same as Python**: the rules on 619 written cases (171 for these seven checks; `tests/reference/gen_audit.py`, which now also stands in for a tool that writes files or streams bytes, and holds little AC-3, AAC, Opus and PCM files made with the app's ffmpeg); and on 24 whole merges with Python's real audit, every line under all 28 headings, the closing count and all 73 findings; two of the merges have the frame-by-frame check on (ten cut tracks, about 60,000 frames, and four tracks with the end trimmed). 5 of 5 deliberate breaks were caught by a test. Run for this part: its own tests and those of what it touched (10 test files), not the whole suite. **Left of J8**: the stepping correction check and the corrected-track parts of the codec and drift checks, with stepping correction. Not checked by a test: a real job where a check's tool fails or Stop is pressed during the audit; the black-bar check's drawing in a real job with bars that are confirmed (the one made job with a rescale has picture where the bars were put, which ends the check before the drawing; the rules' test has the drawing with a stand-in for ffmpeg); a frame match with low confidence, a correction or a second backend in a real job |
| The job, part J9, first part. The debug folder, the log archive, the rest of a job's result (`src/audit/debug_output`, `src/base/zip`, `src/engine/analyze.cpp`) | **A job's debug folder**, as the Python window gives every job one (`reporting/debug_paths.py`): `<the job's folder>/debug/`, made only where a debug setting is on, with `ocr_debug/` (the OCR debug folders, which went to the app's logs folder until now; a batch's jobs each get a folder of their own under it), `frame_audit/` (the frame audit's report of every moved text track: new setting `video_verified.frame_audit`), `sliding_verify/` (the frame matcher's report, `video_verified.debug_report`, now also written in a job) and `bitmap_timing/` (the per-event report of every image track the app moved: new setting `subtitle.bitmap_timing_debug_report`, the report new in `src/audit`). A finished job says where its debug folder is. **The log archive** (the Python window's "Archive logs to a zip file on batch completion", ticked in the maintainer's app): when a batch of more than one job has been merged, its folder's `.log` files are put into `<the folder's name>.zip` there, deflated, and the single files removed; setting `log.archive_logs`, on by default, in the settings window's Logging tab (the Python app has it as a checkbox on its main window); a job added alone and an analysis leave their logs. For it `src/base/zip` (a zip written from files, deflate through zlib; zlib may now be included by `src/base` as well as `src/ocr`), message 514, the event `logs_archived`. **The rest of a job's result on the main window**: the final audit's verdict is said for a clean job too ("Final audit: passed, no issues"), the tracks made FLAC are listed, the debug folder is named, and a job whose log went into the batch's zip says so. 100 of the Python app's 141 settings are live. **Same as Python**: both job references now start the Python job with its debug folder as its worker does (`DebugOutputManager`), and hold what it leaves there: 61 jobs stopped after the chapters step and 26 whole merges; the two merges with debug settings on leave the same files (the three image track reports and two frame audit reports character for character, the date apart; the matcher's report and an OCR debug folder's 42 files by name). The zip is read back with Python's zipfile (names, contents, deflated, checksums). 5 of 5 deliberate breaks were caught by a test. Run for this part: its own tests and those of what it touched (7 test files), not the whole suite. Found on the way: the merge reference took an output apart in a folder that could still hold an earlier run's files (`job_media.output_facts` now empties it first). Not checked by a test: a batch with OCR debug folders (one folder per job); a zip of more than 4 GiB or one that cannot be written; the window's line for an archived log. **Left of J9**, for the maintainer's word (below): the audit trail file, and the settings rows that are still greyed |
| The OCR dictionary editor, part D1. Its rules and its command (`src/ocr/dict_edit`, `src/engine/dictionaries.cpp`) | Everything the Python app's "OCR Dictionary Editor" does to the OCR folder's files, and everything five of its six tabs show, as rules of the OCR module, with no window yet. **The files changed**: a replacement rule added (not when its pattern and type are there), changed, deleted, the rules brought in from a text file (`pattern|replacement|type|confidence_gated`, with the lines that are no rule named) and written to one, all rules taken away; a word added to the user dictionary or the names (not an empty one, not one the list has in any case), words deleted, brought in from a file, written to one, the list cleared; which kinds of Subtitle Edit's files are used; a word list's three ticks, its place in the order, the settings put back. Every save of the rule file and of a word list keeps the file as it was beside it (`.bak`) and puts the new one in place whole. **What the tabs show** (`dict_view`): the rules table (the user's rules, Subtitle Edit's read-only ones, or both, with the count line and what picking a row puts into the form), the two word lists (whole, and under a filter text with "Showing 3 of 12 words"), Subtitle Edit's files by kind with "Enabled"/"Disabled", the word lists in the order they are asked with their word counts. **A step** (`apply_dict_step`) is one thing done in the window (a JSON object: `add_rule`, `update_rule`, `delete_rule`, `import_rules`, `export_rules`, `reset_rules`, `add_word`, `delete_words`, `import_words`, `export_words`, `clear_words`, `se_type`, `list_flag`, `move_list`, `reset_lists`); its answer is the message boxes the Python window shows for it ("Rule for pattern 'x' already exists", "Imported 10 rules, skipped 3 duplicates." with the first ten wrong lines, ...). A step that is no step, lacks what it needs or names a row that is not there is refused (message 863) and changes nothing. **The command**: `vsg ocr-dict` shows the OCR folder of the settings in effect; `vsg --steps <file> ocr-dict` does the file's steps first (to the first that is refused) and says what each answered (event `ocr_dictionaries`). The window (part D3) will send one step a click and draw what comes back. Nothing is held between two calls: every call reads the files as they are. | `tests/test_ocr_dict_edit.py` (56 tests): `tests/reference/gen_ocr_dict_edit.py` opens the Python app's own window off screen on 30 made OCR folders and does 154 steps on it the way a user does (texts typed into its boxes, rows picked, its buttons' own functions called, its questions answered Yes); after the opening and after every step the folder's new, different and deleted files, the file an export wrote, the message boxes, and what a window opened anew shows are recorded (`tests/data/ocr_dict_edit.json`). `vsg-unit ocr-dict-edit` does the same steps through the native rules: **every file byte for byte, every message, every tab's rows and count lines are the Python window's**, on all 30 folders (empty, usual, a rule file and a word list that cannot be read, own settings files with two lists of one name and of one order, no Subtitle Edit folder, files with a byte order mark, with other line ends). 16 steps that cannot be done are refused with 863 and leave the folder as it was; five tests run `vsg ocr-dict` itself (a new folder, steps and what each answered, a refused step, a steps file that is none, the text form). Tried on a copy of the maintainer's own OCR folder: 3 rules of his, 4,318 of Subtitle Edit's, 8 word lists with 223,554 words. Deliberate breaks, each caught: the backup after several saves holding the last text; a rule counted as there by its pattern alone; a word list written in the order of the words themselves; a moved list's order given to the row itself instead of the first list of its name; a Subtitle Edit box that already stands so writing the settings file. |
| The OCR dictionary editor, part D2, first half. The romaji list made from JMdict, without the download (`src/ocr/romaji`, `src/base/xml`: `XmlStream`, `src/base/zip`: `read_gzip`) | The Romaji tab's rules. **Kana into Latin letters** (`kana_to_romaji`): the Python table of 266 kana (taken out of the Python module by the reference script, `src/ocr/romaji_tables.inc`), two kana that are read as one before a single one, a small tsu doubling the first letter of what follows, a long vowel mark repeating the vowel before it, anything else left as it is. **The JMdict file read** (`read_jmdict`): the dictionary is one XML document of about 60 MB inside a gzip file, so it is unpacked and read piece by piece (`read_gzip`, `XmlStream`: every `<entry>` handed over as it ends and then let go, as Python's `iterparse` loop does); of every entry every `<r_ele>` and of that its first `<reb>` is a reading, and a reading is a word for the list when it is letters alone and three characters or more, in lower case. **The list written** (`save_romaji_list`): three comment lines, the words in order, with the 118 words the Python code adds to every list (particles, name endings, words often heard in anime); put in the old list's place whole. **What the tab shows** (`romaji_status`, now part of `dict_view`): "Ready", "Empty (needs rebuild)" or "Not built yet" with the build button's text for each, the word count, whether the JMdict file is in the folder, and what the Romaji word list is used for ("Validates, Protects, No Fix Accept"). **The command**: `vsg romaji` says that; `vsg romaji build` makes the list from the folder's `JMdict_e.gz`, with a line for each thing it does ("Parsing... 10000 entries") and the Python code's last word ("Built romaji dictionary with 203734 words", or "Error: mismatched tag: line 4, column 23"); a build that fails leaves the old list as it was (message 865). **Not built: fetching the JMdict file.** Where it is not in the folder the build is refused and says so (message 864); "Rebuild" (which deletes the file and fetches it again) waits for the same. The maintainer chose libcurl built into `libs/` for the app's downloads (2026-12-04); that is the second half. | `tests/test_romaji.py` (41 tests) against `tests/reference/gen_romaji.py`: 4,180 texts through `KanaToRomaji.convert` and the reader's test of a word (every kana of the table alone, after a small tsu, before a long vowel mark, 3,000 mixed ones with Latin letters, kanji and marks between), all the same; 18 OCR folders through `RomajiDictionary.build_dictionary` (a made JMdict with entities, readings in odd places, nested entries, namespaces, CDATA; Windows line ends; no entries; 20,500 and exactly 10,000 entries for the progress lines; not well-formed in three ways; no gzip file, one cut short, one with a wrong checksum, text that is not UTF-8; two gzip members; a byte order mark): the answer, the progress, the words read and the list file byte for byte are Python's, an XML fault in the same words; 15 folders as the Python window's Romaji tab itself shows them, built off screen. **On the real dictionary**: a copy of the JMdict file of the maintainer's installed app (10.3 MB, over 210,000 entries) gives the same list from the native build as from the Python code, byte for byte (203,734 words; 15 s in the debug build). His installed list has 94 words more: one- and two-letter ones ("a", "do", "in", "so", "we", ...) from before the Python code left words shorter than three letters out; a rebuild drops them. Deliberate breaks, each caught: a long vowel mark not repeating a u; a single kana tried before two read as one; two-letter words let in; only the readings directly under an entry taken; the list's words counted as written instead of in lower case. |
| The OCR dictionary editor, part D2, second half. The app's downloads, and the JMdict file fetched (`libs/curl`, `libs/openssl`, `src/net/fetch`, `src/engine/fetch.cpp`, `src/engine/dictionaries.cpp`) | **A new module, `src/net`**: a file fetched from an http or https address with libcurl 8.23.0 on OpenSSL 3.5.10, both built from `libs/` (the maintainer's choices, 2026-12-04; `libs/README.md`). The file is written beside its place and put there only when all of it has arrived, so a fetch that fails or is stopped leaves what was there and no half file; an HTTP error is a failure; a server may send the request on (ten times at most) but never from https to http; an https server must show a certificate the machine's list of certificate authorities vouches for, for the name asked (the list: the file `SSL_CERT_FILE` names, else the usual place of Debian, Fedora, openSUSE or Alpine; without one nothing is fetched over https); a fetch is given up when for a minute almost nothing arrives; the request says "Video-Sync-GUI" and nothing else of the user or the machine. **Built in so that it cannot meet the machine's own copies**: the module's code, libcurl and OpenSSL are one object whose only open names are `vsg::net`'s (`mk/modules.mk`), since the window's Qt may load the system's OpenSSL. **The command** `vsg fetch <address> <file>`: progress, then the size and SHA-256 (event `fetched`; messages 870 to 872). **The romaji list**: `vsg romaji build` now fetches `JMdict_e.gz` first when it is not in the OCR folder, from the JMdict project's two servers in turn (the https one first), and `vsg romaji rebuild` fetches it anew; addresses given on the command line are used instead. A fetch that fails ("Failed to download JMdict", message 864), is stopped, or brings a file the list cannot be made of, leaves the folder's list and JMdict file exactly as they were. With this the Romaji tab's rules are whole. | `tests/test_fetch.py` (24 tests), every fetch from a server the test itself starts on this machine (`tests/web_server.py`): a file whole with its size and checksum, a large one, one whose size is not said, an empty one; requests sent on; 404, 500, 403, an endless round of redirects, a body cut short, a redirect to ftp: each a failure that leaves the old file and no half file; a server that is not there, a name that does not exist; addresses that are neither http nor https refused; **https** with a test certificate: accepted when the list given holds it, refused when only the machine's own list or another certificate is given, when the certificate is for another name, when the list cannot be read, and when the server sends the request on to http; what the request's headers hold; and that neither program has a libcurl or OpenSSL name open to other code. `tests/test_romaji.py` (48 tests, 8 of them on the fetch): the file fetched when missing and not when there, the next address tried, no server, a fetched file that is no gzip file not kept, rebuild with a new file, a rebuild that fails two ways leaving the folder as it was. No test fetches from outside. Deliberate breaks, each caught: the certificate not checked; its name not held against the name asked; an HTTP error's page kept as the file; https sent on to http; a failed rebuild not putting the old JMdict file back. **From the real server** (once, with the maintainer's word, 2026-12-04): `vsg romaji build` in an empty folder fetched `https://www.edrdg.org/pub/Nihongo/JMdict_e.gz` over HTTPS (10,632,218 bytes, that day's edition) and built a list of 207,987 words; the Python code makes the same list of that file, byte for byte. |
| The OCR dictionary editor, part D3. The window (`src/gui/OcrDictionaryDialog`, `src/engine/dictionaries.h`) | The settings window's "Edit Dictionaries..." button opens the "OCR Dictionary Editor", laid out as the Python app's: six tabs (Replacements with its table, form and buttons; User Dictionary and Names with filter, list, add line and buttons; Subtitle Edit with the folder, the six kinds and the files table; Romaji with its status, Build and Rebuild and a progress line; Word Lists with the ticks, Move Up and Move Down), a help line under the tabs for the one in front, Close. **It holds no rule**: what every tab shows is the engine's answer (`EventOcrDictionaries`), every button sends one step of part D1 and shows the message boxes that step answers with, and a text typed into a word list's filter is asked of the engine on the spot (`dicts::words_view`, a plain call: one small file read). The Romaji tab's Build and Rebuild are `Engine::romaji`; while one runs the tab shows what it is doing and how far the download is, and the window stays usable. With this the dictionary editor is whole. | `tests/test_gui_dictionaries.py` (43 tests), through `vsg-gui --test-script`: **each of the 30 cases the reference ran on the Python window (154 steps) is done again on this window** the way a user does it, and at the end the folder's files are the Python window's byte for byte (backups included), the message boxes are the same ones in the same order, and the tabs show what a Python window opened on that folder shows. Then the window's own: how it opens; the help line of every tab; a picked row filling the form and turning Update and Delete on (off for Subtitle Edit's rows); the form cleared after a rule is added and kept after a refusal; a word list filtered as it is typed; words added under a filter and the picked ones deleted; a kind of Subtitle Edit's files turned off; a tick of a word list; a moved list staying picked; the romaji list built from the window with the JMdict file from a server the test starts (the progress line, the message, the status, the word count in the Word Lists tab), a build that cannot fetch, a rebuild; the settings window staying open behind. Pictures of the tabs on a copy of the maintainer's OCR folder were sent to him. Deliberate breaks, each caught: Update sent without the filter the row is shown under; the form cleared after a refusal too; a tick sent for the row below; a word list not filtered as typed; the editor not told that a build has ended. |
| The model downloader, part M1. The list of models, what is installed, the fetch (`src/net/models`, `src/net/fetch`: resume, `src/engine/models.cpp`) | **The app's own list of the models it uses and does not carry** (`net::builtin_models`): `ocr` (PaddleOCR-VL 1.5: `model.safetensors` and `tokenizer.json`, from the model's page on Hugging Face at one fixed revision), `frame-match` (SSCD disc_mixup, from Meta's file server), `separation` (HTDemucs: the weights from Meta's file server, and the Demucs project's one-line list file, which the app writes itself), each file with its address, size and SHA-256 and the app folder it goes into; with them the romaji list (`romaji`), which is made, not fetched whole. Only what the native code runs is listed. **A file is the right one by its size and SHA-256 and by nothing else**, whatever server sent it. **The command**: `vsg models` says what of each is on the machine (by the files' sizes); `vsg models verify` hashes every file; `vsg models fetch [<model> ...]` fetches what is missing into the app's model folders (of the models named, or of all, the romaji list built at the end), holds every fetched file against the list and does not keep one that is not the file named (message 874), and goes on with the other models when one fails. **A large file's fetch can be gone on with**: what arrived is kept as `<file>.part` when a fetch fails or is stopped, the next fetch asks the server for the rest alone, and a server that cannot send the rest is asked for the whole file once. `--model-list <file>` puts a list of one's own in the app's place (a mirror on the local network; the tests' server). Events `models`; messages 873 to 875. | `tests/test_models.py` (24 tests), every fetch of made files from a server the test starts on this machine, by a list of the test's own: a new set-up; everything fetched, verified and not asked for again; only the models named; a model the list does not have; a file of the right size and other bytes, and one of another size, not kept while the rest is fetched, then put right; a fetch cut off after 400,000 bytes gone on with (the server is asked for `bytes=400000-` and nothing else); a server that ignores such a request asked for the whole file; a part that is already the whole file; a part of some other file ending as a wrong file that is not kept; `verify` finding a damaged file and a fetch replacing one of another size; no server at all; ten model lists that are none refused (a file name with a path in it among them); the app's own list held to its form (https addresses, the fixed revision, the sizes). **The app's own list against real files**: `vsg models verify`, pointed at the folders the Python app's set-up filled on the maintainer's machine, finds all five files verified (2 GB hashed in 6 s); Hugging Face publishes the same two SHA-256 sums for its files, and the two file servers state the same sizes. **From the real servers** (with the maintainer's word, 2026-12-04; into a scratch folder): `vsg models fetch separation` brought `955717e8-8726e21a.th` (84,141,911 bytes) from Meta's file server over HTTPS and wrote the list file; `vsg models fetch frame-match` was killed half a second in, leaving 18,235,392 bytes as the part file, and the next fetch asked the server for the rest alone and ended with the whole file ("18235392 of them were there from an earlier fetch"). Both verify, and both are byte for byte the files the Python app's set-up fetched. The OCR model (1.8 GB) was not fetched: the installed copy has the SHA-256 Hugging Face publishes. Deliberate breaks, each caught: a fetched file kept whatever its SHA-256; a stopped fetch throwing away what arrived; a server that cannot send the rest not asked for the whole; a file of the right size taken for verified unhashed; a file that is there fetched again. |
| The model downloader, part M2. The window, and test runs held to this machine (`src/gui/ModelsDialog`, `src/net/fetch`: `VSG_FETCH_ONLY_LOCAL`) | **The "Models" window**, opened by the settings window's "Manage Models..." button and by Tools > Models…: a row for each model and for the romaji list (Model, Status, Size, Used for, Folder; a row's tip lists its files and their states), Download Selected, Download All Missing, Verify Files, Stop, Refresh. It holds no rule: the rows are `Engine::models`' answer, the buttons ask for a fetch or a check; while one runs the window says what is being fetched and how far it is, and at the end how it went (a message box with the errors when something failed). Stop keeps what arrived, and the next download goes on from there. **Not the Python window**: that one browses the audio-separator package's list of models, of which this app runs one kind. **A test run is held to this machine by the fetch itself**: with the environment variable `VSG_FETCH_ONLY_LOCAL` set, `net::fetch_file` refuses any address whose host is not 127.0.0.1, localhost or [::1] before anything is sent (message 871); `tests/conftest.py` sets it for every program a test starts. **Why**: while this part was written, a window test whose made model list named no address for the romaji list's dictionary made the app fall back to the JMdict project's server and fetch the real file (10.6 MB, once), which no test may do and the maintainer had not been asked for. Two things were wrong and are put right: a model list of one's own now never falls back to the app's addresses (no address for the dictionary: no romaji list, and a line that says so), and no test can reach outside whatever it asks for. | `tests/test_gui_models.py` (7 tests): the window shows what `vsg models` lists, cell for cell and tip for tip; the settings window's button opens it too; the picked models are fetched and stay picked; a file that is not the one named is said in a message while the other model is installed; the files checked from the window, sound and damaged; **a download stopped part-way** (a server that sends slowly, the window told to stop at a quarter) keeps what arrived, says so without a message box, and the next download asks the server for the rest alone; Download All Missing. `tests/test_fetch.py`: six addresses outside this machine refused in a test run (a host that only starts with 127.0.0.1, one with a user name before it, the JMdict server itself among them). `tests/test_models.py`: a list without a dictionary address builds no romaji list. Pictures of the window on the maintainer's installed models and on a fresh set-up were sent to him. Deliberate breaks, each caught (and none able to fetch from outside): Download Selected asking for every model; Stop not reaching the engine; a stopped download said to have failed; an address with a user name passing for this machine's; a list of one's own falling back to the JMdict servers. |
| Font attachments: their own names, each file once, and the audit's word on one font in two files (`src/mux/attachments`, `src/engine/merge.cpp`: `attachments_step`, `src/audit/track_checks.cpp`) | The app's own rules for which font files a job attaches and under which names, by the maintainer's word of 2026-12-04 (the Python job attaches every file as it was taken out, under its work-folder name, and the same font twice when two places have it): **1.** a font is attached under the name it had where it came from (`Test Sans.ttf`, not `Source 1_att_1_Test Sans.ttf`); **2.** a file that is byte for byte one already taken (the same SHA-256) is left out, whatever it is called and wherever it came from (another source, the style editor's replacement fonts); **3.** two files of one name that differ are both kept, the later one with where it came from in its name (`Test Sans (Source 2).ttf`), names held apart without regard to case; **4.** two files that differ and say they are the same font (the same family and style in the font's own names) are both kept too, said in the log (message 516), and **the final audit's Attachments check reports the pair** (a finding of the job and a note on it), so that a real case is seen: which of two such files is the better one is not decided yet. The files are put under their names in a folder of the job's work folder (`attachments/`), from where mkvmerge attaches them. How fonts are taken out of a source is unchanged. | `tests/test_attachments.py` (11 cases on plain data, through `vsg-unit attachment-plan`): own names; the same file under one name and under another; one name for files that differ, three times over and in another case; names without an ending; one font in two files, under two names and under one; three files of one font (every pair); a collection that shares a font with a single file; unreadable files. `tests/test_merge.py`: a whole job on a source made with a font, the same file again under another name, another font under the first one's name and the first font in a file one byte longer: three fonts in the output under the right names and of the right sizes, the two log lines, the warning, the audit's finding and the job's note. The 26 reference merges still match the Python job once its work-folder names are read as the fonts' own (`with_own_font_names`), and one of them shows the fault: there the Python job attaches a font of Source 1 a second time because the style editor named the same file as a replacement, and the native job attaches it once. Deliberate breaks, each caught: a file taken for one already attached by its name; a second file of a name given no source; the pair not handed on; the audit not told; a font keeping its work-folder name. |
| The fonts library, part 1: its rules and commands (`src/subtitles/font_library`, `read_font_details` of `font_file`, `src/engine/font_library.cpp`) | Not a port: the Python app keeps the fonts folder as the user fills it. By the maintainer's word of 2026-12-05 the folder becomes a library: a folder for each family (the wider family where a font names one: Roboto Medium goes to `Roboto/`), each file named after its font's PostScript name, a font that is there in several versions with the version in its name (`Arial-BoldMT (v7.00).ttf`; the font's date where the version text names only a program; version and date where two share a version) and newest first (by the date inside the font, then the version, then the glyphs), and no file twice. Read of a font for it: its English names, version text, the date of its `head` table, its glyph count. `vsg fonts tidy [<folder>]` shows what a tidy would do, `--apply` does it (no file is written over; the files that are there twice go only with `--delete-duplicates`); `vsg --library <folder> fonts add <files or folders>` copies in what the library has not (another version beside the one there, which then gets its version into its name; the same bytes, or the same version in other bytes, left out). Messages 880, 881. What is left (a job adding what it takes out, the settings button, the window) is in `docs/later.md`. | `tests/test_font_library.py` (15 tests) on 59 made font files (`tests/reference/gen_font_library.py`): every font's details as fontTools reads them, the plan as the same rules written a second time in Python give it, the telling places stated outright, and on the folder itself that a tidy loses no file's bytes and writes over none. Outside the repo: the same comparison on the maintainer's 239 fonts and this machine's 2,558: every detail and every place the same. 5 of 5 deliberate breaks caught. |
| The fonts library, the rest: a job's fonts kept, the window, the lists (`src/engine/font_library.cpp`: `keep_job_fonts`; `src/gui/FontsDialog`; `font_choices` of `src/subtitles/editor.cpp`; `find_font_file`) | **A job keeps what it finds**: at the end of the extraction of the attachments step, every font taken out of the sources ticked for attachments goes through the library's add (setting `fonts.add_from_jobs`, on by default; "Keep Fonts Found by Jobs" in the settings window). One the folder has not is copied to its place, the same bytes or the same version in other bytes is left out, by the maintainer's word without a warning; the job's log names what was kept (`[Fonts] ...`) and says nothing when nothing was. It cannot fail a job and changes nothing of what is attached. The tests' jobs run with it off (their fonts folder is the repo's). **The Fonts window** (Tools menu, and the settings window's fonts button, the Python window's "Scan"): the folder by family with each font's style, version, date, glyphs and where it is now; Tidy Up (moves, removes nothing), Remove Duplicates (asks first), Add Fonts, Add Folder, Rescan. **Where one font is there in several versions**: the style editor's replacement list names each with its version, the newest first (`Arial Bold  [v7.00]`), and a font asked for by name alone (the OCR font) is its newest version, where the Python app takes the first file in path order. | `tests/test_merge.py` (a whole job on a source with four attached files: two kept, the same file again and the same version in other bytes not; said in the log; a second run adds and says nothing; off: nothing), `tests/test_gui_fonts.py` (5 tests through `--test-script`: the window shows the engine's answer, opens both ways, its buttons do to the folder what the commands do, the duplicates go only after a yes), `tests/test_font_library.py` (the list's names; the newest by name). 4 of 4 deliberate breaks caught (one only after its test was made to use fonts whose newest version is not the first in path order). |
| Fonts to look at and to pick: the settings window's "Default Font" and size row, the Fonts window's sample (`src/gui/SettingsDialog`, `src/gui/FontsDialog`, `src/gui/FontFaces`; `ocr::font_size_for`, `Engine::ocr_font_size`) | Three things the Python options window has and the native one lacked, by the maintainer's word of 2026-12-05. **"Default Font" is a list** of the fonts folder's fonts, each drawn in itself, "(none)" first, a font once by the name a style names it by (of a font in several versions the newest is used); a name that is set and in no file of the folder stays, marked so. Filled from `Engine::fonts` when the window opens and again after the Fonts window changed the folder. **"Font Size Ratio"** has the Python tip's examples and the grey line under it that follows the box (`480p: 28  |  720p: 42  |  1080p: 63`), worked out by the engine's own rule (`Engine::ocr_font_size`, the OCR's `font_size_for`), and the Python box's range, 3 to 10 % (it was 0.5 to 50). **The Fonts window** draws each font's name in the font, shows a sample line of the picked font with a text of one's own, and has "Use as OCR Font", which stores `ocr.font_name` and is shown in an open settings window at once. Qt draws these, not libass: they show what a font looks like, not how a subtitle line is laid out. | `tests/test_gui_fonts.py` (7 tests): the picked font's sample is in the picked file's font, the OCR font is stored by the name a style names it by, the settings list offers each font once and follows the Fonts window, the size line follows the box. `tests/test_gui_settings.py` still passes (one of its cases typed a font name into what is now a list; it types a program's name now). 3 deliberate breaks. |
| The settings window held against the Python window again (`src/gui/SettingsDialog`, `src/gui/SettingsLayout`) | Found by the maintainer on the font row, then checked for every row (2026-12-05): of 118 live rows, 59 had a tip under 60 % of the Python tip's length (the window showed the engine's short help, and the Python tip only on rows not built), three were another kind of control (a box to type into where Python has a list: Default Font, Separation Model; a number box for the hash's size), the grey lines that say what a group of rows is for were missing, and no row followed another. Put back: **every setting's help was written again as one full text** (what the option does, each choice, what to leave it at; from the Python window's tip and the engine's short help, with what differs in this app put right), and the window shows that one text; **Separation Model** and **Hash Size** are lists; the eight grey lines; and the Python window's rules for rows that are shown or greyed by other rows (the low-pass cutoff with its filter, the early-region rows with their delay mode, the methods of the comparison, the video-verified rows with the sync mode, the hash's size and the tolerance with the backends). The other windows were checked the same way (every tip, button, tick box and menu entry of the Python windows looked for in the native source): nothing missing but what is known (sync exclusions, the batch report). | `tests/test_gui_settings.py`: one test of the rows shown, hidden and greyed as other rows are set. By the maintainer's word no test of the tips' wording. Run: the settings, fonts and models window tests. |
| The OCR model's position table, and a merge's one method: two faults found on the first real jobs (2026-12-05) (`src/gpu/paddle_ocr.cpp`, `src/engine/engine.cpp`, `tests/reference/gen_ocr_model.py`) | **1. The OCR model read every box a little small.** The model reference had been made in a test environment with transformers 5.17.0, while the deployed Python app runs 5.12.1. The two do not compute the model alike: 5.17 stretches the vision encoder's 27 x 27 position table to the picture's grid with the corners aligned, the model's own code (shipped in its folder) and 5.12.1 with the cells' centres aligned (`F.interpolate`, bilinear, `align_corners=False`). The native worker had the 5.17 way. On a real Blu-ray track (Outlaw Star 1, an English songs track, 26 subtitles) every text was read the same, but each box came out 3 to 7 thousandths of the frame smaller about the frame's middle, and the pixel check called 25 of 26 subtitles "bleed" (the Python app: 26 clean); on a second track 15 "outside" and 11 bleed (the Python app: 9 clean, 17 bleed), which the final audit warned of. Put right: the table is stretched with `upsample_bilinear2d(..., align_corners=false)`. The reference was made again with the deployed app's own environment, and the script now refuses another transformers version. **2. A merge ran the methods comparison** (`analysis.multi_correlation_enabled`) and took its delay from the first method; the Python step turns the comparison off for a merge. Put right (commit fe095d838). | On the real picture the worker's stages (the projector's output, the first step's scores) are byte for byte the deployed Python app's, all 26 answers of the track are the Python app's, and the pixel check's counts of both tracks are the Python app's (26 clean; 9 clean and 17 bleed). `tests/test_gpu_ocr_model.py` and `tests/test_gpu_ocr_command.py` pass on the new reference (21 frames). The two environments were compared package by package: of what the app's code computes with, only transformers, tokenizers and opencv-python differ (the last by choice; it draws the debug pictures). |
| The black-bar check asks the renderer line by line (`media::SubtitleDrawer::frames_showing_in`, `src/audit/subtitle_file_checks.cpp`, `src/engine/audit_step.cpp`) | The app's own way, by the maintainer's word of 2026-12-05; the Python auditor has FFmpeg draw every frame of the episode on a black picture and reads the bars' pixels. Here libass (the one the app carries) is asked only when what is on screen changes: at a frame where a line starts or ends, and at every frame of a line that changes while shown (`\move`, `\t`, a fade, karaoke, an effect); of what it returns only the pieces that reach into a bar are looked at, and a piece counts where it would change a black picture's brightness by a step. The warning's text, its frames and its moments are as before. The audit is handed this as a third tool (`Tools::drawn_in`); where it is not set (the unit runner of the reference cases) the check still draws every frame with FFmpeg, so the Python reference cases hold as they are. **The rescale itself is unchanged**: signs that ran past the subtitle source's frame edge still land in the bars (a clip to the picture on such lines was talked over and left for later; `docs/later.md`). | Elf 17 (a 4:3 script of 3,044 lines, 2,423 of them signs of one frame each, put on a 16:9 Source 1): the same warning either way, 122 frames in the same 8 moments; 1 second against about 9 minutes (debug build), 1,637 questions against 42,624 frames. `tests/test_subtitle_bars.py`: a made script of drawn shapes (still, across an edge, moving in, growing in, fading in, black, see-through, overlapping in time), bars at the sides and above and below, against FFmpeg drawing every frame: the same frames. Also on Elf 17 the rescaled file is byte for byte the Python app's (3,233 lines), and on two Outlaw Star tracks line for line. |
| Two small things found on the first real batch (2026-12-05): the per-event report of a moved image track is named after its job; a job marks its progress at the subtitles, the chapters and the audit (`src/audit/debug_output.cpp`, `src/engine/analyze.cpp`, `tests/reference/fixed_here.py`) | **Fixed here: the report's name.** The Python job names a moved image track's per-event report after the source and the track alone (`Source_2_t5_bitmap_timing.txt`), so in a batch every job writes over the one before: of 26 jobs with four moved tracks each, four files were left, the last job's. It is named after its job now, as the frame audit's and the frame matcher's reports are (`10_Source2_t5_bitmap_timing.txt`); the reference runs the Python app with the same rule put in. **Progress**: the Python job has no mark for the subtitle step, the chapters or the final audit, so a front end that names the step showed "audio (45%)" through all of the subtitles' work; three marks were added (subtitles 50 %, chapters 58 %, final audit 90 %). | The two reference merges that write these reports (their log lines and their debug folders, with the new names) pass. On the real batch of 26 jobs every other result was the Python run's: all 26 logs' delays, windows, frame matches and scores, the 212 debug reports' content, and both finished files still on disk stream for stream. |
| A merged batch's debug folders are zipped (`Engine::archive_debug`, `src/engine/analyze.cpp`) | `DebugOutputManager.finalize_batch` and `_zip_debug_feature`: once a batch of more than one job has been merged, each debug folder a setting asks for (`ocr_debug`, `frame_audit`, `sliding_verify`, `bitmap_timing`, in that order) becomes `<kind>.zip` beside it, its files under their paths below the folder, and the folder is removed; a folder no job wrote into is removed without a zip and said; one that cannot be zipped stays. Before the logs' zip, as the Python window does them. A job added alone keeps its folders open. The Python manager's lines. Asked for by the maintainer 2026-12-05 (it had been set aside). | `tests/test_merge.py`: a batch of two with two debug settings on, a file laid into one folder beforehand: that folder zipped and gone, the other removed without a zip, the four lines. |
| The correlation summary's delay timeline (`delay_timeline` in `src/analysis/dense_summary.cpp`) | The app's own, asked for by the maintainer 2026-12-05: under "Delay distribution (top N)" the same whole-millisecond delays again as stretches in the order they come in the file (`0:10 - 1:00   -999ms (-998.554):   26 (  3.5%)`), each with its mean as measured beside the rounded delay. The distribution says how much of the file a delay has, the timeline where; the measured mean tells a real change of delay from one delay at a rounding edge. Nothing is regrouped: a stretch is a run of accepted windows, next to each other in time, with one rounded delay. At most 60 stretches are listed. The cluster analysis after it is as it was. | Outlaw Star 5 (two rows, -999 for the first 26 windows and -998 after: one delay 0.08 ms apart) and Zetman 1 (three stretches, the stepped file's parts). `tests/test_run_analysis.py`: on 100 and more summaries every accepted window is in one stretch, neighbours never share a delay, a delay's stretches add up to its row of the distribution. The comparisons with the Python app's lines leave the block out (`helpers.without_timeline`). |
| The lines that say how the delay was chosen (`src/analysis/delay_selection.cpp`: `[Delay Selection]`, `[Early Cluster]`, `[First Stable]`) | The app's own wording, asked for by the maintainer 2026-12-05; **the rule is untouched** (what is chosen, the raw delay to the last bit and the method's name are still held against the Python app). Every mode says what it looked at, what was there and what it took: the early region's size; for Early Cluster one line a group with its share of the early windows (two values 1 ms apart whose groups are the very same windows are one line, "one group"), the earliest marked "selected", and how many values were below the share needed; for First Stable the most common early delay and its share against the 60 % needed, with its neighbours when they were counted; then a `Result:` line with how many windows within 1 ms went into the average, what they are made of when more than one whole-millisecond delay is among them (`622 at -5063ms, 40 at -5064ms`: windows within 1 ms of the value anywhere in the file, no order asked of them), the average and what it rounds to. Most Common says its exact-value count and average, Average its window count. Each line is said once (the Python code runs the selection twice and so says its line twice; the stepped job's first-part delay did the same). The fallback warnings, the two "none found" lines and "Source N delay determined" are the Python app's still. | Outlaw Star 5 and Zetman 1 analysed for real. `tests/test_delay_selection.py`: delays, raw values, methods and the other lines equal Python's on every case; the app's own lines are set aside on both sides (`helpers.is_own_line`, also in the job and analysis comparisons), come once, and a group's make-up adds up to the group. |
| A job's debug folders are made when something is written into them | The app's own, asked for by the maintainer 2026-12-06. The Python manager (`reporting/debug_manager.py`) makes every folder a debug setting names at the job's start, used or not: a batch with "OCR debug output" on and no OCR got an `ocr_debug` folder with an empty folder per job. Here the step that writes makes the folder (the OCR debug writer, the frame audit's report, the matcher's report, the moved image track's report), so a job that writes nothing leaves none, and its `debug_folder` is then empty. The batch's zip step is as it was; its "has no files, skipping archive" line now shows only for a folder that is there and empty. | `tests/test_merge.py`: a single job with two debug settings on and nothing to report leaves no `debug` folder; the merges with debug output still give the Python job's files. |
| Where a stepped source's delay really changes: `vsg stepping seams` (`src/stepping/seam.h`) | The app's own, part 1 of the reworked stepping correction (2026-12-06; the job does not use it yet). On DanMachi 1 the Python rule (the longest silence within 5 s of the time the analysis reports) put the second cut 12.8 s late: the analysis' 20 s windows report a change up to about half a window late. Here the stretch from 25 s before that time to 8 s after it is gone through millisecond by millisecond: the 10 ms round each are held against Source 1's at the delay before and at the delay after (alike from 0.9, and 0.15 less alike at the other); quiet audio (under -70 dB) says nothing. The seam is what lies between the last millisecond sure of "before" and the first sure of "after"; the looks overlap, nothing is pieced together. Still to come: the pictures' confirmation on a block of frames centred there, the edit placed where every corrected track is quiet, a check that can fail. | DanMachi 1: both seams are the silences the place-finding itself measures (116.942 - 117.517 s, 648.587 - 649.638 s), 12 s in the debug build. `tests/test_stepping_seams.py`: on made audio a change with sound across it is found to within a look's 10 ms, and a silence at the change is the seam. |
| The pictures at a seam: two videos lined up as sequences (`src/stepping/sequence.h`, in `vsg stepping seams`) | The app's own, part 2 of the reworked stepping correction (2026-12-06; the job does not use it yet). Where both videos can be matched frame for frame (the kinds the scene detection reads), the frames of both from 8 s before a seam to 8 s after it are made small grey pictures (64x36, each cell the mean of the samples it covers, read through media's frame reader). Each side's own offset is measured first, on its frames 1.5 s and more clear of the seam: the offset at which they are most alike, and it counts only when it is clearly the one (a side that stands still fits anywhere: then the pictures are said not to count, and nothing is claimed). The rows are then lined up from the one offset to the other as two texts are compared: a frame paired with a frame (never dearer than a limit, so a redrawn picture is not a missing one) or left without a partner. Told: the frames either has alone, as runs of one picture (2 white frames against 1), the frame of each at which the same sequence goes on, and whether the count is the audio's step. A first form with free ends found nothing at a seam that follows a still: the whole block could slide a frame for nothing. Tried as scripts on all 13 DanMachi episodes before it was built: 17 steps, each the audio's size. | DanMachi 1: both seams agree with the audio (Source 1's frame 2807 = the source's 2806; 15564 = 15562), 25 s with the audio scan. `tests/unit/test_sequence.cpp`: a flash held a frame longer is found and told as 2 frames against 1; a still side cannot count. |
| Where in a seam the edit goes: `vsg stepping place` (`src/stepping/place.h`) | The app's own, part 3 of the reworked stepping correction (2026-12-06; the job does not use it yet). The edit falls inside the seam, at a place where every audio track of the source is quiet (10 ms under -70 dB), the other languages' tracks too: until now the other tracks were looked at where a cut fell and what was found was said, the cut stayed. Silence is put in at the middle of the longest stretch quiet in all; audio is taken out where both ends of what goes lie in quiet, the place whose ends lie deepest. **A seam with no such place is not placed** (the maintainer's ruling, 2026-12-06: the correction is to fail for the source, so that there is a case to look at; each track's quietest level in the seam is said). The places are written as a cuts file, which `stepping verify`, `trial` and `edits` take as they take the old one's. | DanMachi 1: both edits placed against the file's 4 audio tracks (at 117.229 s and 649.162 s; at the second the stretch quiet in all begins 100 ms after the seam does), and `stepping verify` on the cuts: every window lines up on both sides of both. `tests/unit/test_place.cpp`: silence goes in the middle of what is quiet in both tracks; a seam another track sounds through is not placed; audio goes out between two quiet ends, and not out of a seam shorter than itself. |
| The job finds a stepped source's cuts by the seam (`analysis.stepping_seam_placement`, on by default; `src/engine/correction_step.cpp`) | The app's own, part 4 of the reworked stepping correction (2026-12-06). With the setting on, the correction step no longer looks for the longest silence near the time the analysis reports (and the scene cuts, the snap to a keyframe and the frame refinement that went with it), but: finds each seam in the measured track's audio; where both videos can be matched frame for frame (and `stepping_frame_refinement_enabled` is on) has their pictures count the step's frames; places each edit in the seam where every audio track of the source that goes into the output is quiet; and checks every cut against Source 1 as before. **Each of these now stops the correction for the source** (its audio keeps the first part's delay, and the job's result carries the note): a seam not found, pictures that count other frames than the audio's step, an edit with no place quiet in every corrected track, a cut that does not line up with Source 1. The edit list, the trial track and its check, and the audio step are as they were. With the setting off the step is the Python app's, line for line: the comparisons with the Python job run it so (`tests/test_job.py`'s `vsg`). **Not built:** a finer check of the corrected track than the cuts' six windows and the trial's windows; a job-level test of the seam's way on made files (it is tried on a real pair and its parts are tested alone). | DanMachi 1 as a job taking Source 2's English track, stopped after the audio step: both seams found, the pictures agree (1 frame each), both edits placed in the English track's silence (117.229 s, 649.162 s), every cut lines up, the trial passes 630 of 630 windows at 0 ms, the English track is corrected in 3 parts. The 31 stepped jobs of `tests/test_gpu_job_stepping.py` still equal Python's with the setting off. |
| The original kept beside a corrected track is made ready by the app (`src/engine/audio_step.cpp`, `keep_original`) | The app's own, with `analysis.stepping_seam_placement` on (2026-12-06, asked for by the maintainer). The Python job sends the kept original down the cut-in-its-codec way; a codec the app does not cut there (FLAC, which is otherwise always made anew) was left to mkvmerge's negative `--sync`, which drops whole frames: on DanMachi 2 the kept FLAC's first packet lay at +35 ms where -1021 ms was meant, and the final audit said so on every stepped job. The original now goes the way any track of the job goes: a lossless one through the finisher (its delay in its samples, to the sample, the end trimmed with the setting), another cut in its codec. With the setting off it is the Python job's way, as the comparisons run it. | DanMachi 1 merged whole: the kept original is a FLAC with its delay baked in, the audit finds its delay and its first packet at 0.0 ms and its end at the video's, and the two false notes of every edit ("Low boundary score (0.0)") are gone: one note left, the chapters my test's layout left out. |
| The final audit's read of the output round every seam leaves out the tracks that are no corrected track of the source (`src/audit/stepping_check.cpp`) | **Fixed here** (2026-12-06). The Python auditor reads every FLAC track of the output round every seam and calls a jump in sound an "audible sample discontinuity". Two kinds of track have no seam there: another source's (Source 1's own FLAC), and the original kept beside a corrected track, which has no edit and so has sound where the corrected one has the silence put in, whenever more silence goes in than the quiet lasts after the place. On DanMachi 8 and 9 (459 ms put in, 269 ms of quiet left) the audit flagged the kept original; the corrected track measured silent before, in and after the insert (-90 dB). Left out now: the output streams of the plan's audio items that are kept originals or another source's. A FLAC track the plan does not know stays read, as the Python auditor reads it. | The audit's 644 reference cases are still the Python auditor's. DanMachi 8's output read by hand: track 1 (corrected) -90 dB all round the edit, track 3 (kept original) -30 dB in the window the audit flagged. Not run again as a job. |
| A label set in the settings is written into the file (`src/engine/audio_step.cpp`) | The app's own, with `analysis.stepping_seam_placement` on (2026-12-06, the maintainer's word). `stepping_corrected_track_label` and `stepping_preserved_track_label` make the corrected track's and the kept original's names; the Python job writes a track's name only when the row's "apply track name" is ticked (its code says so on purpose), so for someone who does not name tracks the label was in the plan and the log and never in the file: on a batch of 13 stepped episodes both English tracks came out unnamed. A track whose label is set now has its name written whatever the row says; an empty label leaves things as they were. | DanMachi 1 merged whole with the kept original's label set: the file's third audio track is named "(Original Uncorrected)", the corrected one has no name, and the audit's name check passes. The 13 files of the batch were given the name in place with mkvpropedit. |
| Audio tracks have saved names of their own: `vsg audio-names`, the "Saved…" button on an audio track's settings (`src/jobs/track_names.h`, `audio_track_names.json` beside `track_names.json`) | The app's own (2026-12-07, asked for by the maintainer: names that tell one release's audio from another's, "English (Funimation)", "Japanese (Bandai Visual)", typed again for every job). The same rules and the same window as the subtitle tracks' list, kept as a second list so the two do not mix; the window that looks after the names (settings, Merge Behavior) has a box to go from one list to the other. The Python app offers saved names for subtitle tracks only. | `tests/test_gui_track_settings.py`: a name added from an audio track's settings and used, the file, the command, the two lists looked after in one window. |
| Every track of a merged output is held against what went in: `vsg checksum`, and the final audit's "Track Content" (`src/media/track_content.h`, `src/audit/content_check.cpp`, `mux.verify_track_content`, on by default) | The app's own (2026-12-06, asked for by the maintainer: the output is the archive copy, and Disc-Remuxer already proves a rip against its disc). A track's content is one checksum (MurmurHash3, 128 bits) that does not depend on the file: its bytes one after another; for H.264 and HEVC its NAL units with each parameter set counted once (mkvmerge puts them again in front of the first key picture; HEVC also the encoder's note of itself, which a Matroska file may keep in the track's configuration); for a script its lines without their place and times, and its styles. The first two forms are Disc-Remuxer's, so a value here is the value in its log. A track the job did not change is held against its source file (extraction, steps and merge at once); one it changed (a FLAC, a cut, edited subtitles, OCR) against the file the step wrote. Times are not content: a track only moved still equals its source. A codec outside the tried lists is read and said with a warning that is no finding. The comparisons with the Python job run with the setting off. | Round trips through mkvextract and mkvmerge on the maintainer's files: H.264 (4 Blu-rays: the first packet 70 bytes longer, one more PPS), HEVC (2), MPEG-2 (2 DVDs), AV1, AC-3, AAC, Opus, DTS, DTS-HD MA, FLAC, PCM, PGS, VobSub, ASS: all the same. The H.264 and PGS values of a Disc-Remuxer title equal the ones in its log. A finished job's shifted PGS and ASS tracks equal their sources. The 26 reference merges with the check on: no track differs; a changed byte in a file changes one track's value. A 5 GB file is read in under 7 s. |
| A signs track's filter is held against the styles the file has, not only those in use (`src/jobs/setup.cpp`, `check_layout`) | **Fixed here** (2026-12-06). The Python queue holds a generated track's filter styles against the styles a line that is no comment uses, and says "Filter styles not found in target file" of a style that is in the file with comment lines only. On a real job (a film's fan subtitles: the style "Romanji" on 1,058 comment lines and no other) that warning stood on a layout with nothing wrong in it; the job filtered rightly. A style the file defines now counts as found; one that is in the file nowhere is still said. | `tests/test_editor_rules.py` (282 cases, the Python queue's among them) unchanged; the film's layout checked with the new build: no issue. |
| Stepping correction, part S1: from the analysis to the edits in samples (new module `src/stepping`: `data_io`, `edl`, `edits`, `timeline`; `src/engine/stepping.cpp`; `vsg stepping zones`, `vsg stepping edits`, `vsg correlate --stepping-data`) | A stepped source's analysis kept as the Python app's file, byte for byte (`stepping_data/<source>_<track>.json`: every window's result, the groups of delays, the windows in no group), and read back; the stretches of Source 1's time in which the delay changes, one between every two neighbouring groups (`find_transition_zones`), with **noise recovery** (windows in no group that agree on a delay and lie at one of the source's chapter marks give one more stretch: the short last part of an episode); the source's chapter marks as ffprobe prints them; the group the edit list starts from and the edit list for places to cut (`build_segments`); the edit list made exact edits over the source's samples (`edl_to_edits`: the first delay always put in, a later growth over 10 ms as silence, any fall as a cut, a growth of 10 ms or less left out and reported); edits carried out on samples in memory (for the trial track of part S6); the two sums between Source 1's time and the source's. The log lines are the Python app's. Nothing of it is in the job yet (part S7): a stepped source of a job still gets one delay and the job says so. Not declared yet either: the settings (`stepping_noise_recovery_enabled` is on when the command is given a file's chapter marks). | `tests/test_stepping_plan.py` over `tests/data/stepping_plan.json` (795 cases from the Python functions, `tests/reference/gen_stepping_plan.py`): 26 made stepped runs diagnosed by each app and kept (file name and SHA-256 of the bytes; names with spaces and with letters outside ASCII), each read back and written again to the same bytes, each with ten choices of groups; 15 files read back or refused; 179 hand-made and seeded files with windows in no group and chapter marks (every edge of the recovery: exactly 5 ms from a group's mean, exactly 10 s from a mark, a jump of exactly 5 ms, groups of one size, the mean of 12 and of 37 values as numpy adds them); 33 ffprobe answers; 80 edit lists (delays on a half millisecond); 324 lists made edits at fifteen sample rates, 50 of them refused; 52 renderings; 86 time sums. **All identical**, logs included. The commands on made files (a FLAC with chapter marks read by our ffprobe), their refusals and usage. `tests/test_correlate.py`: a made stepped pair correlated on the GPU, its analysis kept, one stretch found in it, the edits `T4800-240000 S2400 T240000-`. And one check that owes nothing to Python: a made track whose first half is 100 ms late and whose second half 50 ms late, put right by the edits, is sample for sample the track it was made from, but for the 50 ms it does not have (silence there). Deliberate breaks, each caught: a window exactly 5 ms off not joining; a mark exactly 10 s away counting; a growth of exactly 10 ms put in; a piece's start rounded half up; letters outside ASCII written as they are. **On the real pair** (Zetman, 44 s): the kept analysis has 706 windows in three groups and three windows in no group; with the second file's chapter marks the recovery gives a **fourth part**: from 1411 s the delay is +2750.3 ms (a jump of +1507 ms), at the chapter mark at 1410.9 s. The second file's chapter marks lie at every change (603.3 s, 1321.1 s, 1410.9 s). |
| Stepping correction, part S2: the place to cut, by the audio (`src/stepping/boundary`, `decode`; `vsg stepping cuts`) | For every stretch in which the delay changes, the place in the source's own audio where it is cut: the stretch and 5 s to either side looked through for **silence** (runs of 20 ms windows under -70 dB, 30 ms or longer; when there is none and the correction is under 200 ms, once more at -50 dB); the longest silence that takes the whole correction, else the longest (how far the correction is longer is kept and said); the cut at its start, or in the middle of the stretch when there is no silence; a **sudden loud moment** (a jump of 8 dB from one 10 ms window to the next) within 50 ms noted; the cut moved to the **nearest zero crossing** within 2 ms; when asked, to a **keyframe of Source 1's video** that keeps it inside the silence; and **every audio track of the source measured at the very place** (20 ms): a track above -45 dB there is reported with the quietest place the silence would have had, and the cut is not moved. With it the track's probe and decode (its own sample rate, one channel, 32-bit) and the labels of a file's audio tracks. The log lines are the Python app's. `vsg stepping cuts <data file> <source file> [<cuts file>]` does it on a file and writes the places for `stepping edits`. Not in it yet: the source's scene cuts and black frames (S3) and the speech detector (S4), whose places in the choice are marked; in the job nothing yet (S7). | `tests/test_stepping_cuts.py` over `tests/data/stepping_cuts.json` (561 cases from the Python functions, `tests/reference/gen_stepping_cuts.py`; the audio is made by whole-number sums on both sides, never read): 110 searches for silence, 52 for loud moments, 84 zero crossings, 22 packet lists with 11 times each, 8 track lists, 29 + 24 tool commands and answers, 52 measurements of other tracks, and **180 runs of the whole choice** (every line it can write: a silence that fits, one too short, none, the second search at -50 dB, a trim, a loud moment near, a crossing some samples off, a keyframe taken and turned down, another track loud at the cut). **All identical**, every level to the bit, logs included. The command on files made with our ffmpeg. The check that owes nothing to Python: a made source with 50 ms taken out inside a silence; the command finds the place, `edits` makes `T800-80959 S400 T80959-` of it, and the result is **sample for sample** the track the source was made from; the same with the cut moved to a keyframe. Deliberate breaks, each caught: a window exactly at the threshold counting as silence; the later of two crossings as near; a correction of exactly 200 ms searched again at -50 dB; the last of two silences of one length (not caught at first: the two made silences did not come out the same length to the last digit; the case was made so that they do); full scale taken one step less. **On the real pair** (Zetman's second file, 15 s: the Japanese track decoded, 68,216,320 samples at 48 kHz, four audio tracks looked at): every one of the three changes has real silence, long enough for its correction: 602.346 s to 604.266 s (1,920 ms at -90 dB) for +1,505.7 ms, 1,320.160 s to 1,321.240 s (1,080 ms at -84 dB) for +83.4 ms, 1,410.037 s to 1,411.697 s (1,660 ms at -94 dB) for +1,507.0 ms; each cut moved a few samples to a zero crossing; no other track is above -45 dB at any of them; at the first a sudden loud moment lies within 50 ms (a 40 ms dip just before the silence). The silences sit at the file's chapter marks (603.3 s, 1,321.1 s, 1,410.9 s). The edits at 48 kHz: `T16598-28912601 S72272 T28912601-63367688 S4004 T63367688-67681768 S72338 T67681768-`. Whether these places are the right ones against Source 1 is what part S6 checks (each cut against Source 1, and the trial track). |
| Stepping correction, part S3: scene cuts and black frames of the source's video (`src/stepping/scene`, the video half of `boundary`; `media::FrameReader::read_first_plane`) | Which video is looked at (progressive H.264, H.265, AV1, VP9; MPEG-1/2 and interlaced video are passed over, as is a source without video); each frame's brightness plane read **from ffms2 directly** (the plane VapourSynth's plugin hands numpy), counted into 256 bins; a frame whose counts differ from the frame before by more than 15 % of both is a **scene cut** ("BLACK" when its mean brightness is under 20), frames under 20 in a row a **black zone**; a frame's time is its number over the clip's frame rate. In the choice of the place: the first scene cut that lies in a silence or within half a second of one **meets** it, from the cut (or the silence's start) to the silence's end, or to the end of the black the cut belongs to; when that place is inside the silence chosen, **the cut is put there** instead of at the silence's start. `vsg stepping cuts` now looks at the source file's own video (its frame index kept in the work folder). The log lines are the Python app's. | `tests/test_stepping_scenes.py` over `tests/data/stepping_scenes.json` (163 cases, `tests/reference/gen_stepping_scenes.py`): 31 ffprobe answers; **12 small videos** made from recipes by our ffmpeg (lossless; 8 and 10 bit, 4:2:0 and 4:4:4, four frame rates, an odd size, fades, a picture of which exactly 15 % changes, brightness 19, 20 and 21), each looked through between 20 pairs of times by the Python code through VapourSynth and by the native code through ffms2: every cut's frame, difference and mean and every black zone **identical to the bit**; and 119 runs of the whole choice with a video (a cut inside the silence, at its edges, exactly and just over half a second before it, 40 and 50 ms past it, in and out of black, nine cuts, none). The command on a source with H.264 video (a 7 KB clip kept in `tests/data/stepping_video/`, made once with the machine's ffmpeg: ours has no H.264 encoder): the cut goes to the cut to black at 10.2 s, and the edits made from it give the track the source was made from, sample for sample; the same pictures as MPEG-4 are passed over. Deliberate breaks, each caught: a change of exactly 15 % taken for a cut; brightness 20 called black; a 10-bit sample of exactly 256 left out of the count; a cut exactly half a second before a silence not meeting it; black that ended before the cut not ending the stretch. **On the real pair** (Zetman's second file, 1080p AVC, 12 s with the index made): at the first change the picture is black from 602.685 s to 603.937 s, inside the silence (602.346 s to 604.266 s): the cut moves from the silence's start to **602.685 s**; at the third it is black from 1,410.784 s, inside the silence: the cut moves to **1,410.784 s**; at the second the picture is black for 4.1 s (1,317.149 s to 1,321.278 s) and no cut lies at the silence (1,320.160 s to 1,321.240 s): the cut stays at the silence's start. The fades into and out of black come out as a row of "cuts", one a frame. |
| Stepping correction, part S4: the speech detector (`src/gpu/vad`, `src/stepping/speech`, its place in `boundary`; the model in the models list) | At every cut each audio track of the source is asked whether anyone is speaking there. Two seconds of the track around the place are decoded by ffmpeg (one channel, 16 kHz: the Python code has ffmpeg do the resampling, so no resampler of ours is in it); the **Silero VAD model** (v6.2.1, a 2.2 MB TorchScript file) gives, for every 32 ms, how likely speech is; pieces at or over the threshold in a row are a stretch of speech; the track's level in 100 ms at the place is measured; and the track gets a word: TRUE SILENCE, SILENCE, QUIET, CROSSFADE or SPEECH. It is said in the log and kept for the audit; the cut is not moved. The model runs in the GPU worker, **on the CPU** as in the Python app (`vsg-gpu vad`, and `vad-session`, which keeps it loaded for one piece after another); the app never includes torch. The model is the fifth entry of the models list (`speech`, in `.config/models/silero_vad/`, fetched with `vsg models fetch speech` or from the Models window); without it the tracks are not asked and the command says so (message 756). | `tests/test_stepping_speech.py` over `tests/data/stepping_speech.json` (230 cases, `tests/reference/gen_stepping_speech.py`): 104 lists of the model's numbers made into stretches of speech; 66 runs of the track check with made audio and made numbers (every word, the levels around -100, -70 and -40 dB, a place in the file's first second, a file that ends inside the two seconds, a track that does not decode); 36 runs of the whole choice with the detector on: **all identical**, ffmpeg's arguments and the log lines included. **The real model**: its numbers for 24 pieces of made audio from `vsg-gpu vad` are the Python app's torch's to the bit (the test runs when the model file of the reference is on the machine). The command with the model in the app's folder, and without it. Deliberate breaks, each caught: a piece exactly at the threshold not counted as speech; a gap of exactly the least silence joining two stretches; a stretch that ends exactly at the place not counting (not caught at first: no made case had a stretch end exactly there; one was added); the level always taken from one second in; ffmpeg given 0.0 for a place in the first second. **On real speech**: three 20-second pieces of Zetman's Japanese track (1,874 numbers, 390 of them speech): every number identical to the bit between the Python app's torch (2.12.1) and the worker. **On the real pair** (26 s): at none of the three cuts is anyone speaking on any of the four audio tracks (SILENCE at -70 to -72 dB, QUIET at -68 to -69 dB, TRUE SILENCE), and the twelve lines are word for word what the Python function writes for the same file and places. |
| Stepping correction, part S5: frame refinement (`src/stepping/frame_refine`; `vsg stepping refine`) | A place to cut made exact by the two videos' pictures. Five seconds of the source's frames ending three seconds before the place, and five beginning three seconds after it, are each slid over Source 1's frames around where the audio's delay puts them (60 frames either way): the best mean likeness says how many frames the source is from Source 1 before the place, and after it. Both must be sure (0.85) and their difference the audio's jump within a frame. The frames between are then sorted: matching Source 1 at the "before" distance and not the other is before the seam, the other way round after it; the first "after" frame is the seam, and when its time lies in the place's silence the place becomes that time. Everything else leaves the audio's place and says why (eight ways). Only for two progressive videos of one frame rate, neither MPEG-1/2. The pictures are the frame matcher's (the native frame reader), their descriptors the worker's pHash (32 x 32 bits, batches of 32): each value is +1/32 or -1/32, so a likeness is an exact count of agreeing bits and comes out the same in any order of adding. `vsg stepping refine <cuts file> <Source 1's file> <source file> [<cuts file>]` does it for the places of a cuts file, which now carries what the refinement found. The Python app runs the pass in a process of its own to keep torch out of the window's process; here that is the GPU worker. | `tests/test_stepping_refine.py` over `tests/data/stepping_refine.json` (237 cases, `tests/reference/gen_stepping_refine.py`: the Python pass itself, with made clips in the videos' stead and a picture's descriptor made from its number): 25 pairs of videos at the gate, 42 windows slid, 69 tables of likenesses sorted (the limits 0.85 and 0.55 as 32-bit numbers hold them), and **101 runs of the whole pass**: a seam found with the audio's place early, late, at the silence's edges; jumps up, down, of one frame, of none; the audio a frame off and two; pictures 76 and 77 bits off (0.8516 and 0.8496); black at the seam; a poor copy after it; places too near the ends; and every gate. **All identical**, likenesses to the bit, the frames asked for and the log lines included. Native only: videos that do not open, a descriptor the worker does not give. `tests/test_gpu_stepping_refine.py`: the command on two videos made here (every frame its own grid of grey blocks, lossless), the second without frames 240 to 275: the pictures say 0 and +36 frames, likeness 1.0, and put the place at frame 240 from 0.3 s late; a silence the seam is not in, a jump the audio gets wrong, a place too near the start, two frame rates. Deliberate breaks, each caught: of places as good the last taken; a jump two frames from the audio's trusted; the seam at the silence's very end counted as outside it; a likeness exactly on the lower limit counted as under it; a delay half way between two frames rounded up (the last two not caught at first: 0.55 is a limit no 32-bit likeness sits on, and at 23.976 frames a second no made delay was exactly half way; cases with limits of 0.75 and 0.5 and with delays at 25 frames a second were added). **On the real pair** (Zetman, 61 s, both 1080p videos): the first cut is confirmed by the pictures (the source is -7 frames from Source 1 before it and +29 after: 36, the audio's jump; sure to 0.957 and 0.948) and moved from 602.685 s to **604.145 s** (frame 14,485: the first picture after the black, still inside the silence); the second and third keep the audio's place, because one of their two windows is not sure (0.500 after the second, 0.574 before the third). **The Python app's own pass** (VapourSynth, its pHash backend on the GPU) on the same files and places gives the same in every figure and every log line. |
| Stepping correction, part S6: the two checks against Source 1 (`src/stepping/verify`; `vsg stepping verify`, `vsg stepping trial`) | **Each cut**: a second of the source 5, 3 and 1 s before a cut must line up with Source 1's audio at the delay before it, and 1, 3 and 5 s after it at the delay after it (the best match within 50 ms, under 3 ms off and over 30 %); a window that does not, and matches over 10 %, is a failure of its side, said with its lag, and a cut with failures becomes a note for the job's report (grave from three windows on). It stops nothing. Not checked, and said: Source 1 without an audio stream or one that does not decode, a source whose audio is at another rate than the 48 kHz Source 1's is decoded at. **The trial track**: the source's audio with the edit list's edits made, one channel, written as a FLAC, and correlated against Source 1 as the analysis correlates (one method, from 5 % to 95 % of the file whatever the analysis' own range); the correction passes when enough windows match (`stepping_qa_min_accepted_pct` of them, ten at least), their median delay is within 20 ms of 0 and they scatter by 15 ms at most. The lines are the Python app's. The two settings are the command's two last arguments until the job declares them (S7). | `tests/test_stepping_verify.py` over `tests/data/stepping_verify.json` (223 cases, `tests/reference/gen_stepping_verify.py`): 62 windows matched one against another, 66 runs of the check on made stepped audio (delays right, 2, 3, 5 and 70 ms off, the cut early and late, near the file's ends, silence around it, other limits), 6 runs of the job's lines around it at 48 kHz, 20 trial tracks made (their samples by SHA-256, ffmpeg's arguments), 69 verdicts (every limit at and beside its edge). **All identical** in lags, lines and verdicts. A window's match is where the two go different ways (the Python code takes it through scipy's Fourier transform, the native code adds the products up): the made audio is whole numbers whose sums are exact, the reference holds the exact match worked out in whole numbers, the native figure is that one **to the bit**, and the Python figure is within a part in a thousand million of it. The commands on audio made here: a right cut lines up, a delay 8 ms off is said with its three windows; a right correction's trial track passes with every window at 0 ms, a wrong one is turned down (`tests/test_gpu_stepping_trial.py`, on the GPU). Deliberate breaks, each caught: a window exactly 3 ms off counted as lined up; a window that matches nothing counted as a failure; the lag at the far end of the reach looked at too; a trial track exactly 20 ms off failing; nine windows enough for a short file (not caught at first: in the made case the share asked for already needed ten; cases where only the least of ten decides were added). **On the real pair** (Zetman; 15 s and 7 s): every one of the three cuts lines up with Source 1 on both sides (17 of 18 windows at 100 % and no lag; the one left over lies in the silence and says nothing); and the trial track, checked with his own limits (60 %, 90 %): **636 of 636 windows at +0 ms, no scatter: passed**. So on this pair the commands, one after the other (correlate, zones, cuts, refine, verify, trial), make of a source in four parts a track that sits on Source 1 all the way through. |
| Stepping correction, part S7a: the job's analysis does what the Python job's does for a stepped source (`src/engine/analyze.cpp`, the pair correlation's `after_diagnosis`) | With stepping correction on, the source not separated and audio of it in the output, **the source's delay is its first part's** (`find_first_stable_segment_delay`, asked twice as the Python step asks it, with its lines) and not the delay most windows have; without its audio in the output the usual choice stands. **The source is noted for its correction** whether or not the switch is on (the correction looks at the switch): with the track its delays were measured on (`Source 2_1`), the groups of delays that passed the checks, and whether its subtitles alone are to be moved (none of its audio in the output, subtitles of it are); a source nothing is taken from is passed over and said. **What the analysis found is kept in the job's work folder** (`stepping_data/Source_2_<track>.json`, the Python app's file byte for byte) for the correction. The job's end event carries the notes (`stepping_noted`). The correction itself is not in the job yet (S7b on): a job that asks for it still says so (message 567). The setting `stepping_adjust_subtitles_no_audio` is read as on until S7b declares it. | `tests/test_gpu_job_stepping.py`: 8 jobs on made stepped sources (`tests/reference/stepping_job_media.py`: a programme later by one amount up to a silence and by another after it; two parts with the pictures stepped too, three parts with only the sound edited, no steps), run by the Python job up to the audio step (`tests/reference/gen_job_stepping.py`, which reuses `gen_job.py`'s run of a case): the lines, the plan, the delays, the files in the work folder byte for byte, and what was noted are the same. 5 deliberate breaks, all caught. `tests/test_job.py`, `tests/test_gpu_analyze.py`, `tests/test_correlate.py` as before |
| Stepping correction, parts S7b to S7e: the correction in the job (`src/engine/correction_step.cpp`, `audio_step.cpp`: the corrected route, `subtitle_step.cpp`, `stepping_sessions.h`) | **The correction step** runs at the start of the audio step, for every stepped source the analysis noted, in the Python coordinator's order over the parts S1 to S6: the kept analysis read, the stretches in which the delay changes (the source's own chapter marks give a small group back), the measured track decoded (taken out now when the output has none of it), the place to cut in each stretch (silence, scene cuts where the video is of a kind that is read, a keyframe of Source 1 when that is set, every audio track of the source looked at and asked for speech when the model is there), each place made exact by the two videos' pictures, each place checked against Source 1's audio, the edit list built, a trial track made with it and correlated against Source 1. A source that passes has its edit list handed to the audio step; one whose trial track is turned down keeps the one delay the analysis gave it, and the job's result says so. With none of the source's audio in the output the edit list is made for its subtitles alone. **The audio step's corrected route**: every audio track of a corrected source goes through the finisher once with the edit list's edits (the start's delay, a cut or silence at each place, the end trimmed when that is set), on the time line of Source 1's audio (its container delay and the global shift added); mkvmerge applies no delay to it; the original track is kept beside it, after the job's other tracks, cut in its own codec like any track, never the default track; both can be given a label after their names. A track whose encode fails keeps its original. **The subtitles**: a stepped source's text tracks are moved part by part by the edit list (a line across a place by its start, by the part most of it is in, or by its middle) and then not synced. **18 settings** declared, with the Python window's ranges; the settings window's Stepping Correction tab has no greyed row left (118 of the Python app's 141 settings are here, 4 are not built, 19 are left out: 7 more, see below). **The job's result**: a note for every source put right or moved, and for everything that wants a look (a place that does not line up, a cut longer than its silence, a correction not made); the plan event carries the edit lists and the notes (`stepping`). The lines "not built" are gone from the job; the final audit still names its stepping check as not built (S8). | `tests/test_gpu_job_stepping.py`: **28 jobs** on made stepped sources, each run by the Python job up to the attachments step (`tests/reference/gen_job_stepping.py`; the speech model is this machine's copy, handed to the Python app in place of its own look-up, which would fetch one): two and three parts, pictures stepped too or only the sound, positive-only and negative delays, Source 1's sound starting late, the pictures ending early, the measured track another one, each of the correction's switches, labels, the subtitles' three boundary modes and both of their switches, video-verified sync beside it, a source whose end is another recording (the trial track is turned down), sound where Source 1 is silent (a cut longer than its silence). **Same as Python** in every line, the plan, each audio track's outcome, the edit lists, the notes, and every file of the work folder byte for byte (the trial track, the corrected FLACs, the cut originals, the moved subtitle files). **Against ground truth**: on five jobs the corrected track is decoded and held against the made programme sample for sample; it is the programme, but for one sample (the zero-crossing snap, since fixed). 7 deliberate breaks, all caught. Not checked by a test: a job stopped during the correction; a source whose video scene detection reads (H.264 and the like: our ffmpeg has no encoder for one; the rules have the committed clip of S3); a failed encode of a corrected track in a job |
| Stepping correction, part S7f: a stepped job merged to its file, and the real pair as a whole job (`src/audit`: the corrected-track parts of the codec and drift checks) | **The merge**: a corrected track is merged as the FLAC it is, with no delay, in its row's place; the original kept beside it comes after the job's other audio tracks and is never the default track. **The final audit** knows a corrected track: the codec check expects a FLAC of it, and the drift check says of every stepped source whether it was corrected (each corrected track named), was not (its audio merged with the analysis delay), or has an edit list and no corrected track, a corrected track that is no FLAC, or no original kept. The audit's own stepping check ("Stepping Correction Quality") is S8: a job with a stepped source names it as not built. | `tests/test_gpu_merge_stepping.py`: **8 whole merges** of made stepped jobs against the Python app's own merge (`tests/reference/gen_merge_stepping.py`; `gen_merge.py`'s run of a case and `test_merge.py`'s comparison are now functions both use): the lines, mkvmerge's options, the result, the audit's findings but the unbuilt check's, and the output file taken apart again, every track's data byte for byte and the time of every block. `tests/test_audit.py`: 9 more written cases for the two audit parts (628 in all), the same as the Python auditors. **The real pair as a whole job**: Zetman episode 1 with the maintainer's own stepping settings and negative delays allowed (Source 1's pictures and audio; of the second file the English DTS-HD MA track and the PGS track; measured on its Japanese track, which the correction takes out for itself), 5 min 53 s in the debug build: four parts (-346, +1160, +1243, +2750 ms; the fourth given back at a chapter mark), each cut in a silence, two of them where a scene cut of the H.264 video meets it, every audio track of the file asked for speech at each, the first cut moved by the pictures to 604.145 s, every cut lined up with Source 1 on both sides, the trial track 636 of 636 windows at 0 ms; the English track corrected in one checked encode (345.8 ms cut at the start, silences of 1,505.7, 83.4 and 1,507.0 ms put in), its original kept and cut in its codec; merged, and the final audit found nothing (its stepping check is S8). **Checked on the output itself**: its corrected English track correlated against Source 1's audio (English against Japanese, 688 of 707 windows) is at one delay through the first three parts (+2.4, +2.1, +1.6 ms: the English track is about 2.4 ms off the Japanese one in its own file), where the kept original is at +8.6, +1,514.0 and +1,596.9 ms. **Open**: the last 13 s (the fourth part) give only two windows, at -44.6 ms: the English track's last jump measures about 1,461 ms where the Japanese track's is 1,507 ms. Too few windows to settle it; the edit list is the measured track's, put on every track of the source (item 207 e). Not checked by a test: nothing of the real pair is in the suite |
| Stepping correction: the maintainer's rulings of 2026-12-05 on what S7 found (`src/stepping/boundary.cpp`, `src/engine/audio_step.cpp`, `src/base/settings.cpp`) | **Two rules fixed against the Python app** ("Fixed here", below): a cut at a zero crossing is the second of the crossing's two samples, so a cut at a silence's first sample stays there; and a stepped track with "convert to FLAC" ticked is the corrected FLAC, and the job goes through. **The subtitles' move is off unless set on** (`stepping_adjust_subtitles`, `stepping_adjust_subtitles_no_audio`: both default to off here, on in the Python app): the move was never right there (item 206) and the maintainer keeps it off. **A made job with H.264 pictures**, so that scene detection runs in a job of the suite: two committed clips (`tests/data/stepping_video/job_film*.mkv`, 207 KB each, made once with the system's ffmpeg and libx264), the picture changing altogether inside the stepped file's silence. | The references that hold a fixed rule run the Python app with that rule put right in place (`tests/reference/fixed_here.py`; the Python app itself is untouched): the rule-level references of the place to cut, the scenes and the speech detector were made again (561, 163 and 230 cases), and the stepped jobs (30) and merges (10). **Ground truth**: on eight jobs the corrected track is now the made programme sample for sample, with no exception. 2 deliberate breaks, both caught |
| Stepping correction, part S8: the final audit's stepping check (`src/audit/stepping_check.cpp`) | The audit's last check that was not built. For every stepped source the job corrected, **each place it was cut at is looked over** by what the correction recorded: no silence found; a removal longer than four fifths of its silence; a silence shorter than 12 ms; speech at the place; a sudden loud moment or a correction over 3 s (said, not counted); what the two videos' pictures said (applied, fell back, skipped and why); sound on another audio track of the source at the very sample. Then **the corrected tracks of the output itself are read around every seam** (20 ms at either edge, each FLAC track, by ffmpeg): a step from one sample to the next over 0.01 in a window louder than -50 dB is a click, and a finding. What the check finds is also a note of the job's result, as in the Python job. A source that was flagged and not corrected, or whose subtitles alone were moved, is named as such. With it **the final audit runs all 28 checks**; a job no longer names a check as not built. | `tests/test_audit.py`: 16 written cases for the check (644 in all), the same as the Python auditor in every line and finding, the seam reads stood in for by written samples. `tests/test_gpu_merge_stepping.py`: the 10 whole stepped merges now compare the whole audit, the stepping check's lines and its 13 findings among them (read from the real outputs by the real ffmpeg), and the closing count. 4 deliberate breaks, all caught. Not checked by a test: a seam read that fails in a real job |

### Direction (maintainer, 2026-12-01)

Said after the OCR piece was finished; it changes the order of what comes
next, not what is built.

- **No full job is run yet.** A job needs many things that are set up in
  the GUI and are not there. Pieces go on being built and checked one at a
  time until they are.
- **Every piece runs from the command line on its own, at its place in the
  app, on real files.** A fix to OCR is tried with `vsg ocr` on a VobSub or
  PGS track; stepping must be the same: the audio analysed, the clusters
  shown and the edit list that would be made, without running a job. No
  harness outside the app is to be needed to try a fix or a feature (the
  Python app needed one for nearly everything).
- **The command line and the GUI are the same thing seen two ways**: what
  one can do, the other can, through the same engine calls. The GUI is
  wanted soon for that reason, so that both are connected and kept in step
  while the rest is built.
- **The main window, as thought of now** (modelled on Disc-Remuxer's): a
  file or folder dragged in becomes Source 1; the pop-up window is the
  Python app's (the other sources, the automatic matching). A single file
  is added to the main window's list as a disc scan is there; a folder is
  a batch. The main window does what the Python app's job queue window
  does (remove, clear, reorder), with "run queue", "analyze only" and a
  stop button (the Python app has none).
- **A rotating app log, for the GUI above all.** Messages of the app and of
  libraries that today only show in the terminal the Python app was
  started from must end up in it; the job log only holds what happens
  during a job. Done 2026-12-02 (GUI, step 2): the app log holds the
  app's own business and not what a command does; the window starts a
  new file at every start and keeps ten; Qt's messages, FFmpeg's (from
  inside our programs), what a library writes straight to the terminal
  and a crash's call stack are in it.
- **What was found not connected or different in the Python app** (the
  Blu-ray settings, the parked items) is come back to later.
- **The order agreed on 2026-12-01**, each step an engine call with its
  command first, then the window on it: (1) the main window with the
  queue and the add pop-up: done; (2) the settings window: done
  2026-12-02 as the maintainer asked for it then ("get the tabs right,
  then add what we already have settings for, so we can see what is
  missing"): Python's tabs with every row, the ones not built greyed
  out; the folders and the app log were done before it; the model
  downloads are still to come; (3) Analyze
  only and Stop for the whole queue; (4) the job's set-up window (opened
  by a double click on a job) with the selection rules as engine calls;
  (5) job layouts: save, reapply, copy and paste, on the main window;
  (6) the pieces that have no command of their own yet (style patch,
  resample, font lookup on a file, without a job).
- **The queue, as the maintainer wants it**: a job added alone is in the
  list in the order it was added; a folder's jobs are one row that opens
  and closes, sorted as the Python queue sorts them, and stay together
  and in order when the queue runs.

### The job's set-up: what there is to build (2026-12-02)

The maintainer's word: the set-up window (the Python app's "manual
selection") is next, with **every button and feature it opens**, worked
through one after another, and the layouts with it. Listed here from the
Python code so that none of it is lost; a part is struck off as it is
done.

**The set-up window** (`vsg_qt/manual_selection_dialog`, 1,730 lines):

- A list of tracks for every source (video, audio, subtitles), as
  `track-list` describes them. A double click puts a track into the
  final list. Video from any source but Source 1 cannot be taken.
- On a source: "Configure Correlation Settings..." (the source settings
  window) and "Clear Source Settings"; a mark on the source's audio rows
  when it has settings.
- On a subtitle track of a source: "Create Signs Track..." (a second
  track made of the lines of chosen styles: a generated track).
- "Add External Subtitle(s)...": subtitle files that are in no source.
- The final list, reordered by dragging or by Move Up / Move Down
  (Ctrl+Up, Ctrl+Down; Delete removes). A row for every track
  (`vsg_qt/track_widget`): its description, its marks (Generated,
  Needs Config, Correlation Settings, Default, Forced, Sync Exclusions,
  Edited, Styled, Fonts: n, Paste Warnings, Lang: x, Name: x), and the
  switches Default, Forced (subtitles), Set Name, Perform OCR, To ASS,
  To FLAC, Rescale; "Sync to" (external subtitles only); "Style
  Editor..." (subtitles); "Settings...".
- On a row: Move Up, Move Down, Edit Generated Track..., Copy Style
  Edits, Paste Style Edits, Make Default, Toggle Forced, Delete.
- "Include attachments from:" a tick for every source.
- "Chapters from:" a source, or none.
- The rules (`logic.py`, the list widgets): one Default per type; at
  most one Forced subtitle; the previous layout put back when the window
  opens again; the layout built from the rows.

**What a track's entry in a layout holds** (`ManualLayoutItem`): source,
id, type, codec, language, name; default, forced, apply the name; OCR, to
ASS, to FLAC, rescale, size multiplier; custom language, custom name;
sync to, correction source; style patch, font replacements; generated
(source track, filter, the styles it was made from); an external file's
path, "needs configuration"; the sync exclusions (styles, mode).

**The windows it opens**:

- Track settings (`track_settings_dialog`, 340 lines): language code;
  custom name with "Saved..." (the list of saved track names,
  `track_names_dialog.py`); to FLAC; OCR, to ASS (SRT only), rescale,
  size multiplier; "Configure Frame Sync Exclusions..."
  (`sync_exclusion_dialog`, 290 lines).
- Source settings (`source_settings_dialog`, 240 lines): which audio
  track of the source is correlated; for a source other than Source 1,
  "Use Source Separation for this source". These are the per-source
  choices the analysis step waits for.
- The style editor / subtitle editor (`subtitle_editor`, 4,350 lines):
  with its preview, the fonts (its Fonts tab; `font_manager_dialog` is
  opened by nothing), the favourite
  colours (`favorites_dialog`), the resample window, and for an image
  track the OCR run that gives it something to edit. Copy and paste of
  style edits between rows, with warnings for styles that are missing.
- The generated track's filter window (create, edit).

**The layouts** (`vsg_core/job_layouts`, 410 lines; the queue's part of
`job_queue_dialog/logic.py`, 1,050 lines):

- A job's id: from its sources' file names. Its layout is a file in the
  temp folder (`job_layouts/<id>.json`): the rows in order with their
  place among the tracks of their source and type, the attachment
  sources, the source settings, the chapter source, and two prints of
  the job's tracks.
- "Configured" is a layout file on disk; a layout is read from disk when
  the queue runs. Removing a job removes its layout; all are removed
  when the run is over or the app closes.
- Copy Layout / Paste Layout: only onto a job whose tracks are the same
  in every source, track for track (id, codec, language, in order): the
  exact check, kept as it is. A pasted layout gets the target's paths
  and loses what belongs to the file it was made on (the edited copy's
  path, a generated track's lists of line numbers).
- The queue's other marks: a configured job whose generated tracks,
  sync exclusions or style edits no longer fit its files is marked, with
  the reasons as a tip (three checks, 470 lines).
- **New here (maintainer, 2026-12-02)**: copy and paste work inside one
  batch (the jobs of a folder that were added together); a job added
  alone is not a target for another job's layout.

**In parts**, each with its engine call and command first, then the
window:

| | Part | What |
|---|---|---|
| 1 | ~~The layout as data, its rules and its files~~ **done 2026-12-02** | a track's entry, the source settings, the rules (video only from Source 1, one Default per type, one Forced), the job's id, the layout file as the Python app writes it, the two prints, the exact check, copy and paste (inside a batch); commands to show, make, paste and remove a layout. (The three checks of a configured job read a subtitle track's styles: each comes with its feature, in parts 6 to 8. The Python manager's own `copy_layout_between_jobs` is called by nothing; the queue's paste is what was ported) |
| 2 | ~~The set-up window~~ **done 2026-12-02** | the source lists, the final list with its rows, switches and marks, attachments, chapters (and the check of which source can give them); opened by a double click on a job; saved as the job's layout; what opens other windows switched off |
| 3 | ~~The queue with layouts~~ **done 2026-12-02** | "Configured" from the files, Copy / Paste Layout, layouts removed with their jobs and when the app closes. (The marks of a job that no longer fits come with what they check: parts 6 to 8. Layouts removed when a run is over: with Run Queue) |
| 4 | ~~Track settings~~ **done 2026-12-02** | language, custom name and the saved names, to FLAC, OCR, to ASS, rescale, size. (Its "Configure Frame Sync Exclusions..." is part 7) |
| 5 | ~~Source settings~~ **done 2026-12-03** | the track to correlate, source separation for a source; the analysis step then follows them |
| 6 | ~~External subtitles and generated tracks~~ **done 2026-12-03** | files from outside (a row timed to a source: "Sync to"); "Create Signs Track...": the row, marked as still to be configured. (A signs track has no window of its own, as was written here first: its styles are chosen in the style editor's Filtering tab. That, and the queue's check of a job's generated tracks, are part 8; the maintainer, 2026-12-03: no stand-in window, "just build the gesture") |
| 7 | Sync exclusions: **set aside** (maintainer, 2026-12-03: "leave that greyed out, I forget why I even added that; we'll come back to it later") | the styles left out of, or alone taken into, frame sync; the queue's check of them. The track settings' "Configure Frame Sync Exclusions..." stays there, switched off; a layout still carries a row's exclusions as it holds them. See "Set aside for later" |
| 8 | The style editor | the subtitle editor with its preview, fonts, favourite colours, resample, OCR for an image track, copy and paste of style edits; its Filtering tab, where a signs track's styles are chosen (and "Edit Generated Track..."); the queue's checks of a job's style edits and of its generated tracks |

#### Part 8, the style editor: what there is and the order proposed

Proposed 2026-12-02 and talked through with the maintainer the same day;
nothing of it is built.

**Decided by the maintainer (2026-12-02):**

- **The window is a player and a subtitle editor in time units**, as it
  is in Python: the times shown, the slider and a click on a line all
  work in time, because subtitles are in time. Asked for on top of that:
  **buttons to go one frame back and one frame on**, "like Avidemux, or
  the cut editor of my disc remuxer". The Python player has none (Play,
  the slider and the time are all it has).
- **Rescale and Resample are both kept**: the track settings' Rescale
  tick is the automatic one (to the video's picture, done by the job);
  the editor's "Resample..." is to a size that is typed in. What
  Resample needs so that its result is in the output is settled in 8g,
  after a run of the Python app has shown what arrives there today.
- **Working in memory**: "that's fine for now" to this: a track is taken
  out of its source once, with mkvextract as the job does it (lines
  forced in or out of a filter are kept by their number, so the editor
  must see the lines in the job's order), and the source's fonts once,
  into one folder under the work folder; from there on the lines, the
  edits, the preview and an image track's OCR result are in memory (no
  preview file written again at every change, as Python does); the
  folder is removed when the set-up window closes; the only thing saved
  is the three records, into the layout at OK.
- The "Font Manager" window that nothing opens is not what shows fonts:
  the list that shows every font in its own typeface, and the preview
  drawn with the replacement, are the Fonts tab's, and are ported (8f).

**What the Python editor is** (read in `vsg_qt/subtitle_editor`, and in
the set-up window's `_launch_style_editor` and what it calls):

- One window, opened by a subtitle row's "Style Editor..." button (and by
  "Edit Generated Track..." in a signs track's menu). On top the video
  with the subtitles drawn on it (play, a slider, the time) beside a
  panel that is one of three tabs; below, every line of the track in a
  table (#, layer, start, end, characters per second, style, actor,
  text). A click on a line shows its frame.
- **What it gives back is three records and nothing else**, kept on the
  row and saved in the layout: the style changes (`style_patch`: per
  style, the values that differ from the file's), the font replacements
  (`font_replacements`: per style, the old font, the new font's name and
  its file) and the filter (`filter_config`: include or exclude, the
  styles, and lines forced in or out by their number). The job takes the
  track out of its file again and applies these; the file the editor
  worked on is not used by the job.
- Before it opens, the track is made ready: taken out of its source into
  the editor's temp folder (an external file is copied), an SRT made
  into ASS, and the source's font attachments taken out into a folder so
  the preview can draw with them. For an image track (VobSub, PGS) with
  "Perform OCR" ticked, the whole track is run through OCR first, with a
  progress window and Cancel, and the editor works on that text; without
  the tick the editor says OCR is needed and does not open.
- **Styles tab**: pick a style (a click on a line picks its style); font
  name and size, the four colours (a colour picker; a star saves a colour
  to the favourites, a menu takes one from them, "Manage Favorites..."),
  bold, italic, underline, strikeout, outline, shadow, the three margins;
  "Reset" (the style as the file has it), "Resample..." (a small window:
  from and to resolution, "From Video" asks ffprobe), "Strip Tags" (the
  override tags taken out of the selected lines).
- **Fonts tab**: every style with its font and a list to pick a
  replacement from the user's fonts folder (each shown in its own
  typeface); "Apply Replacements" (copies the font's file beside the
  attached ones so the preview draws with it), "Refresh Fonts", "Clear
  All".
- **Filtering tab** (what a signs track is set up with): include or
  exclude, a tick per style with its line count, Select All / None,
  "Preview filter in events table" (lines that would go are greyed),
  "Flag excluded lines with effects" with a count and "Next", the
  numbers of what is kept. The table's menu on a line: "Force include
  (keep)", "Force exclude (remove)", "Clear filter override", "Change
  style...".
- In the set-up window: "Copy Style Edits" and "Paste Style Edits" in a
  row's menu (the style changes and font replacements of one row put on
  another; a style the other track has not is left out and named in a
  warning; nothing fits: refused).
- In the queue: two checks of a configured job, each giving the
  "Configured ⚠️" mark with its reasons: a job's style changes and font
  replacements name only styles its track has (an OCR track: only
  Default and Top); a signs track's source track still has the styles it
  had when the filter was made (styles gone: the list is quietly brought
  up to date; new styles: a warning).

**Confirmed by a run of the Python app (2026-12-03).** A made track with
a 1280x720 script was opened in the Python editor's own state and Styles
tab; Resample to 1920x1080, Strip Tags on a sign line and "Change
style..." on a dialogue line were done; the style patch the editor hands
back was put on a layout row and the Python job merged
(`Tests/native_port/layouts/py_editor_into_output.py`). In the output's
track:

| | in the editor | in the job's output |
|---|---|---|
| script resolution | 1920x1080 | 1280x720, as in the source |
| style sizes (Default) | 78.75 (from 52.5) | 78.75, on the 1280x720 script |
| the sign line's tags | gone | back (`{\pos(640,120)\fad(200,200)}`) |
| the dialogue line's style | Signs | Default, as in the source |

So after a Resample the Python job's output draws that track's text 1.5
times too large (the styles are scaled, the script and the tags inside
the lines are not), and Strip Tags and "Change style..." change the
preview and nothing else. (Until 2026-01-28 the Python job copied the
editor's own file into the output when a row had no style changes;
commit ecf3407a took that away, because a temp file cannot be kept in a
layout or pasted onto another job, and put nothing in its place. And in
the Python window "Strip Tags" cannot act at all: it works on the
editor state's selected lines, which nothing ever sets, so it always
answers "No lines selected".)

**The maintainer's ruling, 2026-12-03:** "the layout is literally the
blueprint for the whole job, it shouldn't need a preview to apply":
all three are made real. What is done to the script is a record of the
row and the layout (`script_edits`), and the track is made of the file
and the records by one function, the editor's and the job's.

**For the job's subtitle step (to be built):** the script edits are made
on the track in the form the editor had it (after the conversion to ASS,
for a row that has one), and before the filter of a signs track, which
reads the lines' styles: a line's other style, a line's tags taken out,
the resample (`apply_script_edits`); then the style changes; the rest
(the Rescale tick, the size multiplier) after them as in the Python job.
The Python job converts SubRip after its filter: a signs track made of a
SubRip track will need the conversion first. For an image track read by
OCR the line numbers of the script edits and of a filter are those of
the text the editor was given, which is the job's own reading (the same
settings, the same language, the same model): the job must make its
track the same way before it applies them.

**Found while reading, to be confirmed by a run when its part comes:**

- "Strip Tags", "Change style..." of a line, and most of "Resample..."
  change only the editor's own copy of the file. The job does not use
  that copy, and none of the three records carries a line's text, a
  line's style or the script's resolution. So in the output, stripped
  tags are back, a line whose style was changed has its old style (and
  the filter then sees the old one), and after a resample only the
  styles' scaled values arrive (as style changes) with the script's
  resolution unchanged, which would draw the text at the wrong size.
  Resample is ruled on above (kept, to a typed size). If a run shows
  the same of the other two, they need the maintainer's ruling: left
  out, kept as a look at the preview only, or made real (a record the
  job applies).
- `font_manager_dialog` (485 lines) is opened by nothing: the Fonts tab
  took its place. `subprocess_launcher.py` is run by nothing: the editor
  opens inside the app. The OCR run's JSON file (`ocr_preview_json`) is
  written and remembered, and read by nothing. None of the three is
  ported.
- The OCR before the editor is the full OCR of the whole track (the same
  model as the job's), with the report and the debug folder off: minutes
  for a long track. It is kept while the set-up window is open, so the
  editor opens at once the second time.
- (Found in 8a; confirmed by a run in 8b, see "Fixed here".) The Python editor saves
  its result over the file it was given, and the set-up window gives it
  the same file when the editor is opened on the row a second time. The
  editor then takes that file's values, which already hold the first
  visit's changes, as "the file's own", and the style changes it hands
  back at the second OK are only what differs from them: the first
  visit's changes would be gone from the row (and with nothing changed
  the second time, the row's style changes are removed). Here the file
  that was taken out is never written to, so the question does not come
  up; but the reference for 8b must be made with a file that is fresh
  each time.

**What the native side has already:** the style operations (style patch,
font replacement, rescale, size, the style filter with its forced lines,
Qt and ASS colours: `src/subtitles/style_ops`); font files (a folder
scanned, a font's names: `font_file`); reading and writing ASS and SRT;
taking a track and the font attachments out of a file (`src/mux/extract`,
`vsg extract`, `vsg attachments`); a video's pictures by frame number as
RGB with every frame's real time (`src/media/frames`); the OCR of a whole
track (`vsg ocr`); libass and its font libraries built in `libs/`. The
layout already carries the three records as it finds them.

**What it has not:** a picture with the subtitles drawn on it; the
editor's rules as plain calls (the three records made and changed, the
lines the filter keeps, overlaps, characters per second, lines with
effects); a track made ready in one call; the favourite colours' file;
the two queue checks; the windows.

**The preview picture** (the way explained to the maintainer, who asked
only that nothing be missing and that it work the same, with times
kept). The Python app decodes the video
with PyAV and has FFmpeg's `subtitles` filter (libass) draw on each
picture. Proposed here: one call in `src/media` that gives frame *n* of
a video with a subtitle file drawn on it, the picture from the frame
reader that is there (ffms2, zimg) and the drawing by libass called
directly. A line's first frame is then exactly its frame by the video's
real frame times, the same times the rest of the app works with (the
Python player seeks by time and shows what the decoder arrives at); a
step of one frame is the next number; the subtitles go to libass from
memory, so no file is written for the preview; and
libass joins FFmpeg, ffms2 and zimg as what only `src/media` includes.
Playing is the frames asked for in order by a timer (no sound, as in
Python). There is no Python picture to match bit for bit (another
libass, another FreeType, drawn on YUV there): the check is libass's own
drawing on a made file, and where and in what colour the text is.

**In parts**, each with its rules and command first, then the window:

| | Part | What |
|---|---|---|
| 8a | ~~A track made ready, and its styles~~ **done 2026-12-02** | one engine call: a subtitle row's track taken out of its source into the work folder (an external file copied), SRT made into ASS, the source's fonts taken out; the answer is the file, the fonts folder, the styles with their line counts and the lines. A command for it. (This is also the `track-styles` call the set-aside exclusions window needs) |
| 8b | ~~The editor's rules, without a window~~ **done 2026-12-02** | the three records as rules in `src/jobs/setup`: a style's values changed and reset, the style changes made by comparing with the file, font replacements set and cleared, the filter (mode, styles, lines forced in and out) and which lines it keeps; copy and paste of style edits between rows with the missing styles named; all as steps of the steps file. The two queue checks, with the "Configured ⚠️" mark and its reasons on the main window. After this a signs track can be set up from the command line |
| 8c | ~~The picture with subtitles~~ **done 2026-12-03** | the `src/media` call above and a command that writes one frame as a picture; what the lines table shows that is worked out (overlaps, characters per second, lines with effects) |
| 8d | ~~The editor window: preview, lines, Styles tab~~ **done 2026-12-03** | opened by "Style Editor..."; play, slider, the time, one frame back and one frame on (new: the maintainer's wish), a click on a line shows its frame; the Styles tab with the colour picker and Reset; OK puts the style changes on the row. "Copy / Paste Style Edits" in the row's menu |
| 8e | ~~The Filtering tab~~ **done 2026-12-03** | the tab, the greyed lines, the flagged lines and "Next", the table's menu; "Edit Generated Track..."; a signs track's "still to be configured" mark goes when its filter is set |
| 8f | ~~The Fonts tab~~ **done 2026-12-03** | the styles' fonts, the user's fonts folder as the list (each in its typeface), Apply, Refresh, Clear All; the preview draws with the replacement |
| 8g | ~~Favourite colours; Resample, Strip Tags, Change style~~ **done 2026-12-03** (the three made real by the maintainer's ruling, see "Confirmed by a run" above) | the favourites' file with its command and the "Manage Favorite Colors" window; the Resample window (kept beside the Rescale tick: to a typed size); the two line edits. First a run of the Python app on a real file, to see what of the three arrives in the output; how Resample's result is saved so that it does, and the ruling on the other two, follow from it |
| 8h | ~~Image tracks~~ **done 2026-12-03** | the OCR run before the editor opens (progress and Stop on the main window's ways, kept while the set-up is open), the "OCR is needed" refusal |

8c and 8d are the large ones. 8a to 8c have nothing to click; the first
window is 8d.

### The job after the analysis: what there is to build (2026-12-03)

Asked for by the maintainer on 2026-12-03 ("Yes, the job's steps"), with
the set-up and the style editor done. This is the breakdown put to him
before any of it is built; nothing below is built yet.

**How it was read.** The Python job after the analysis is about 16,000
lines (`pipeline.py`, `orchestrator/`, `pipeline_components/`,
`extraction/`, `chapters/`, `mux/`, `subtitles/track_processor.py`,
`subtitles/ocr/wrapper.py`, `postprocess/` with 29 auditors, `audit/`,
`reporting/`, the worker and the controller). A first pass over all of it
gave the map below; each part reads its own code in full again before it
is ported, so a line here is a pointer, not a finding to build on.

**The Python job, in order** (`JobPipeline.run_job`, `Orchestrator.run`):

1. Source 1 is required; the output folder is made; the job's log is
   opened; the tools are looked for (ffmpeg, ffprobe, mkvmerge,
   mkvextract, mkvpropedit; videodiff if there).
2. A work folder `orch_<name>_<seconds>` under the temp folder; what the
   style editor left in `style_editor` is removed; an audit trail file
   is started in the work folder.
3. Analysis, then a check of it (a delay for every other source, none
   above an hour). An "Analyze Only" run stops here.
4. Extraction, then a check (every row of the layout has its file).
5. Audio processing, then a check (each audio row has one result; a
   FLAC row has its `.flac`).
6. Subtitles, then a check (an OCR row ends as text, a "convert to ASS"
   row as ASS).
7. Chapters. A failure only warns; the job goes on without chapters.
8. Attachments. The same.
9. The merge plan becomes mkvmerge's options; a check that every file
   they name is there.
10. `mkvmerge @opts.json` writes `temp_<name>` in the work folder; the
    file is moved to `<output folder>/<Source 1's file name>` (or first
    run through the "normalize timestamps" step when that is on and the
    video does not start at 0).
11. The final audit (29 checks of the output against what was planned).
12. The work folder is removed, whatever happened; the result goes back
    to the window (status, delays, the audit's issues, what was
    converted to FLAC, skipped or failed, the stepping lists).

A failure in 3 to 6 or 9 ends the job as Failed. Stop is only looked at
between two jobs.

**What each step does, and what is native of it already**

| Step | What it does (Python) | Native today | Missing |
|---|---|---|---|
| Extraction (`extract_step.py`, `extraction/tracks.py`) | Video rows not from Source 1 are dropped; every source's container delays and video aspect ratio are read; the picked tracks are taken out (one mkvextract per source; A_MS/ACM through ffmpeg); a subtitle file from outside is copied in; a signs track gets a copy of the track it is made of; each row of the layout becomes a plan item with what was ticked on it | `mux::extract_tracks`, `extract_attachments` (`vsg extract`, `vsg attachments`), `media` container delays (`vsg tracks`) | the step: rows into plan items, the copies, the aspect ratios, the check |
| Audio processing (`audio_processing_step.py`, 1,006 lines) | Each audio row takes one route: **corrected** (a stepped source with a verified edit list), **FLAC** (asked for, or already FLAC, and the track can be: lossless, not object-based, at most 8 channels), **passthrough** (cut in its own codec by whole frames, delay left to mkvmerge as a remainder) or **untouched**. The delay is baked in to the sample for FLAC. The end can be trimmed to the video's end. A failed encode falls back to passthrough and is recorded | all the leaves: the edit plan, the sample arithmetic, the packet rules, dialogue normalisation, Ogg Opus, the passthrough cut, the FLAC finisher (`vsg audio-delay`, `audio-frames`, `audio-opus`, `audio-cut`, `audio-finish`) | the step: which route, whether a track can be FLAC, the delay each route gets, the video's end, the cut file checked against mkvmerge, the lists of what was done. The corrected route waits for stepping correction (order of work, 8) |
| Subtitles (`subtitles_step.py`, `track_processor.py`, `ocr/wrapper.py`, the sync dispatcher) | Video-verified mode: once per source, the frame matching (or the audio delay when the video is MPEG-2 or interlaced). Then per row: OCR for an image row (the image track is kept beside the text as "Original", the default OCR font is put in); a row that needs nothing is passed through as it is; a text row is loaded, filtered (signs track), moved for stepping, synced, clamped to the video's end, given its fonts, its style changes, the Rescale tick, the size multiplier, and written with its rounding; an image row without OCR is moved in the app (PGS, VobSub) | the leaves: files, sync by time and by frames, the frame grid and rounding, the style operations, the filter, clamping, the audits, PGS and VobSub moves, video properties, the frame matcher (`vsg video-verify`), OCR (`vsg ocr`), the editor's `apply_script_edits` | the step and its glue: one track's whole way as one call, the dispatcher (which delay, which reference, the cached match per source), the per-source pass with its gate, the OCR wrapper (the kept original, the font), the image rows' delay and frame mapping. **And the script edits** (resample, stripped tags, a line's style), which the Python job has not: see "For the job's subtitle step" in the style editor's part |
| Chapters (`chapters_step.py`, `chapters/process.py`, `keyframes.py`) | Chapters from Source 1 or from another source that passes the check; that source's times moved by its offset (the first chapter pinned to 0); snapped to keyframes (previous or nearest, within a threshold); moved by the global shift; sorted, doubles dropped, each end set to the next start; renamed "Chapter NN" if asked; written as XML | which source may give the chapters (`mux/chapter_source`) | everything else. No chapter XML is read or written anywhere natively |
| Attachments (`attachments_step.py`) | The fonts of the sources picked for attachments are taken out; the font files the rows' font replacements name are copied in (this is also how the OCR font gets attached) | `extract_attachments` | the step |
| Merge (`mux_step.py`, `options_builder.py`, `output_writer.py`) | The plan into mkvmerge's options (ported), written as `opts.json`, mkvmerge run, the file moved to its place | the options (`vsg mux-options`) | the plan made from the steps' results, the run, the check, the move, the "Merged" result |
| After the merge (`finalizer.py`) | Only with "normalize timestamps" on and a video that starts after 0: the file is copied through ffmpeg, the chapters put back with mkvpropedit, the tags stripped if asked. Both settings are off by default | nothing | all of it |
| Final audit (`final_auditor.py`, 29 auditors, about 5,600 lines) | The output read back (mkvmerge -J, ffprobe) and held against the plan: flags, order, names, languages, codecs, channels, the FLAC rows, the audio's sync and end, the passthrough cuts (optionally byte for byte), the subtitles' formats and clamping, the black-bar check of rescaled subtitles (it draws them), the chapters, the attachments, the video's metadata, Dolby Vision, object-based audio, the stepping and drift reports | the readers it needs (`mkv_info`, the probe, the packet parsers, the subtitle drawer) | every check |
| Reporting (`reporting/`, `audit/trail.py`, the worker) | A batch report file and its window; a zip of the logs; debug folders zipped; an audit trail file in the work folder | the batch summary lines; the result on the main window (maintainer, 2026-12-02: no report file) | what a merged job's result carries to the window |

**Parts proposed, in this order.** Each ends in a command that runs on
real files, and in its reference: the Python job's own steps run one at
a time on made files, with what each leaves (the plan items, the files,
the log lines) written down, and at the end the output file taken apart
again (mkvmerge -J, the tracks taken out and compared byte for byte, the
times).

| | Part | What it brings |
|---|---|---|
| J1 | ~~The job's frame, and extraction~~ **done 2026-12-03** | what the steps hand to each other, the plan items made from a layout, the checks between steps, `vsg merge <sources>` that runs as far as it is built (`--stop-after <step>`), the extraction step |
| J2 | ~~Audio processing~~ **done 2026-12-03** | the routes but the corrected one, the delay each gets, the end trim; the result lists |
| J3 | ~~Attachments, the merge, the output~~ **done 2026-12-03** | the fonts, the plan into options, mkvmerge run, the file in its place, the "Merged" result; Run Queue in the window. **The first whole job**: a file with video and audio (subtitle rows only where they pass through untouched) |
| J4 | ~~Subtitles: text tracks~~ **done 2026-12-03** | one track's whole way, time-based sync, the script edits, the style changes, Rescale, the size multiplier, the rounding |
| J5 | ~~Subtitles: video-verified in the job~~ **done 2026-12-04** | the per-source pass, its gate and its fallback, the dispatcher |
| J6 | ~~Subtitles: image tracks~~ **done 2026-12-04** | OCR in the job with the original kept and the font put in; PGS and VobSub moved in the app |
| J7 | ~~Chapters~~ **done 2026-12-04** | the XML read and written, the donor's offset, the snap, the tidy-up, the rename |
| J8 | ~~The final audit~~ **done 2026-12-04, but for the stepping check** (two goes: the frame and 20 checks; then the seven checks that read packets, take tracks out again or draw; the stepping check comes with stepping correction) | first the checks that need only the plan and the output's track list; then the ones that read packets, take tracks out again or draw; the stepping check with stepping correction |
| J9 | What is left around it (**first part done 2026-12-04**: the debug folder with its three reports, the log archive, the rest of a job's result; open: the audit trail file, the settings rows still greyed) | the result on the main window in full, the settings these steps brought, what of the reporting is wanted |

Stepping correction (order of work, 8) comes after these, with the
corrected route of J2, the stepping branch of J4 and the stepping check
of J8.

**Settled with the maintainer, 2026-12-03** (what was put to him, and his
answer):

1. **A stepped source before stepping correction is ported**: "we can
   wait on stepping". Until then the job treats it as the Python job does
   with stepping correction switched off (detected, said, the delay the
   analysis chose used for the whole track), with a warning in the log
   and on the job's row.
2. **Where the chapter XML is read and written.** The only XML reader is
   in `src/ocr` (expat is allowed nowhere else). The maintainer: a
   reader of its own for the chapters that uses the library is fine.
   Either way is his; what is proposed for J7 is the one reader moved
   down to `src/base`, where both can use it (one copy of the code, the
   rule then "expat only in `src/base`"), with a small writer beside it.
   **Done so with J7.**
3. **The output file**: an older output of the same name is replaced, as
   it always was ("that hasn't been a problem": a batch's folder is
   named after the sources' folder, and a single job now has a folder of
   its own). Kept as a guard on top: a file that is one of the job's own
   sources is never written over; the job fails before it starts.
4. **The two "Post-Merge Finalization" switches** of the options window:
   "Rebase timestamps to fix thumbnails (requires FFmpeg)"
   (`post_mux_normalize_timestamps`: when the output's video does not
   start at 0, which a global shift makes, the file is copied through
   FFmpeg so that it does, and the chapters are put back) and "Strip
   ENCODER tag added by FFmpeg" (`post_mux_strip_tags`: takes out the tag
   that copy adds, so it only does anything after it). Neither is the
   style editor's "Strip Tags" nor the chapters' tidy-up, which the
   maintainer took them for; both are off in his installed settings, and
   his jobs run without a global shift, where the first never runs.
   The maintainer, once it was explained (2026-12-03): "those specific
   two you can leave greyed out for now, I don't really use them". Set
   aside; their rows of the settings window stay greyed.
5. (Fixed: "Fixed here", the failure report's track id.)
6. (Fixed: "Fixed here", the track list reads ffprobe's answer beside a complaint.)
7. (Fixed: "Fixed here", a video's level as its codec counts it.)
1. the analysis' dense results and its groups of delays are kept for
   the correction (`data_io.py`);
2. where one group ends and the next begins is a **transition zone**
   (`edl_builder.py`: `find_transition_zones`; small groups thrown out
   by the settings are given back when a chapter mark of the source
   says there is a real part there: "noise recovery");
3. in each zone the **place to cut** is looked for in the source's own
   audio (`boundary_refiner.py`, 968 lines): stretches of silence by
   loudness, clicks and bangs to stay away from (transients), a nudge
   to the nearest zero crossing; where the video can be read, its
   **scene cuts and black frames** (`scene_detect.py`: brightness
   histograms of neighbouring frames, read through VapourSynth), a cut
   being best where a scene cut and a silence meet; a **speech
   detector** (`silero_vad.py`: the Silero VAD model, run with torch)
   asked whether anyone is speaking there on any of the source's audio
   tracks; and optionally a snap to a video keyframe;
4. **frame refinement** (`frame_refinement.py`, 792 lines): around each
   place the pictures of the two videos are matched (pHash, as the
   frame matcher of video-verified sync does) to find the exact frame
   where the later part begins; used only when it lands inside the
   silence chosen in 3, and only for progressive video that is not
   MPEG-2;
5. each place is **checked against Source 1** (`verify_splices.py`:
   one-second windows 1, 3 and 5 seconds before and after must line up
   at the delay of their side);
6. the places become the **edit list** and that becomes exact edits in
   samples (`edl_builder.py`: `build_segments_from_splice_points`;
   `edit_plan.py`: silence put in for a later part that needs more
   delay, samples cut for one that needs less, a growth of 10 ms or
   less ignored as jitter);
7. a mono **trial track** is made by the edit list and correlated
   against Source 1 again (`audio_assembly.py`, `qa_check.py`): only a
   track whose delay now comes out the same all the way through
   (`stepping_qa_threshold`, `stepping_qa_min_accepted_pct`) lets the
   correction go ahead;
8. the **audio step** then sends every audio track of that source
   through the FLAC finisher with the edit list ("corrected"), keeps
   the original beside it where the settings name a label for it, the
   **subtitle step** moves that source's lines by the edit list
   (`subtitles/operations/stepping.py`, ported with part 6 as
   `src/subtitles/stepping`), and the **final audit** looks at the
   corrected track around every cut.

**What is already here**: the detection and its flags; the edit plan
and the FLAC finisher (`src/audio`), which take exactly such edits; the
subtitle operation; pHash and the frame reader; the dense correlation
the trial track is checked with; the audit's frame, which names the
stepping check as not built.

**What is new to the app**: the Silero VAD model (2.2 MB, one more
entry of the models list; run in the GPU worker, the only program that
has torch), a resampler that gives what scipy's `resample_poly` gives
(the model wants 16 kHz), and scene detection without VapourSynth (the
frames come from ffms2 as everywhere else here).

**The parts**, each ported, held against the Python code on made data,
and given a command of its own before the job uses it:

| Part | What | Python |
|---|---|---|
| S1 | From the analysis to an edit list: the dense data kept, transition zones, noise recovery, the edit list, the edits in samples, the trial track's samples | `data_io.py`, `edl_builder.py`, `edit_plan.py`, `timeline.py`, `types.py` |
| S2 | The place to cut by the audio alone: silence by loudness, transients, zero crossings, the choice among them, the other audio tracks' loudness at the place, the keyframe snap | `boundary_refiner.py` (the audio half) |
| S3 | Scene cuts and black frames of the source's video, and the cut placed where one meets a silence | `scene_detect.py`, `boundary_refiner.py` (the video half) |
| S4 | The speech detector: the Silero model in the GPU worker, the resampler, every audio track asked at the place; the model in the models list | `silero_vad.py`, `boundary_refiner.py` (`_validate_tracks_silero`) |
| S5 | Frame refinement: the exact frame by the pictures | `frame_refinement.py`, `frame_refinement_subprocess.py` |
| S6 | The checks: each place against Source 1, the trial track and its correlation | `verify_splices.py`, `audio_assembly.py`, `qa_check.py` |
| S7 | The job: the correction step, the audio step's corrected route with the kept original, the subtitles moved, the 20 settings, the lines "not built yet" gone, reference jobs on made stepped sources | `run.py`, `audio_correction_step.py`, `audio_processing_step.py` (`_stepping`), `swap_in_corrected_track` |
| S8 | The final audit's stepping check | `postprocess/auditors/stepping_correction.py` |

**Put to the maintainer, 2026-12-04:**

- Five of the 25 greyed "stepping" rows are not stepping's:
  `segment_resample_engine` and the four `segment_rb_*` are read only by
  the linear drift correction (`correction/linear.py`), which the Python
  app itself has disconnected (drift is found and reported, not
  corrected). Proposed: left out with the other rows that have no use,
  until drift correction is taken up.
- `stepping_frame_refinement_run_in_subprocess` is one more
  run-in-a-subprocess switch: left out as the other two were (GPU work
  is always in the worker here).
- A real pair of files where the Python app corrected a step, if he
  still has one, to try the finished parts on beside the made data.

**His answers, 2026-12-04, and what was looked up for them:**

- **A real pair**: Zetman (2012), episode 1, the Japanese disc
  (`[BDMV] ZETMAN/1.mkv`: AVC, PCM jpn) against the other release
  (`ZETMAN/1.mkv`: AVC, four DTS tracks, PGS), under
  `/media/chaoz/Media/Stepping Issues work on later/Zetman (2012)/`.
  `vsg analyze` on the pair (the second file's Japanese track, 706
  windows, all accepted, 51 s) finds three groups with no spread at
  all: -345.8 ms up to 10:01, +1159.9 ms from 10:03 to 21:57 (a jump
  of +1506 ms), +1243.3 ms from 21:59 on (a jump of +83 ms, two
  frames). The files are read where they are; their audio may be
  taken out into the test folder when a part needs it.
- **The resampler**: "didn't we just add a resampler?" Yes: SoXR is in
  our FFmpeg since the analysis step. The Python speech detector
  brings its audio to 16 kHz with scipy's `resample_poly`; the same
  numbers would need that filter written again. Proposed instead: the
  track decoded at 16 kHz through our FFmpeg with SoXR, and the speech
  stretches held against Python's on the real pair within the
  detector's own step, not sample for sample.
- **VapourSynth**: nothing is avoided that the app needs. The Python
  code uses it to open a video through ffms2 and hand over frame n
  (and, for the frame matcher, to make RGB of it with zimg); the
  native app calls ffms2 and zimg itself, and gets the same pictures
  (held byte for byte in part 6d). For scene detection the Python
  code takes each frame's brightness plane and counts its histogram
  in numpy: the plane comes from ffms2 either way.
- **Drift**: as he remembered. The Python app's own note
  (`python/docs/plans/drift-correction.md`, 2026-10-22): PAL and
  linear drift correction are both disconnected, by his decision of
  that day; `correction/pal.py` and `linear.py` are kept and called by
  nothing; the Options switch for them is greyed and read by nothing.
  Drift is still found, logged and reported by the final audit (so it
  is here). Why: with his settings (10 s windows, 50 % minimum match)
  a PAL speed-up and a 1 ms/s drift make the analysis fail outright, a
  slow drift is taken for stepping, and what did work under the old
  5 % threshold put the track a constant few milliseconds off. A new
  design is written in that note and not built; it waits for real
  files (a PAL disc against a 23.976 release, a drifting DVD). The
  five `segment_*` settings are that disconnected corrector's.

**The maintainer, 2026-12-04**: "its fine to keep the drift part for
later and stuff. just get the normal stepping parts working and ok
about the ffms2". So: drift correction stays its own later piece, the
five `segment_*` rows and the run-in-a-subprocess row are left out of
the settings window with the other rows that have no use, the speech
detector's audio is brought to 16 kHz by our FFmpeg with SoXR, and
scene detection reads its frames from ffms2.

**S1 is built (2026-12-04)**: the Done table has it. What it showed
on the real pair: the episode has four parts, not three. The last
45 s (from the chapter mark at 1410.9 s of the second file) sit
another +1507 ms off; the analysis leaves those three windows in no
group because there are too few of them, and the noise recovery gives
them back. The second file's chapter marks lie at every one of the
three changes. With cuts put by hand in the middle of each stretch the
edits at 48 kHz are: 16,598 samples cut at the start, then 72,272,
4,004 and 72,338 samples of silence (the middle one is two frames of
24000/1001 to the sample). Where the cuts really go is part S2's work.

**S2 is built (2026-12-04)**: the Done table has it, with what the
real pair showed.

**S3 is built (2026-12-04)**: the Done table has it. On the real pair
two of the three cuts move from the start of their silence to the
frame where the picture goes black inside it.

**S4 is built (2026-12-04)**: the Done table has it. The resampler
question fell away: where the job asks the speech detector, the Python
code has ffmpeg decode the two seconds at 16 kHz itself (its
`resample_poly` branch is for callers that hand over audio of another
rate, and the job has none). The model's file is the copy the Python
app fetched on the maintainer's machine (2,272,526 bytes, SHA-256
e1122837...3720), which the list now names; a fetch from GitHub with
the app's own downloader has not been tried (it needs his word).

**S5 is built (2026-12-05)**: the Done table has it. On the real pair
the pictures confirm one of the three cuts and move it; the other two
stay where the audio put them, as in the Python app.

**S6 is built (2026-12-05)**: the Done table has it. On the real pair
every cut lines up with Source 1 on both sides and the trial track
passes with all 636 windows at 0 ms. What is left is the job (S7) and
the final audit's stepping check (S8).

**S7 is begun (2026-12-05)**, in sub-steps, each held against the Python
job on made stepped sources (`tests/reference/gen_job_stepping.py`,
whose `STOP_BEFORE` moves on with them):

| | What | State |
|---|---|---|
| S7a | The analysis: the first part's delay, the source noted with its measured track, the analysis kept in the work folder | built |
| S7b | The correction step (`run.py`'s order over the parts S1 to S6), its settings declared | built |
| S7c | The audio step's corrected route: one checked encode with the edits, the original kept beside it | built |
| S7d | The source's subtitles moved by the edit list | built |
| S7e | The job's result and notes, the checks, the lines "not built" gone | built |
| S7f | A stepped job merged to its output file; Zetman as a whole job | built |

The Python job runs the correction inside its audio step, so S7b and
S7c are held against it together (the reference then stops before the
subtitle step).

### What is still missing, in one list (looked through on 2026-12-04)

(The record of that day's look and of the maintainer's answers. The
current list is "Where it stands now" at the top; A below is all built
since.)

Made by going through the Python app's windows (`vsg_qt/`), its engine
packages (`vsg_core/`) and all 164 of its settings against what is here,
after the job's steps (J1 to J9's first part). The lists further down
hold the detail of each; this is the whole of it in one place.

**A. To be built, and nothing is waiting on a decision**

1. **The OCR dictionary editor: DONE 2026-12-04** (the settings
   window's "Edit Dictionaries..." button; `ocr_dictionary_dialog/ui.py`,
   1,623 lines). Its six tabs: Replacements (the correction rules: add,
   update, delete, import, export, reset to defaults), User Dictionary
   and Names (word lists: add, delete, import, export, clear), Subtitle
   Edit (which of Subtitle Edit's files are used), Romaji, and Word
   Lists (their order and what each list is for). **What a job needs of
   all this is built**: the rules, the word lists, Subtitle Edit's
   files and the romaji list are read and used by every OCR run
   (`src/ocr`, part 6f 4b). **What is missing is changing them from
   inside the app**: today the files in the OCR folder
   (`.config/ocr`) are edited by hand or brought over from the Python
   app's folder. **In three parts** (started 2026-12-04):
   - **D1, done 2026-12-04**: the rules of five tabs (everything but
     the Romaji tab) and the command `vsg ocr-dict`, matched against
     the Python window itself (the Done table).
   - **D2**: the Romaji tab's rules (item 2 below). **First half
     done 2026-12-04**: kana into romaji, the JMdict file read, the
     list written, the tab's status lines, `vsg romaji [build]` (the
     Done table). **Second half done 2026-12-04**: the download.
     Asked how, the maintainer chose libcurl built into `libs/` over
     running the system's `curl` program, and OpenSSL under it over
     Mbed TLS. curl 8.23.0 and OpenSSL 3.5.10 are in `libs/`, a new
     module `src/net` fetches a file (`vsg fetch`), and `vsg romaji
     build` / `rebuild` fetch the JMdict file with it (the Done
     table). The model downloader is built on the same call.
   - **D3, done 2026-12-04**: the window, with all six tabs, opened
     by the settings window's "Edit Dictionaries..." button (the Done
     table). **The dictionary editor is whole.**
2. **Building the romaji list** (the Romaji tab's "Build Dictionary
   (Download JMdict)"; `ocr/romaji_dictionary.py`, 983 lines): it
   downloads the JMdict Japanese dictionary and makes
   `romaji_dictionary.txt` from it. **Since 2026-12-04 the list is
   made here** (`vsg romaji build`, the editor's part D2): from the
   JMdict file in the folder, which is fetched first when it is not
   there; the Romaji tab does the same from the window (D3).
3. **Getting models onto the machine.** The Python app has a model
   manager for the audio separation models (the settings window's
   "Manage Models..." button, greyed; 519 lines: browse, download,
   delete) and a set-up tool that fetches the OCR and frame-match
   models. **In two parts** (started 2026-12-04):
   - **M1, done 2026-12-04**: the app's own list of its models, what
     of each is installed, and `vsg models [verify | fetch]` (the
     Done table).
   - **M2, done 2026-12-04**: the window, opened by the settings
     window's "Manage Models..." button and from the Tools menu: the
     same list with what is installed, and buttons that fetch, verify
     and stop (the Done table). Not the Python window's layout: that
     one browses the hundred-odd models of the audio-separator
     package, of which this app runs one kind.
   Tried on the real servers too (the two small models, one of them
   cut off and gone on with; the Done table). Not fetched for real:
   the OCR model (1.8 GB), whose installed copy has the published
   checksum.
4. **Stepping correction: taken up 2026-12-04** (the breakdown is in
   "Stepping correction: what there is to build" above; parts S1 to
   S6 of eight are built, as commands, and the job runs them, S7a to
   S7e: a stepped source's audio is put right and its subtitles are
   moved, a stepped job is merged to its file as the Python app
   merges it, S7f, and the final audit's stepping check is built, S8:
   stepping correction is whole. Drift correction stays its own
   later piece). As it stood (order of work, 8; `correction/stepping/`,
   about 4,900 lines): the corrected audio route, a stepped source's
   subtitles, the audit's stepping check, its 25 settings, the Silero
   speech model. Until then a stepped source gets one delay and a
   warning.
5. **Two more buttons of the settings window, greyed**: "Remove Invalid
   Config Entries" (cleans old keys out of the Python settings file;
   the settings file here is written whole each time, so it may have no
   use) and the OCR tab's "Scan" (reads the fonts folder again for the
   OCR font list).
6. **The whole test suite, run once; a release build tried end to
   end: DONE 2026-12-04**, after the dictionary editor and the model
   downloader (the first whole run since the style editor: every part
   in between ran its own tests only). **Debug build** (address and
   undefined-behaviour sanitizers on): 3,034 tests, 3,032 passed, none
   failed, 2 skipped (the two that are for a release build only), in 26
   minutes. **Release build** (`./build.sh release`, 6 minutes, with
   curl and OpenSSL built for it for the first time): all 3,034 passed,
   none skipped, in 14 minutes; among them the 26 whole merges held
   against the Python job, the window tests, and the check that no
   libcurl or OpenSSL name is open in either program. At run time the
   release `vsg` asks the machine only for the C and C++ libraries and
   enchant (with what enchant itself needs): neither curl nor OpenSSL.
   No test fetched from outside (`VSG_FETCH_ONLY_LOCAL`).

**The maintainer's word on this list, 2026-12-04:**

- "Enable OCR for image-based subtitles" "isn't necessary": its row
  goes. The renamed rows and the engine rows go too (C).
- The archive switch stays where it is ("is fine, I never turn that
  off"): no checkbox on the main window.
- **The dictionary editor, the Japanese dictionary import and the
  Subtitle Edit lists are wanted** ("we will need that"). His set-up
  was made in that window once and not touched since; tried on a copy
  of his installed app's OCR folder, an OCR run here reads all of it as
  it is (8 word lists, his 3 replacement rules, 4,318 Subtitle Edit
  fix rules, 1,949 names, 20,165 split words, the romaji list): nothing
  of it needs the window to be read, only to be changed.
- **A model downloader is wanted**, in the window and as a command, "so
  you can set up the app fresh easily": every model the app uses (the
  OCR model, the frame-match model, the audio separation model, the
  Japanese dictionary for the romaji list).
- Stepping correction "can wait for now".
- **The audit trail file is left out** ("just add it to the list as
  left out"). What it was for, in his words: "so a delay didn't get
  lost anywhere in the process or handed off wrong". What the Python
  file does: it writes down every timing value at every step,
  correctly as far as it was read, but nothing compares the values
  with each other, and the file lies in the job's work folder, which
  is removed when the job ends. What does that job here: the steps
  hand one record to each other (`job_run.h`), the final audit holds
  the output's real delays against the ones the job worked out (the
  audio sync check: the container's stated delay and the first
  packet's time, per track; the passthrough check; the frame audit),
  and every step's lines are held against the Python job's on the made
  jobs.
- The two "run in subprocess" rows go ("if they all just run in
  subprocess by default then it doesn't matter"). **Eight rows are now
  left out of the settings window** (`kLeftOut` in
  `src/gui/SettingsLayout.cpp`): the three renamed, the two engine
  lists, the two subprocess switches, "Enable OCR".
- With stepping correction in the job (2026-12-05) seven rows of the
  Stepping Correction tab are left out as well, by the same reasons
  and his word that drift stays for later: "Triage Std Dev" (read by
  nothing in the Python app), frame refinement's "run in subprocess"
  (the pictures are always described in the worker), and the five
  rows of the drift corrections' resampler (`segment_*`: nothing runs
  it). Nineteen rows are left out in all; four are greyed.

- The four greyed rows he asked about go as well, once explained
  ("Yes, take them out"): "Log Audio Drift Metric" (read by nothing;
  drift is always looked for and logged), the custom word list path
  (stored, never read; a user's own words are the OCR folder's user
  dictionary and names list), the OCR language (a job reads a track in
  its own language) and the OCR output format (a job's OCR result is
  always ASS). **Twelve rows are left out now; 29 are greyed: 25 of
  stepping correction, the two Post-Merge switches, and the SSIM size
  and the visual check, which belong to things that are not ported.**

**B. Waiting on the maintainer's word**: nothing.

**C. The 41 settings rows that were greyed, each accounted for** (since
2026-12-05 four are greyed and nineteen are left out of the window)

- 25 were stepping correction's: 18 are live since part S7, 7 are left
  out (one read by nothing, one always so here, five of the drift
  corrections' resampler).
- 2 are the Post-Merge switches, set aside by the maintainer.
- 4 switch nothing here because what they choose is always so: the two
  "run in subprocess" switches (GPU work always runs in the worker
  program) and the two OCR engine lists (one engine is ported, the one
  in use). The maintainer, 2026-12-04, on the engines: "we do only have
  one and all I've been using is one".
- 3 have a native setting under another name (`ffmpeg_dir`: the tool
  paths; `videodiff_path`: built in; `logs_folder`: fixed folders). The
  maintainer, 2026-12-04: "that's fine".
- 4 **do nothing in the Python app either** (found by looking for what
  reads them): `ocr_enabled` ("Enable OCR for image-based subtitles":
  no code reads it; a track is read by OCR when its row's "Perform OCR"
  is ticked), `log_audio_drift` (no code reads it),
  `ocr_custom_wordlist_path` (stored, never used) and, in a job,
  `ocr_language` (a job reads each track in the track's own language).
- 1 is read by Python but a job cannot honour it: `ocr_output_format`
  (a job always expects ASS from OCR; SRT is only for `vsg ocr` on its
  own, by the output file's name).
- 2 belong to things that are not ported: `video_verified_ssim_input_size`
  (a picture size, 128 to 512, for the SSIM way of comparing frames:
  one of the frame matcher's four other backends, D below) and
  `video_verified_visual_verify` (the visual check, D below).

Python settings its window has no row for, and no setting here: the
last three paths typed into the main window (`last_*_path`: the window
here adds jobs by a pop-up and keeps no paths), and eight that are
either read by nothing in Python (`videodiff_error_min`, `_max`,
`auto_apply_strict`, `subtitle_target_fps`, `audio_decode_native`) or
always one value here (`analysis_mode`: VideoDiff is chosen as the
correlation method; `source_separation_device`: the GPU worker;
`ocr_engine` and `ocr_run_in_subprocess`; `time_based_bypass_subtitle_data`:
"Python behaviour kept as it is", 173).

**D. Parked by the maintainer, to come back to** (each with its notes
in "Set aside for later" below or in the kept list):

- of the two fixes found in the job: font attachments under their own
  names and without doubles is DONE (2026-12-04; kept list, 170, and
  the Done table), with one question left for a real case (which of
  two files of one font to keep: the audit now reports such a pair);
  another source's chapters under a global shift (180) is LEFT AS IT
  IS by the maintainer's word (he does not use that sync mode);
- the frame sync exclusions window; mpv as the style editor's player;
  the preview's non-square pixels and colour matrix;
- the Post-Merge switches; the debug folders' zips;
- the visual check of video-verified sync (1,152 lines);
- the frame matcher's other backends (Python has six: ISC, SSCD large,
  SSCD mixup, pHash, dHash, SSIM; two are ported, SSCD mixup and pHash,
  the two in use);
- the other audio separation models (the Roformers); the other OCR
  engines (not wanted for now);
- the questions about how things are computed: exact or fast OCR, the
  attention kernel, 32 or 64 bits in the correlation, GCC-SCOT and the
  whitened method, the separation's three oddities, VideoDiff's rework,
  the pixel-check counts, a fading PGS subtitle's end.

**E. Decided against, or nothing uses it in Python**: the batch report
file, its window and the report viewer (the main window shows a job's
result); the font manager window, the subtitle edit plan, checkpoint
selection, reading a track back from JSON, CPU frame hashing (nothing
in the Python app opens or calls them).

**F. Kept as the Python app has it, for the maintainer to decide one
day**: the 191 items of "Python behaviour kept as it is". One of them
still has no answer: whether the style editor reopened on a row should
keep the first visit's changes (fixed here; recorded as "no answer
yet").

### Set aside for later (maintainer, 2026-11-14)

The maintainer's order: get everything else ported and working together
first, so the rewrite is nearly whole, then come back to these.

- **mpv as the style editor's player** (maintainer, 2026-12-03: "wait on
  that and just leave it for now, we'll come back to it later once we
  have everything ported and rewritten"). The idea: the editor's preview
  is a video player, and mpv (its library, drawn into the window through
  OpenGL) would give it sound, smooth playback and a player's own
  handling of colours; the Python app tried mpv for it once and went to
  PyAV after trouble. What is known: mpv 0.40 and its runtime library
  are on the machine (the development files are not: `libmpv-dev`); the
  session is Wayland, so it has to be the render interface, not a window
  handed over; mpv works in times, not frame numbers (a frame is reached
  by its time from our index; one frame on is exact, one frame back is a
  precise seek); the machine's mpv decodes with the machine's FFmpeg,
  not the fork. Not known, to be tried in a small window outside the
  repository before anything is decided: that it embeds and plays with
  sound here; that a seek to a frame's time shows exactly that frame
  (against our frame reader); that stepping is exact; that a style
  change shows without a file being written. Until then the preview is
  the frame reader with libass (part 8c), without sound, as the Python
  preview is. (Aegisub, for what it is worth, is ffms2 with libass too,
  with an audio player of its own.)
- **A video whose pixels are not square, in the preview** (noticed in the
  set-up's part 8d, 2026-12-03, on a 1440 by 1080 Blu-ray episode). The
  preview shows the stored picture as it is (4:3 for that file), as the
  Python preview does; a player shows it at its display shape (16:9),
  subtitles stretched with it. To do it right: the picture scaled to its
  display shape, and libass told the pixel shape so that text is laid
  out for it.
- **A script's "YCbCr Matrix" in the preview** (found in the set-up's
  part 8c, 2026-12-03). A player converts a script's colours when the
  script says they were chosen on video of another matrix than the one
  it is shown on (a script marked TV.601 on HD video); the preview draws
  them as they are. Our FFmpeg's filter (9.x) does take the header into
  account for YUV pictures; on RGB pictures it then draws the colours
  squeezed into the TV range (16 to 235), which is why the test scripts
  say "None". To do it right: the colour through the script's matrix and
  back through the video's, before it is drawn.
- **Our FFmpeg's `subtitles` filter leaves a line out when the file has a
  line of no length** (found 2026-12-03 while the preview was checked
  against it; the maintainer's fork, 9.0.2 plus patches, as built from
  `libs/ffmpeg`). With a Dialogue line that ends when it starts (or
  before) anywhere in the file, `-vf subtitles=file.ass` does not draw
  another line that should be on screen (tried: the file's first line,
  two seconds long, with a line of no length at 3 s after it). Without
  such a line it draws exactly what `-vf ass=file.ass` draws. The `ass`
  filter is right in both our build and the machine's FFmpeg 7.1, and
  gives the same bytes in both. (The machine's 7.1 `subtitles` filter
  differs from its `ass` filter on any file, slightly, in the text's
  edges.)
  Nothing of ours uses the `subtitles` filter (the Python preview goes
  through PyAV and the machine's FFmpeg). What is planned to draw with
  it (the final audit's check of rescaled subtitles) should use the
  `ass` filter, or `media::SubtitleDrawer`. To be looked at in the
  fork: whether upstream 9.x has it too.
- **The frame sync exclusions window** (the set-up's part 7; maintainer,
  2026-12-03). What it is: behind the track settings of an ASS or SSA
  subtitle track, a window that lists the track's styles with their line
  counts; the ticked ones are left out of frame matching in
  video-verified sync and take the corrected offset alone (or, the other
  way round, only the ticked ones are frame-matched). What was found
  when it was looked at, to be decided when it is taken up again:
  - In the Python app the window reads the styles from the track's
    "original path", which for a track inside a Matroska file is that
    file: its list is then empty and nothing can be ticked (tried on a
    made file with an ASS track). It works only for an external `.ass`
    file.
  - For such an external file the queue's check then looks for a source
    named "External" among the job's sources and says "Source 'External'
    not found" every time (read in the code, not run).
  - The window's OK changes the row at once, also when the track
    settings it was opened from are then cancelled.
  - Building it so that it works means reading a track's real styles
    (the track taken out of its file first): an engine call and a
    command (`track-styles`) that the style editor's Filtering tab and
    the queue's checks need as well.
  A start was made and taken out again, kept as a patch against commit
  `7a8257e0` (the rules of the window; the call that reads a track's
  styles): `~/Desktop/Makemkv/Tests/native_port/layouts/part7_sync_exclusions_wip.patch`,
  with `probe_sync_exclusion.py` beside it (the try of the Python window).

- **The other separation models**: the Roformer in its two kinds
  (BS-Roformer, three installed models; MelBand Roformer, three), and any
  other family after them. Until then a setting that names one of them is
  answered with a warning and the pair is correlated unseparated. HTDemucs,
  the one normally used, is done.
- **The attention kernel (SDPA)**: `scaled_dot_product_attention` gives
  other last digits on torch 2.14 than on 2.12 through the GPU library's
  own kernel, and the same bytes through plain matrix products, which is
  what the separation model uses now (and what the OCR model can use). To
  be looked into properly: why the two kernel builds differ, what each path
  costs, and which one the app should settle on for separation and OCR.
- **32-bit or 64-bit floats in the correlation**: measured, 32-bit kept
  for now (open item 9).
- **GCC-SCOT and the whitened method** were meant to differ from GCC-PHAT
  and today do not ("Python behaviour kept as it is", 15).
- **VideoDiff** is to be reworked; it is ported as the Python app has it.
- **Separation, kept as the Python app does it, to be decided**: 48 kHz
  audio into a model trained on 44.1 kHz; one bad window undoing the whole
  separation; a stem's level stepping at a window's edge ("Python
  behaviour kept as it is", 20 to 22).
- **Putting models into `.config/models/`**: the folder is looked in, but
  nothing fills it yet.
- **Three things of the subtitle code that nothing in the Python app
  calls** (maintainer, 2026-11-14: "come back to those later"): the edit
  plan (`subtitles/edit_plan.py`, 874 lines: a saved list of edits to a
  track, with its own JSON form), `subtitles/checkpoint_selection.py`
  (97 lines), and reading a track back from its JSON form
  (`SubtitleData.from_json` and the `from_dict` methods). Not ported.
- **The visual check of video-verified sync** (maintainer, 2026-11-14:
  "add those to the list"): `frame_utils/visual_verify.py` (1,152 lines),
  a report that is off unless `video_verified_visual_verify` is set. It
  reads raw frames across the whole video and compares their luma; when
  the two videos differ in size it resizes with Pillow's Lanczos. Not
  ported.
- **BestSource against ffms2 on VC-1, M2TS and TS files**: no such file
  was found under the Makemkv folder. Until one is tried, ffms2 stays the
  only frame library measured on those.
- **`frame_utils/frame_hashing.py`** (398 lines, pHash and SSIM on the CPU
  with `imagehash` and Pillow): nothing in the Python app calls it. Not
  ported.
- **How the OCR model is run: exact or fast** (maintainer, 2026-11-28:
  "we'll come back to later", once it is understood how and why the two
  differ and whether one is more correct). The worker runs the model the
  repeatable way (plain attention, kernel tuning off); the Python app
  runs it with the GPU library's fused attention kernel and tuning on,
  which is faster (0.33 s against 0.45 s a DVD subtitle, 0.74 s against
  1.29 s a 1080p one) and gave the same words on 60 real subtitles with
  2 of 77 boxes off by a pixel or two ("Open items", 7; the notes of
  6f's first part). Only the engine in use (`paddleocr-vl-native`) is
  ported; the other three are not wanted for now.
- **The pixel-check counts are only kept when debug output is on**
  (maintainer, 2026-11-28: "add to the list to come back to"). With
  `ocr_debug_output` off, the OCR report, the track's record and the
  job's final audit get zeros for clean, empty, nothing read, outside
  and bleed, and the log has no "Verification" line ("Python behaviour
  kept as it is", 75). Ported as the Python app has it.
- **The end of a PGS subtitle that fades** (maintainer, 2026-11-28: "add
  it to the list for later to look at"): the end is taken from the next
  display set even when that set is only a palette update, so the end is
  where the fade begins ("Python behaviour kept as it is", 64). Ported as
  the Python app has it.

### Not done, and known gaps in the skeleton

(Gone through on 2026-12-05. What this section said of the job, the
folders, the settings and the windows while they were being built is
done and is in the Done table; what is not built is in "Where it
stands now". What is left here is about the build and the tools.)

- **torch 2.14.1 is installed** at `/opt/libtorch/2.14.1+rocm7.2/` by
  `./build.sh torch` (checksum check, unpack, load test).
- **`./build.sh format` is run on every part; `./build.sh lint`
  (clang-tidy) has not been run over the tree.**
- **The crash handler is only active in release builds** (the debug
  build keeps the sanitizer's own report), so `./build.sh test` does
  not exercise it; its test runs only against a release build.
  `./build.sh` has no one-step "test the release build".
- **The sanitizer's report in a debug build of the window** is written
  to the captured terminal stream as the program dies. Not tested: no
  test makes the window fail a sanitizer check on purpose.
- **The GPU memory cap** is torch's own allocator setting
  (`gpu.memory_share`, by default 0.75 of the card), handed to the
  worker with every task.
- **The main window**: the queue is not kept between runs of the app.
- **Our FFmpeg against the fork's own build** (the FFmpeg the Python
  app is run with). Ours has SoXR, iconv, libass with its font
  libraries, and Rubberband 4.0.0 (for the drift corrections, which
  are not built: used by nothing yet). Only in the fork's: libdvdnav /
  libdvdread (a DVD read as a disc: not this app's), bzip2 and LZMA
  (FFmpeg uses them for a bzip2-compressed Matroska track and in its
  TIFF decoder: no use here).
- **The settings window**: no status line under the tool paths (the
  Python window has one under its FFmpeg folder); the two buttons of
  "Where it stands now", 8.

### Ported and matched

How a ported piece is checked: a script under `tests/reference/` runs the
frozen Python app on a set of inputs and writes the inputs and the Python
app's outputs to `tests/data/`. That file is committed. The test then feeds
each input to the native code and requires the same output. The tests need
neither Python's app nor its environment; only regenerating a reference does.

| Piece | Python | Native | Cases | Result |
|---|---|---|---|---|
| mkvmerge options | `vsg_core/mux/options_builder.py` | `src/mux/options.cpp` | 344 plans: 44 written by hand (every delay rule, exact halves, blank and odd track names, missing file) and 300 random | tokens identical, options file byte-identical, per-track delay records identical; the 12 plans the Python app refuses are refused with the same message |
| Python's text and number rules | `round`, `str.strip / split / splitlines`, `bytes.decode(errors="replace")`, `shlex.quote`, `int`, `pathlib`, `int / int` | `src/base/pytext.cpp` | 6,215 inputs (with `repr()` of a str and of a float, `round(x, n)`, and `sum()` of floats) | every answer identical (the first run found 33 that were not: `int()` with spaces around the number, and `pathlib` on an empty folder, `/` and `.`) |
| Tool runner | `vsg_core/io/runner.py` (`CommandRunner.run`, text mode) | `src/media/run_tool.cpp` | 135 runs: 13 kinds of output (progress, carriage returns, odd line endings, bad bytes, 70,000-character lines, none) under 5 log settings, exit 0 and 3, plus stderr ordering, signals, quoting | log lines and returned text identical |
| Track reading | `get_stream_info_with_delays` | `src/media/mkv_info.cpp` | 12 mkvmerge outputs, with every rounding case of the container delay for audio, video and subtitles | tracks, delays and log lines identical |
| Extraction | `extract_tracks`, `extract_attachments` | `src/mux/extract.cpp` | 20 scenarios against stand-in tools: every codec's extension, chosen tracks, each kind of failure with its full report, A_MS/ACM through ffmpeg, font detection | returned records, log lines, the failure reports word for word, and the files written (names and sizes) identical |
| Track list for the selection dialog | `get_track_info_for_dialog`, `_build_track_description` | `src/media/track_list.cpp` | 135 cases, 691 descriptions: every codec name, each video and audio detail with its odd values, PCM formats, ffprobe and mkvmerge failing, 120 random files | records, descriptions and log lines identical |
| Sample arithmetic and edit plan | `audio_processing/samples.py`, `types.py`, the tag text of `finisher.py` | `src/audio/samples.cpp`, `edit_plan.cpp` | 9,029 cases: 489 delays in ms (exact halves of a nanosecond, both signs), 1,692 times at 26 sample rates (one nanosecond either side of every exact half sample, times past 64 bits when multiplied), 510 plans of which 222 are refused (each reason reached from many places), 3,293 output lengths, 474 sets of tags, 30 runs of the command | every number, plan text, tag and refusal message identical; the leftover of a delay identical to the last bit of the float |
| mkvmerge's packet rules | `audio_processing/frames.py` | `src/audio/frames.cpp` | 50,683 cases from 611 crafted streams: each stream whole, through the other families' parsers, cut short (16 of them at every length) and with bytes overwritten at random; 164 header bytes put through all 256 values (every sample rate, frame size, frame type, substream, block count and sync word of each codec); the AC-3 header alone at 689 places | rate, every unit's position, size, samples and entry flag, and every problem word for word identical |
| Dialogue normalisation removal | `audio_processing/dialnorm.py` | `src/audio/dialnorm.cpp` | 1,251 cases: 88 CRCs of plain bytes; 1,163 frames, each for its CRCs, where dialnorm sits and which bytes the edit changes: every channel mode with each optional header field present and absent, every level, every bsid, every frame length from 8 to 69 bytes, wrong stored CRCs, frames cut short, bytes overwritten at random, and 8 frames whose new CRC2 would read as a sync word | CRCs, positions and every changed byte identical; refusals word for word |
| Ogg Opus | `audio_processing/ogg_opus.py` | `src/audio/ogg_opus.cpp` | 8,293 cases from 30 crafted files: 6,180 reads (each file whole, cut at every length, bytes overwritten at random; packets sharing pages, packets running over pages, chained streams, missing headers, odd granules), 268 writes (ranges of packets, pre-skips in and out of range, packets of 254 to 70,000 bytes), every first byte of an Opus packet with seven tails, 52 checksums | streams, written files, sample counts and refusals identical |
| Passthrough cuts | `audio_processing/passthrough.py` | `src/audio/passthrough.cpp` | 7,280 cases: 1,505 plans over made-up packet maps and 1,476 over sample counts (delays and video ends on and one nanosecond either side of unit boundaries, half milliseconds, tracks long enough to pass 64 bits); 1,144 WAV headers read (cut short, bytes overwritten, RF64 sizes past 4 GB) and 48 written; 2,404 whole cuts of 44 crafted files (every kind, files written and files left alone, refused files); 671 checks of a written file spoiled afterwards; 32 codec ids | plans, layouts, headers, everything a cut reports, the written file (length and checksum) and every refusal word for word identical |
| FLAC finisher | `audio_processing/encoder.py`, `verify.py`, `finisher.py`, `CommandRunner.stream_binary` | `src/audio/flac_encode.cpp`, `flac_verify.cpp`, `finisher.cpp`, `src/media/stream_tool.cpp` | 1,255 cases: 239 answers from ffprobe (as it writes them and odd ones), 192 filter graphs with their whole ffmpeg command, 428 scans of a decoded source (lengths and the SHA-256 the output must have; sources that end early, inside a take, inside a sample), 73 FLAC headers, 36 MD5 inputs, 12 failed tool runs (log lines and error), 204 layout answers, and 71 whole finisher runs against stand-in ffmpeg and ffprobe programs with every stage failing in turn | formats, graphs, commands, sums, problems and errors word for word identical |
| Delay selection | `analysis/delay_selection.py` | `src/analysis/delay_selection.cpp` | 2,040 cases over 204 made-up runs (one delay with noise, a delay between two whole milliseconds, steps with a short or long first stretch, noise, outliers, too few accepted windows, ties), each in all five modes and one unknown mode with varied settings, plus the first-stable search alone with the early share overridden | the rounded delay, the raw delay to the last bit, the method, the counts and every log line identical |
| The logic around a run | `analysis/track_selection.py`, `container_delays.py`, `global_shift.py`, language codes and stream choice of `correlation/decode.py` | `src/analysis/tracks.cpp`, `global_shift.cpp` | 2,723 cases over 77 mkvmerge answers (no audio, no video, several of each, every codec id, odd channel counts, names with quotes, delays on video and audio): 770 track choices, 385 stream choices, 154 container delay readings, 924 lookups of the track really used, 231 global shifts with the delays after them, 200 delay chains, 59 language codes | every value and every log line identical |
| Band-pass filter | `correlation/filtering.py` (`apply_bandpass`), which is `scipy.signal.butter` and `lfilter` | `src/analysis/filtering.cpp` | 485 cases: coefficients for 436 settings (orders 0 to 20, five sample rates, random band edges, edges next to 0 and to Nyquist) and scipy's 15 kinds of refused input; 20 filtered signals; 14 runs of the Python app's own function with its log | coefficients equal to the exact design to the last bit; filtered samples identical (SHA-256); refusals and log lines word for word |
| Low-pass filter | `correlation/filtering.py` (`apply_lowpass`), which is `scipy.signal.firwin` and `lfilter` | `src/analysis/filtering.cpp` | 194 cases: taps for 163 settings (1 to 513 taps, cutoffs next to 0 and to Nyquist) and scipy's refusals; 9 filtered signals, 2 of them crafted so that the order of a sum shows; 15 runs of the Python app's own function with its log | taps equal to the exact design to the last bit; filtered samples identical; refusals and log lines word for word |
| Audio decode | `correlation/decode.py` (`decode_audio`), `CommandRunner.run` with binary output | `src/analysis/decode.cpp`, `src/media/stream_tool.cpp` | 142 cases: ffmpeg's arguments for 4 decodes; 128 byte strings as ffmpeg's output (whole and part samples, text, silence, random bytes), fed to the native code in pieces of odd sizes; 10 tool runs for the runner's log. And `vsg decode` on a real file against ffmpeg run directly | samples (SHA-256), counts and every log line identical |
| GPU correlation: all six methods | `correlation/gpu_correlation.py` (`bandpass_mask`, `extract_peak`, `scc_confidence`, `psr_confidence`, `extract_peak_feature`), `methods/` (`gcc_phat`, `scc`, `gcc_scot`, `gcc_whiten`, `onset`, `spectrogram`), `gpu_backend.py`'s two torchaudio transforms (torchaudio 2.11: `functional.spectrogram`, `melscale_fbanks`) | `src/gpu/correlate.cpp` | 545 windows of made-up signals in 7 requests (windows of 1,000 to 480,000 samples, 44.1 and 48 kHz, peak fit on and off): a copy later and earlier, a faint copy under noise at a ladder of levels, a copy with an echo at six distances, unrelated noise, the same signal, silence, a constant, a repeating wave, very quiet, clipped, inverted, a sample that is not a number or infinite. The two feature methods on the 379 windows long enough for them; on the shorter ones they raise in Python and the worker fails. Reference made by the Python app on the GPU (torch 2.12.1, Radeon RX 7900 GRE). Needs the GPU; skipped without one | every delay and confidence the same 64-bit value |
| The correlation run over a file | `correlation/dense.py` (`run_dense_correlation`, `_rms_db`; not its summary), `dense_runner.py`, `run.py` | `src/analysis/dense.cpp` | 154 runs with the methods' `find_delay` and the clock scripted (6,660 windows): every method by name and names that are none, several methods at once in every mix, silence in either signal, lengths around one window, scan ranges, windows and hops whose sample count is an exact half, delays on an exact half, confidences on the threshold and not a number, the progress line. 963 windows for the level and the silence check | results (every value's bits), the method chosen, every log line identical; the silence check as described under "Piece 5d" |
| numpy's sums | `numpy.sum` (64 and 32 bit), `mean`, `median`, `std` | `src/base/npmath.cpp` | 90 lists of 0 to 1,337 values | every bit identical |
| The filter by settings | `_apply_filtering` in `orchestrator/steps/analysis_step.py` | `src/analysis/filtering.cpp` (`apply_filtering`) | 12 settings: each filter, switched off, names that are none, a refusal of each | samples (the exact design's) and log lines identical |
| Groups of delays | scikit-learn's `DBSCAN(eps, min_samples).fit(...).labels_` on one column, as `dense.py` and `drift_detection.py` call it | `src/analysis/dbscan.cpp` | 182 sets of 0 to 200 values: one to four levels with noise, delays as whole samples, values eps apart to the last digit | labels identical by the plain rule; scikit-learn's own answer is another on 2 sets (see "Differences on purpose") |
| The summary of a pass | `_log_dense_summary`, `_classify_result`, `_log_cluster_analysis`, `_fmt_time` in `correlation/dense.py` | `src/analysis/dense_summary.cpp` | 140 summaries (2,614 lines) of described runs: one delay, steps of several sizes, levels closer than and just past the grouping distance, noise, drift, too few windows, nothing matched, files of hours; and inside the 154 whole-run cases of `dense.json` | every line identical |
| Python's exact statistics | `statistics.mean`, `statistics.stdev` | `src/base/pystats.cpp` | 129 lists: delays, whole samples in ms, values from 1e-323 to 1e308 mixed, cancelling sums, the smallest floats | every bit identical |
| Drift and stepping diagnosis | `drift_detection.py` (`diagnose_audio_issue` and what it calls) | `src/analysis/diagnosis.cpp` | 526 diagnoses: every correction mode, quality mode and fallback, the frame rates around 25, lossy and lossless codecs, drifts at rates around each threshold, 14 clearly stepped runs under 19 settings each | kind, every log line, every group, check and noise point identical; the slope as described under "Differences on purpose" |
| Sync stability | `sync_stability.py` | `src/analysis/sync_stability.cpp` | 465 checks: off, too few windows, the run as a whole, stepped runs group by group, both outlier modes, thresholds of 0 and below | the record and every log line identical |
| VideoDiff after the frames are read | `videodiff.py` (`_compute_dhash`, `_match_frames`, `_ransac_offset`, `_detect_speed_drift`, `_compute_confidence`, `run_native_videodiff`) | `src/analysis/videodiff.cpp` | 246 frames for the fingerprint (noise, blocks, smooth slopes, flat); 14 pairs of fingerprint lists for the matching; 83 whole analyses with the frame reading replaced by described fingerprints: shifts both ways, bits turned over, unrelated frames, still pictures, two offsets in one file, different speeds, exactly the counts and shares each confidence asks for, every error; 30 answers of ffprobe for the frame rate | results (every bit), logs and error texts identical to the Python app with numpy's sort made stable |
| numpy's random whole numbers | `numpy.random.default_rng(seed).integers(0, n)` | `src/base/nprandom.cpp` | 162 sequences (12,960 numbers): 9 seeds from 0 to 2^64 - 1, 18 ranges from 1 to 2^63 - 1, among them ranges where a quarter to a half of the draws are thrown away | every number identical |
| Python's number reading | `float()`, `int()` with digits of any script, `str.isdigit()`, `str.splitlines()`, `str.lower()` compared with ASCII | `src/base/pytext.cpp`, digit tables in `src/base/pytables.inc` generated from Python 3.13.5 (Unicode 15.1) by `tests/reference/gen_pytables.py` | 1,585 cases (`tests/data/pytext_numbers.json`): 394 strings for `float()`, the digit value and `isdigit()` of every character | every answer identical |
| Text encodings (not a port: the Encoding Standard, with a browser as the reference) | https://encoding.spec.whatwg.org/ : the decoders for the 38 encodings it names (UTF-8, UTF-16LE/BE, gb18030 and GBK, Big5, EUC-JP, ISO-2022-JP, Shift_JIS, EUC-KR and 28 single-byte ones), and the 228 names they go by | `src/base/encoding.cpp`, written from the standard's text; tables built from `libs/encoding` by `mk/gen_encoding_tables.cpp` | 100 cases (`tests/data/encoding.json`, made in Chrome 156 by `tests/reference/gen_encoding.js`): in each encoding every single byte and every pair of bytes, and 20,000 random byte strings; every four-byte sequence of gb18030; every three-byte sequence of EUC-JP; every pair of bytes after each ISO-2022-JP escape (327,674 texts); 21 single texts (the four places where the browser leaves the standard's text, and ISO-2022-JP escape sequences in a row); all 228 names in every spelling | every sweep's digest identical; in the four places the standard's text is followed (see "Piece 6a") |
| A video's frame index | what the Python app gets from VapourSynth's ffms2 plugin in `frame_utils/frame_table.py` (`build_frame_table`) and `video_reader.py` (the index file's name) | `src/media/frame_index.cpp`, ffms2 itself through its C interface (`libs/ffms2`) | in the suite: six clips made by our ffmpeg (MPEG-2 and MPEG-4, with B-frames, in Matroska, MP4 and MPEG-TS, at 24000/1001, 30000/1001 and 25), the truth being each file's own packets as ffprobe lists them; an index used again, a file that is no index, another video's index, a file without video, a folder that is not there; 48 index names. Outside the suite: 10 real files against the Python app's plugin (a WEB episode, two Blu-ray, two DVD, a 480p encode, four short ones) | every frame's time the packets' own; the timecodes byte for byte the Python app's on all 240,746 frames; the same names |
| Frame grids and rounding | `frame_utils/frame_clock.py`, `frame_table.py` (`FrameTable`, `FrameShift`, `frame_at`, `check_timeline`, `parse_timecodes_v2`), `surgical_rounding.py`, `frame_grids.py` (`matched_frame_range`, the notes of `source1_frame_table`, `format_clock`) | `src/subtitles/frame_grid.cpp`, `surgical_rounding.cpp`; `src/base/pystats.cpp` (`fsum`, `fmean`, `median`) | 1,444 cases (`tests/data/frame_timing.json`). 39 timelines made by the rules real files follow: constant rates kept in whole milliseconds (a half rounded up, or cut), times to a hundredth of a millisecond, soft telecine, a start at 66 and 83 ms, holes, a last frame stamped late, a clock that creeps, a jump of 2 and 5 ms, 2 and 3 frames, times given out of order, and five that are no frame list. 11 clocks. Each asked about 300 times around its frames (on them, half a millisecond and a hundredth off, cut, rounded, between, before the first, past the last, where the next frame would be). 266 frame shifts (13 offsets from -500 to 500 frames, an end before, inside and past the frames or none, frame by frame or not, tables and clocks on either side: 76,496 times moved), 32 rounding runs (12 grids and 4 clocks at both precisions: 12,412 single times, 6,978 lines), 900 matches of two timelines (every reason to refuse, tails, creep), 18 timecode files, 123 lists through the exact sum | every answer identical: every float bit for bit, every log line |
| A video's pictures as RGB | `sync_mode_plugins/video_verified/sliding_core.py` (`open_clip`, and the `_AbsoluteTime` it reads): VapourSynth's ffms2 plugin, then `resize.Bicubic(format=vs.RGB24, matrix_in_s="170m")` | `src/media/frames.cpp`: ffms2 itself as the plugin calls it (`libs/ffms2/src/vapoursynth/vapoursource4.cpp`), zimg (`libs/zimg`) as VapourSynth R73's `vsresize.cpp` calls it | 104 videos made by our ffmpeg (`tests/data/frames.json`): 12 matrices marked or not, at three sizes, three of them also with the transfer or primaries they need; limited, full and unmarked range, MJPEG's full range; four chroma positions; transfer and primaries marked; 8 to 16 bits; 4:2:0, 4:2:2, 4:4:4, 4:4:0, 4:1:1, 4:1:0; with alpha; grey; planar and packed RGB; RGB and grey marked limited range; grey with alpha (which ffms2 turns into 4:2:0); odd sizes, 2x2; frames marked interlaced, top or bottom first, in MPEG-2 and FFV1; Matroska, MP4, MPEG-TS; B-frames; holes; a late start. Each video's frames in order, backwards, anywhere, and two that are not there. Outside the suite: six real files (WEB, two Blu-ray, a 480p encode, a DVD, 10-bit HEVC), 142 frames each | all 2,536 frames' RGB bytes, times and markings identical; the same 376 refusals (seven videos whose markings zimg will not convert, and frames that are not there); all 852 real frames identical |
| The frame matcher of video-verified sync | `sync_mode_plugins/video_verified/sliding_matcher.py` (`calculate_sliding_offset`, the report), `sliding_core.py` (`probe_timeline_integrity`, `cosine_slide`, `compute_gradient`), `preprocessing.py` (the cross-check in `_calculate_offset_for_method`, the sources skipped in `run_per_source_preprocessing`) | `src/analysis/frame_match.cpp` | 134 pairs of made-up videos (`tests/data/frame_match.json`): shifts either way, noise up to unrelated pictures, places that disagree (ties, exactly 6, 7, 8 and 9 of 10), still pictures, 0 to 30 places, windows and slides of 0 to 5 s, five rates and rates 0.1 %, 1 % and just over 1 % apart, videos too short for a window, first frames at different times (whole, half and one and a half frames), times in whole milliseconds, holes in either timeline, times that cannot be read, a report asked for, a video that does not open, a model that is missing or does not load, places that fail; 30 seeded. The parts alone: 67 timelines checked, 62 pairs of descriptor windows (1 to 1,024 numbers a frame, 1 to 257 frames, rows of zeros, rows of unlike length, pairs exactly at the 0.5 threshold), 126 peaks, 20 cross-checks, 54 codec and content pairs | all identical: delays, every field of the result, 62 HIGH / 23 MEDIUM / 37 LOW and 12 fallbacks, the log, the reports |
| Frame descriptors (pHash, SSCD mixup) | `sync_mode_plugins/video_verified/backends/phash.py` (`_dct_ii_matrix`, `load`, `_extract_descriptors`), `sscd_mixup.py` (`load`, `_extract_features`), run on the GPU with torch 2.12.1 | `src/gpu/describe.cpp` (torch 2.14.1), fed by `src/media/frames` | 21 videos made by our ffmpeg (`tests/data/frame_descriptors.json`): test cards from 16x16 to 1920x1080, wide, tall and square, 8 and 10 bit, a fractal, colour bars, a cellular pattern, noise, flat black, white, grey and red, frames marked interlaced; 85 calls as the matcher makes them (frames in a row, a batch size): both backends on every video, batches of 1 to 64, windows inside a video, a single frame, pHash sizes 4 to 64. Outside the suite: 100 frames in a row at two places of four real files (two 1080p, a 10-bit 1440x1080, a 480p), both backends | all 2,015 descriptors the same bytes; all 1,600 real ones too |
| Video-verified sync's measurement, whole | `preprocessing.py` (`_calculate_offset_for_method`, `_run_sliding` without its subprocess) down through `sliding_matcher.py`, the backends and `open_clip`, run for real | `Engine::video_verify` (`src/engine/engine.cpp`) over `src/media/frames`, `GpuSession` and `vsg-gpu describe-session`, `src/analysis/frame_match` | 20 pairs from 12 videos made by our ffmpeg (`tests/data/video_verify.json`): the same video, either one starting later, a lossy target, a larger target, a 10-bit source, a late first frame, a hole in either timeline, another rate, 30-frame videos, unrelated pictures; SSCD with pHash as the check, each alone, pHash first; batches of 7, a hash of 8, 9 places; with a report | everything but the seconds a run took: 19 matches (HIGH, MEDIUM and LOW) and one fallback identical, 15 cross-checks, 2,645 log lines, the report |
| The frame audit | `frame_utils/frame_audit.py` (`run_frame_audit`, `write_audit_report`), and the summary lines logged after it in `sync_dispatcher.py` and `video_verified/plugin.py` | `src/subtitles/frame_audit.cpp` | 38 cases (`tests/data/frame_audit.json`): seven real-time grids and three constant-rate ones under each rounding mode, lines on, just off and between frames, comments, times before 0, lines of no length and backwards ones, text of 40 and 41 characters, with line breaks, in Japanese; no lines, only comments, nothing to report, an unknown mode, exact halves; job names with spaces, brackets, slashes, Japanese | all identical, the reports byte for byte |
| VobSub and PGS tracks read into pictures and times | `ocr/parsers/base.py`, `vobsub.py` with `raw_vobsub.py` (the form the app uses: `detect_parser(raw=True)`), `pgs.py` | `src/subtitles/vobsub.cpp`, `pgs.cpp`, `image_subs.cpp` | 56 tracks written byte by byte by `tests/reference/gen_image_subs.py` (`tests/data/image_subs/`, 48 KiB): every run-length code of both formats, rows ending mid-byte, control sequences in chains and loops, a second area command, pictures on, over and beyond the frame, colours and alphas, every end-time rule, packets with stuffing, padding and other streams, an index with odd lines, other scripts' digits and bad bytes; display sets with one and two objects, forced, cropped, in pieces, incomplete, kept across sets and forgotten at an epoch start, palette updates, sets at one time, rubbish between segments, files cut short, files that are not there. Outside the suite: 30 VobSub and 30 PGS tracks from the OCR test sets | all identical: descriptions, warnings and errors, 159 subtitles; all 12,417 real subtitles |
| An image track moved by a delay, and where it lands | `operations/bitmap_audit.py`, `vobsub_timing.py`, `pgs_timing.py` | `src/subtitles/bitmap_audit.cpp`, `vobsub_timing.cpp`, `pgs_timing.cpp` | `tests/reference/gen_bitmap_timing.py`: the tracks of `tests/data/image_subs/` and index texts made for the shifter (blank lines, "delay:" lines, odd spacing, CRLF, Latin-1 spaces, entries out of order, nothing at all), .sup data with decode times, times at the top of the 32 bits, short and palette-update segments; 17 delays (whole, fractional, a hair off a whole, negative past the first entries); no frame mapping and 13 mappings (verified frame offset, whole-frame delay with and without the exact rate, a delay from the audio; real-time grids with fine times, a late start, holes, a short target; the constant-rate formula); dropping on and off. Outside the suite: 15 VobSub and 15 PGS tracks from the OCR test sets, 12 delay and mapping combinations each, on a three-hour film grid and an NTSC one | all identical: 1,117 cases, 4,469 audited starts and ends; all 360 real runs (127,880 starts and ends audited) |
| The OCR model: a picture to the model's answer | `ocr/vlm_backends/paddleocr_vl_torch.py` (engine `paddleocr-vl-native`), `annotator.py` (`rgba_to_rgb_on_black`), and transformers 5.17's `paddleocr_vl` model and image processor and the tokenizers package's BPE as `tokenizer.json` sets it up | `src/gpu/paddle_ocr.cpp` | `tests/reference/gen_ocr_model.py` (needs the GPU and the model): 21 full frames with text drawn on them, stored in the reference file: DVD, PAL, 720p and 1080p frames, one already on the model's grid, one under the lower size limit, one under 28 pixels high, one under 28 wide, a very wide one, odd sides; one and many lines, an empty frame, dots only, half-solid colour, letters outside ASCII, an answer of 486 tokens; both prompts. 20 token lists for the decoder (other scripts, byte runs that are and are not UTF-8, position and special tokens, numbers no piece has). Outside the suite: the first 40 subtitles of a VobSub track and 20 of a PGS track | all identical: the picture on black, the resized picture, the model's input numbers, the projector's output, the first step's scores (SHA-256 of the bytes), the prompt's and the answer's token ids, the text; all 60 real subtitles token for token |
| A subtitle picture read: lines, pixel check, grouping, results | `ocr/pipeline.py` (`_process_subtitles_vlm`: steps 1 to 3.5 and 6, `_can_group`, `_group_lines`, `_group_lines_pgs`, `_extract_line_dominant_color`), `vlm_backends/paddleocr_vl.py` (`_parse_spotting_output`), what `paddleocr_vl_torch.py` does to the model's text | `src/ocr/spotting.cpp`, `reading.cpp` | `tests/reference/gen_ocr_reading.py` runs the pipeline's own method on pictures of rectangles, with the model's answers written out and handed to the app's backend class in place of the network's output, and a stand-in of three rules for the fix-ups (no GPU, no model): 37 DVD subtitles and 13 Blu-ray ones written for the rules (every outcome of the pixel check, every reason a group stops, boxes missing, out of order, at and past the edges, inside out, answers with odd text and marks, the second question answering, not answering and failing, objects of every zone, colours kept by zone), each Blu-ray one under three colour settings; 180 seeded random subtitles at four frame sizes | all identical: 256 subtitles (check, lines, groups with confidence bit for bit and reasons, objects' zones), 414 results with every field, the counts, every call of the fix-ups |
| OCR results into a track, and the OCR records of a track | `ocr/output.py` (`create_subtitle_data_from_ocr`, `_fit_tag`, `_merge_consecutive_duplicate_events`), `ocr/line_fit.py` (`text_width`, `box_scale_percent`), `subtitles/data.py` (`OCREventData`, `OCRMetadata` and their place in `to_dict`) | `src/ocr/output.cpp`, `src/subtitles/data.h`, `json_form.cpp` | `tests/reference/gen_ocr_output.py`: every kind of result (bottom, top, positioned, coloured, no zone, empty text, fixes and unknown words adding up), repeats (a sign under changing dialogue, gaps at 200 ms and past it, the search's two-second stop, one picture's two lines, styles and texts that differ, positions 3 and 4 pixels apart, positioned against not, tags typed in the text, colours), positioned lines sized by a made font's widths (wider, narrower and exactly as wide as the box, the frame's and the margins' limits, a character the font lacks, two lines, an empty text, a box of no width, two font sizes, no font), and 8 seeded random tracks | all identical: 26 cases, the track's JSON form as text and its ASS file byte for byte |
| A font file's widths and names; the file of a font by its name | `ocr/line_fit.py` (`load_font_widths`, `_height_units`, `find_font_file`), `font_manager.py` (`FontInfo`, `FontScanner.scan`), and what they call in fontTools (the table directory, `cmap`, `hmtx`, `hhea`, `maxp`, `OS/2`, `name`, and the checks it makes on `post` before giving widths) | `src/subtitles/font_file.cpp` | `tests/reference/gen_font_files.py` makes 77 small fonts with fontTools (`tests/data/fonts/`, 197 KiB): TrueType, CFF, collections (named .ttc, named .ttf, a damaged member), every OS/2 version and every way the height is found, character maps of formats 0, 4, 6, 12 and 13 in every order of preference, a character with no glyph, 20 ways names are stored (Mac Roman with every byte, UTF-16 with its three repairs, twice-encoded, half surrogates, empty, missing), and 24 damaged files (cut short at four places, tables of the wrong size, counts that overrun). Outside the suite: every font file of the app's fonts folder and of /usr/share/fonts | all identical: 74 fonts' names and widths; 9 names looked for in a folder; all 2,827 real files (2,824 give widths, the same 3 do not) |
| Python's `str.lower()`; XML as ElementTree reads it; the spell checker as pyenchant drives it | `str.lower()`; `xml.etree.ElementTree` (`parse`, `find`, `findall`, `iter`, `get`, `text`) as the OCR code uses it; pyenchant (`Dict`, `check`, `add_to_session`, `suggest`, `dict_exists`) | `src/base/pytext.cpp` (tables from `gen_pytables.py`), `src/ocr/xml.cpp` (since J7 `src/base/xml.cpp`), `spell.cpp` | `gen_pytext_lower.py`: every character on its own, and 632 texts around the capital sigma's two lower cases and the one character that becomes two. `gen_ocr_tools.py`: 40 documents (Subtitle Edit's kinds of list, entities, CDATA, comments, namespaces, four encodings, text before and after children, 18 faults) and this machine's enchant in English and German (known, not known, added for the session, suggestions, twelve language tags) | all identical; the spell-check part only on a machine with the dictionaries the reference was made with (it is skipped elsewhere) |
| The OCR folder read; which words are known, protected, good fix results | `ocr/dictionaries.py` (the reading half), `ocr/subtitle_edit.py` (`SubtitleEditParser`, `SEDictionaries`, `load_se_config`), `ocr/word_lists.py` | `src/ocr/dictionaries.cpp`, `subtitle_edit.cpp`, `word_lists.cpp`, `text_files.cpp` | `tests/reference/gen_ocr_dicts.py` writes six folders (`tests/data/ocr_dicts/`, 39 KiB): a usual one (every kind of rule and list, sections under two element names, lines without a `from`, names with a blacklist, words nested and empty, byte order marks, mixed line ends), one with its own `ocr_config.json` (lists off, reordered, renamed, twice, without a file, with files of no known kind, settings written as numbers and texts), one whose every file is broken (cut JSON, XML that is not well-formed, lists that are not UTF-8 at the end and in the middle), two with odd JSON, an empty one. Outside the suite: a copy of the deployed app's `.config/ocr` | all identical: the rules, the words, the files made, Subtitle Edit's files by kind and all they hold, the lists with settings and words, 63 words' answers and the counts; the answers with the machine's spell checker only where its dictionaries are the reference's |
| The OCR dictionary editor's rules: the folder's files changed, what the tabs show | `ocr/dictionaries.py` (the changing half: `add_replacement`, `remove_replacement`, `update_replacement`, `save_replacements`, `import_replacements`, `export_replacements`, `add_user_word`, `remove_user_word`, `add_name`, `remove_name`, `import_wordlist`, `export_wordlist`, `_save_wordlist`, `_backup_file`), `ocr/subtitle_edit.py` (`save_se_config`), `ocr/word_lists.py` (`save_config`, `reorder_word_list`, `update_word_list_config`, `get_word_lists`), and of `vsg_qt/ocr_dictionary_dialog/ui.py` what its `ReplacementsTab`, `WordListTab`, `SubtitleEditTab` and `WordListsConfigTab` do with them | `src/ocr/dict_edit.cpp` (and `load_list_words` of `word_lists.cpp`) | `tests/reference/gen_ocr_dict_edit.py` runs the Python window itself off screen: 30 folders, 154 steps, 15 kinds of step, every message box and every changed file recorded (`tests/data/ocr_dict_edit.json`, 2.1 MiB). `tests/test_ocr_dict_edit.py` requires the same of the native rules after the opening and after every step: files byte for byte, messages, the tabs' rows and lines |
| The romaji list: kana in Latin letters, JMdict read, the list built, the Romaji tab's lines | `ocr/romaji_dictionary.py` (`KanaToRomaji`, `JMdictParser.parse_file`, `RomajiDictionary.save`, `load`, `get_stats`, `build_dictionary`, `_get_common_particles`; not `download_jmdict`), `gzip.open` and `xml.etree.ElementTree.iterparse` as it uses them, and `RomajiTab._load_data` of `vsg_qt/ocr_dictionary_dialog/ui.py` | `src/ocr/romaji.cpp` (its tables: `romaji_tables.inc`), `src/base/xml.cpp` (`XmlStream`), `src/base/zip.cpp` (`read_gzip`) | `tests/reference/gen_romaji.py` writes the tables from the Python module and `tests/data/romaji.json` (300 KiB): 4,180 texts, 18 builds, 15 folders shown by the Python tab; a made JMdict of 20,500 entries is written from two numbers by `romaji_samples.py` on both sides. `tests/test_romaji.py` requires the same; and a copy of the real JMdict file gives the same list byte for byte |
| Regular expressions written for Python; the fix-ups | `re` and the package `regex` (`compile`, `search`, `match`, `finditer`, `sub`, `re.escape`); `ocr/postprocess.py`; `ocr/subtitle_edit.py` (`SubtitleEditCorrector`, `WordSplitter`); `str.isalpha()`, `isupper()`, `isspace()` | `src/ocr/pyregex.cpp` (its tables: `pyregex_tables.inc`), `postprocess.cpp`, `se_corrector.cpp`; `src/base/pytext.cpp` | `tests/reference/gen_pyregex_tables.py` makes the tables from the two modules themselves: the `regex` package's \w, \d and \s, and for both which characters a character matches with case ignored (every character that has to do with case tried against every other). `gen_pyregex.py` writes `tests/data/pyregex.json` (620 KiB): 657 patterns in `re` and in `regex`. 496 are run on 78 texts (every match's place, `search`, `match`, the text with a replacement put in: 38,688 comparisons, kept as digests); 103 are ones Python refuses; 58 are marked "not carried over". 176 patterns one character wide are compared on every character there is: \w, \d, \s and their opposites, lists holding them, ignored case over ranges, all 36 general categories by \p, \P and in a negated list. Both modules' case pairs (2,990 and 3,094). `gen_ocr_fixups.py` writes four folders (`tests/data/ocr_fixups/`) and `ocr_fixups.json` (169 KiB): 18 runs (each setting on and off; without a spell checker and with this machine's), 91 lines for the main folder: every kind of rule, rules that are never applied, rules that cannot be used, replacements Python refuses, garbage at each of its limits, a confidence exactly at the threshold. `tests/test_pyregex.py` (6) and `tests/test_ocr_fixups.py` (4). Real data (`fixups_real.py`): a copy of the app's own OCR folder, 8,267 lines (180 of real OCR text, the rest made from each of Subtitle Edit's 4,318 rules), without and with the spell checker: every line identical |
| The OCR report and the debug folder | `ocr/report.py`, `ocr/debug.py`, `ocr/annotator.py` (`annotate_image`, `rgba_to_rgb_on_black`), and in `ocr/pipeline.py` `_draw_region_debug` and every call of the report and the debugger in `_process_subtitles_vlm` | `src/ocr/report.cpp`, `debug.cpp`, `record.cpp`, `annotate.cpp`, `png.cpp`; `src/base/pyjson.h` | `tests/reference/gen_ocr_debug.py` runs the Python pipeline as `gen_ocr_reading.py` does (the same stand-ins for the model and the fix-ups) on that file's eight tracks and one more (other alphabets, a long line, a word unknown in several subtitles, quotes and backslashes, a tab), then finalises and saves the report and writes the debugger's folder; `tests/data/ocr_debug.json` (833 KiB) keeps every text and JSON file as it is and every picture as kind, size and a digest of its pixels. 12 runs: the nine tracks with the folder on, two with it off (only the report; the pixel check's counts stay nothing), one with the machine's spell checker asked for suggestions. `tests/test_ocr_debug.py` (3): the same files, text byte for byte, pictures read back with zlib alone (every chunk's check sum too) and compared as pixels. Pillow opens the files as well (163 tried). OpenCV: our build of 5.1.0 and the Python package's 5.1.0 draw the same picture (0 of 345,600 pixels differ in a drawing of boxes and labels) |
| A whole image subtitle track into text | `ocr/__init__.py` (`run_ocr_unified`, `_build_ocr_settings`), `ocr/pipeline.py` (`OCRPipeline.process`, the loop of `_process_subtitles_vlm`, `_find_ocr_font_file`, `_get_report_path`), `ocr/unified_subprocess.py` | `src/ocr/track.cpp`; `Engine::ocr` in `src/engine/engine.cpp`; `task_ocr_session` in `src/gpu/paddle_ocr.cpp` | `tests/reference/gen_ocr_command.py` runs the Python app's own entry point on files of `tests/data/image_subs/` (both sides read them with their own parsers), the model's place taken by an answer written for every subtitle (a boxed line, two lines, nothing and then a text to the second question, a box too small, a line without a box, nothing at all), the fix-ups with the OCR folder of `tests/data/ocr_fixups/rules`; `tests/data/ocr_command.json` (573 KiB): 28 cases (VobSub by its index and by its .sub, PGS, the debug folder on and off, no report, no clean-up, another threshold, a named font and one that is not there, a font size exactly at a half, another language, the four Blu-ray settings, the machine's spell checker, six tracks that cannot be read). `tests/test_ocr_command.py` (29): `vsg ocr --answers` gives the same track JSON, .ass, report and debug folder, or the same error. `tests/test_gpu_ocr_command.py` (3, needs the GPU and the model): the worker session answers every question, and a run from the answers it saved gives the same track. Real data (`track_real.py`): the first 30 pictures of two DVD and two Blu-ray tracks (97 subtitles), a copy of the app's own OCR folder, the machine's spell checker, the debug folder on; see the row under Done |
| Video properties | `frame_utils/video_properties.py` | `src/media/video_properties.cpp` | 2,376 cases (`tests/data/video_properties.json`): ffprobe and mediainfo replaced by stand-ins that print what the case says. 18 kinds of video with each of 24 answers of mediainfo (not installed, failed, interlaced, soft telecine, variable without pulldown, progressive, blank values, original rates of 25, 59.94, 0, below 0, infinite, not a number, odd spacing, another key only); 77 odd answers of ffprobe (every field missing, empty, "N/A", a word, spaces; rates of 0/0, three parts, infinite; the edges of the 1 % rule and of the soft-telecine rule; every DVD size; no streams, no JSON, a failure) with three of mediainfo; 81 through the frame-rate reader; 1,632 pairs compared. Outside the suite: 11 real files through `vsg video-props` and the Python app, both with our ffprobe and the installed mediainfo | every property, every log line, the three command lines identical; where a value cannot be read the log line is the same up to the reason |
| Moving a track, saving with a frame grid, lines past the video's end | `sync_utils.py`, `sync_mode_plugins/time_based.py`, `operations/duration_audit.py`, the `clock` path of `writers/ass_writer.py` and `srt_writer.py`, the per-line and per-operation records of `data.py` | `src/subtitles/sync.cpp`, `duration_audit.cpp`, `ass.cpp`, `srt.cpp` | 255 cases (`tests/data/subtitle_sync.json`): 53 tracks moved (8 delays; 17 frame shifts between tables, a table and a clock, with an end, frame by frame; the formula's own shift), 92 decisions whether a frame shift is made (every condition before frame times are read, Source 1's or the source's times unreadable with and without a formula, 18 matches of two timelines), 48 time-based syncs (both ways, 0, 1 and 25 lines), 18 tracks each written as ASS and as SRT with each rounding and one of 8 grids or none (108 files), 44 tracks against a video's end (11 durations, lines around the end to the hundredth of a millisecond, texts of every length) | every time bit for bit, every record, log line and warning, every written file's bytes |
| Style operations | `operations/style_ops.py`; `qt_color_to_ass` and `ass_color_to_qt` of `style_engine.py` | `src/subtitles/style_ops.cpp` | 655 cases (`tests/data/style_ops.json`): 456 geometries (12 PlayRes sizes, 8 targets, 7 display aspects, 7 pixel aspects, LayoutRes, the source's size, scaled borders or not); 945 texts' override tags scaled under 7 geometries (every tag kind, `\\t()` with times, nested, without its closing parenthesis; rectangle and vector clips; drawings after `\\p`; numbers in every form `float()` reads; braces that do not match); 23 drawings under 5 scales; 23 scroll and banner effects under 7 geometries; 125 whole files rescaled and written (20 forms of [Script Info]: no resolution, half of one, one that is no number, LayoutRes whole, half and bad, ScaledBorderAndShadow in each spelling; 10 targets with and without the source's aspect and size); 9 style patches, 9 font replacements, 16 size multipliers, 20 style filters, each written; 37 colours both ways | every float bit for bit, every text, log line, record and written file's bytes; the same files refused |
| Stepping of a track, its JSON form, the timestamp diagnostics | `operations/stepping.py`; `SubtitleData.save_json` and the `to_dict` methods of `data.py`; `diagnostics/timestamp_debug.py` | `src/subtitles/stepping.cpp`, `json_form.cpp`, `diagnostics.cpp` | 166 cases (`tests/data/track_extras.json`): 52 steppings (13 edit lists: none, one entry, several, out of order, starting late, two entries at one time, the same delay twice, entries half a second apart, a delay that comes back, delays that are no exact binary fractions; each in the three modes and one that is no mode; 136 lines around every boundary, of no length, ending before they start, comments); 22 JSON documents (an ASS file with quotes, a tab, control characters and Japanese, untouched and after each operation and all of them; SRT and WebVTT files; no path, an odd path; empty files; a track made and not read); 90 readings of written times (18 texts, five limits); 30 written times through the two small readers | every time bit for bit, every log line and record; every JSON document's bytes |
| Subtitle files | `subtitles/data.py` (the container, `from_format_line`, `to_format_values`, the plain operations), `parsers/ass_parser.py`, `parsers/srt_parser.py`, `writers/ass_writer.py`, `writers/srt_writer.py` | `src/subtitles/data.cpp`, `ass.cpp`, `srt.cpp`, `files.cpp`, `detect.cpp` | 628 cases. 429 files: whole ASS files with every kind of section, each line ending, characters Python breaks lines on, sections in odd spellings, twice, unknown; 16 forms of [Script Info]; 30 style sections (Format lines short, reordered, doubled, American spelling, numbers in every form `float()` reads and refuses); 26 event sections; 40 ways of writing a time; fonts and graphics; SRT and WebVTT files (numbers, timing lines, blocks, spacing). 119 of the files are not UTF-8: lines of dialogue in 14 languages, as ASS and as SRT, in 21 older encodings (100 files), UTF-16 and UTF-32 with a mark (15), UTF-16 without (4). For each of those the expected answer is the Python app's for the same text as UTF-8. 116 files changed after reading: times at the edges of each rounding, the plain operations, a style's numbers, the mark, the order of sections, the Format lines. Each written as ASS and as SRT with each rounding. 199 texts through the tag conversions and the time reader. Outside the suite: every subtitle file under the Tests folder (171 ASS, 90 SRT, 1 WebVTT; all UTF-8, 230 with a mark and 32 without) | everything read identical; every written file's bytes identical; the same files refused; every file's encoding found the way its case says (281 as UTF-8, 20 by a mark, 4 by UTF-16's zero bytes, 100 by the detector, each the right one) |
| Model weights file | `torch.load` on a file written by `torch.save` | `src/gpu/checkpoint.cpp` | a small file with every kind of value the reader knows; outside the suite the seven installed models | every tensor's bytes and every setting identical |
| HTDemucs, the network | `audio-separator`'s copy of Demucs: `demucs/htdemucs.py`, `hdemucs.py`, `demucs.py`, `transformer.py`, `spec.py` | `src/gpu/htdemucs.cpp` | outside the suite: 37 stages on 5 blocks with the installed model. In the suite: through the separation below. Needs the GPU | every stage the same bytes |
| Separation with HTDemucs | the worker script in `analysis/source_separation.py` (`run_separation`, `_separate_file`, `load_wav_file`), `audio-separator`'s `demucs_separator.py`, `demucs/apply.py`, `common_separator.py` (`prepare_mix`, `write_audio_pydub`), `spec_utils.normalize` | `src/gpu/separate.cpp`, `src/analysis/separation.cpp` | 6 runs of a small made-up model in both modes; 20 sets of stems in both modes; 74 window plans. Outside the suite: the installed model on real audio of 0.3 s to 640 s. Reference made with the shifts fixed and the attention kernel off (see "Differences on purpose"). The runs need the GPU | every window's stems and the answer the same bytes; failures in the same cases; windows identical |

Things the comparison pinned down that are easy to get wrong:

- **numpy does not add an array up from left to right.** Below 8 values it
  does; up to 128 it keeps eight running sums; above that it halves the array
  (on a multiple of 8) and adds the halves. A plain loop gives another last
  digit in the level of a window on 428 of the 1,207 reference cases.
  `np::sum` in `src/base/npmath` is that rule; `mean`, `median` and `std`
  are built on it as numpy builds them.
- **numpy's median of `-0.0` is `0.0`**: it takes the mean of the middle
  one or two values, and its sums start from `0.0`. It shows in the log
  (`+0.000ms median`).
- **numpy 2 compares a 32-bit value with a Python number in 32 bits.**
  `rms < 1e-12` in the silence check is a comparison with 1e-12 brought to
  32 bits, which is a little less than 1e-12.
- **A positive delay means the second track's sound comes earlier.** The
  delay is what the track must be moved by: sound that is 100 ms late gives
  -100.

- **Rounding is Python's `round()`**: an exact half goes to the even
  neighbour (2.5 gives 2, -1001.5 gives -1002). Ordinary rounding fails the
  comparison (tried on purpose).
- **A blank track name is Python's idea of blank**: Unicode spaces count, so
  a name of only U+3000 is not applied. An ASCII-only check fails the
  comparison (tried on purpose).
- **The options file's escaping is Python's `json.dumps(..., ensure_ascii=False)`**:
  items joined by ", ", non-ASCII written as it is.
- **Two different roundings meet in a delay.** Milliseconds to nanoseconds is
  Python's `round()` (a half to the even neighbour); nanoseconds to samples
  sends a half away from zero. Sending the half sample down fails 473 cases
  (tried on purpose).
- **`int / int` in Python is one rounding of the exact quotient.** The
  leftover of a delay is `samples * 10**9 / rate - delay_ns`; past about 3
  minutes at 48 kHz the product no longer fits a float, and dividing two
  floats gives a different last bit (35 cases, tried on purpose).
  `py::int_true_divide` does the division exactly; `0 / -7` is `-0.0`.
- **A silence may follow a take that runs to the end; a take may not.** The
  plan's checks run in the Python app's order, so a plan with two faults is
  refused for the same one.
- **A problem that ends a parse drops the unit being built; a cut-off last
  frame keeps it.** An E-AC-3 unit (an independent frame and its dependent
  frames) is only added when the next independent frame or the end is
  reached, so garbage after a dependent frame loses the whole unit, as in
  the Python app. Making every frame its own unit fails 899 cases, keeping a
  DTS termination frame at full length 288, taking MPEG audio's samples per
  frame from each header (not the first) 78 (all tried on purpose).
- **An AC-3 frame's CRC1 hides the first 5/8 from CRC2.** CRC1 is the value
  that makes the CRC of the first 5/8 zero, so CRC2 depends only on the
  bytes after it. The case where the new CRC2 equals the sync word (the
  crcrsv bit is then set and CRC2 computed again) can only be provoked by
  bytes in the last 3/8. Leaving that case out fails 8 cases, editing only
  one of dual mono's two levels 115, CRC1 over half the frame 1,487 (all
  tried on purpose).
- **A packet whose length is a whole number of 255s ends with a 0 in the
  page's segment table**, and only the last packet ending on a page carries
  the page's granule; the others get -1. Leaving the 0 out fails 26 cases,
  giving every packet the granule 989, counting a two-frame Opus packet as
  one frame 915 (all tried on purpose).
- **The cut rules, each broken once to see the comparison fail:** the first
  kept unit must be one a decoder can start on (372 cases fail without it);
  what is left of the delay is rounded to a whole millisecond once, a half
  going up (35); a unit that starts exactly at the video end is dropped
  (225); an Opus cut keeps 80 ms of packets before the first sample heard
  and hides them with the pre-skip (181); after the dialogue normalisation
  edit every frame's checksums are checked (27).
- **The order of a finished file's tags is part of the file.** ffmpeg writes
  `-metadata` values in the order given, so the tags are kept as an ordered
  list (delay, silence added, start trim, end trim, source codec, edit
  plan), not sorted by name. A sorted list gives a FLAC that differs from
  the Python app's in its first block.
- **The finisher's rules, each broken once to see the comparison fail:** a
  take the source never reaches ends the output, later silences included
  (85 cases fail without it); a lossy source's samples are cut to 24 bits
  before they are hashed, as the encoder cuts them (79); FLAC's MD5 is taken
  over samples at their own depth, 20-bit ones in 3 bytes (10); the encoder
  is told the depth for anything but 16-bit (96).
- **Python's `sum()` of floats is not a plain sum.** Since Python 3.12 it
  carries a running correction (Neumaier's method), and the mean of the raw
  delays is taken with it. A plain left-to-right sum gives a raw delay that
  differs in its last bit in 618 of the 2,040 cases (tried on purpose).
  The reference runs on Python 3.13, as the app does.
- **A tie for the most common delay goes to the one seen first** (Python's
  `Counter.most_common`); the last seen fails 259 cases. Counting only the
  exact delay, without its neighbours a millisecond either side, fails 565.
- **"First Stable" and "Mode (Early Cluster)" log their line twice**: the
  Python app asks once for the rounded value and once for the raw one.
- **The rules around a run, each broken once to see the comparison fail:**
  audio container delays are taken relative to the video's (88 cases fail
  without it); a codec id is named by its start when it is not in the
  table whole (240); a language is only tried for the track really used
  when no track index was given (17); a delay two sources share is counted
  once for the global shift (39); the global shift's raw value is taken
  from the raw delays, not from the rounded shift (64).
- **scipy's filter design is plain arithmetic in a very particular order.**
  `tests/reference/filter_design.py` is its sequence of steps written out,
  and with the system's maths functions it gives scipy's coefficients bit
  for bit on 4,000 of 4,000 settings (`Tests/native_port/analysis/validate_butter.py`),
  provided numpy is run without its AVX-512 and AVX2 code. What it took:
  a complex number divided by a real one goes through numpy's complex
  division, which multiplies by the reciprocal (dividing instead fails 404
  of the 485 cases); a polynomial's products are summed by kind, as the BLAS
  dot product does, not term by term (393); the filter loop adds and
  subtracts left to right (grouping it otherwise fails 12).
- **The Python app's filter coefficients depend on the CPU in three ways**:
  numpy's `tan` (AVX-512), numpy's complex multiplication and squaring (a
  fused multiply-add where the CPU has one: with it on, 13% of 4,000
  settings get different coefficients), and Python's own `math.hypot`
  against the C library's (0.6% of pairs differ). The native design uses
  correctly rounded functions and never fuses (`-ffp-contract=off`), so it
  has one answer. With the system library's functions in place of the
  correctly rounded ones 2 of the 485 cases fail.
- **The low-pass design is scipy's to the bit, and its filtering is defined,
  not copied.** `firwin` written out step by step gives scipy's taps on
  1,500 of 1,500 settings with the system's functions (its sum is numpy's
  pairwise sum: a plain sum fails 110 cases); with correctly rounded
  functions scipy's own taps are still the same on 153 of 163 settings. The
  filtering itself goes through `numpy.convolve` in the Python app, whose
  sums are a linear-algebra library's, in an order that depends on the CPU;
  the native filter takes each sum in order of the input samples. The two
  gave the same 32-bit samples on all 14,551 compared (the 64-bit sums
  differ by a last bit at most). Only crafted samples of wildly different
  sizes tell the orders apart; two such cases pin the native order.
- **A preserved video track is dropped** from the output, as the Python app
  does (its builder only re-inserts preserved audio and subtitles).

The packet rules are also compared on real files, outside the test suite
(they are the maintainer's media): `Tests/native_port/audio_frames/compare_real.py`
runs both parsers on every raw stream under `~/Desktop/Makemkv/Tests`. On
2026-11-13: 350 files, 14.45 GB, 25,924,539 units (105 AC-3 / E-AC-3, 87
TrueHD / MLP, 93 DTS, 44 AAC, 21 MPEG audio; two full films among them),
every rate, unit and problem identical, in 44 seconds for both.
`compare_dialnorm_real.py` there edits every frame of every AC-3 / E-AC-3
file with both (the Python side through the app's many-frames-at-once numpy
path): 105 files, 3.10 GB, 1,555,234 frames of which 590,029 changed, the
output byte-identical (SHA-256); the sync-word case came up 7 times.
`compare_opus_real.py` reads and writes again every `.opus` / `.ogg` file:
65 files, 30 of them Opus (43.3 MB, 135,400 packets) read the same and
written byte-identical, 35 refused by both with the same message (28 not
Opus, 3 chained, 4 not Ogg).
`compare_cut_real.py` cuts real files with `vsg audio-cut` and with the
Python app for four delay / video end settings (one with the dialogue
normalisation edit): 72 files of every kind, two whole films among them
(TrueHD 2.4 GB, DTS-HD MA 1.7 GB), 282 cuts, 4.54 GB written by each side.
160 cut and written byte-identical (SHA-256), 26 with nothing to cut for
both, 96 refused by both with the same message; every reported number the
same.
`compare_finish_real.py` runs `vsg audio-finish` and the Python app's
finisher (as its step calls it), both with the native build's ffmpeg and
ffprobe, for two delay settings: 38 files (TrueHD, MLP, DTS, DTS-HD, AC-3,
E-AC-3, AAC, MP3, MP2, WAV, FLAC, Opus, Vorbis), 76 runs. 64 finished with
every reported value the same and byte-identical FLAC files (253.9 MB by
each side); 6 refused by both in the same words (a source that does not
decode cleanly, a depth FLAC cannot hold); 6 refused by ours where the
Python app stops with another exception (see the differences below).
| Stepping correction, S1: the kept analysis, transition zones, noise recovery, the edit list, the edits in samples | `correction/stepping/data_io.py`, `edl_builder.py`, `edit_plan.py`, `timeline.py`, and of `run.py` the chapter marks and the list's first delay | `src/stepping/data_io`, `edl`, `edits`, `timeline.h` | 795 | identical: file bytes, every number to the bit, every log line |
| Stepping correction, S2: the place to cut by the audio | `correction/stepping/boundary_refiner.py` (without its video layer and its speech detector), `audio_assembly.py` (`get_audio_properties`, `decode_to_memory`), `run.py` (`_build_audio_track_map`) | `src/stepping/boundary`, `decode` | 561 | identical: every time and level to the bit, every log line |
| Stepping correction, S3: scene cuts, black frames, and the cut where one meets a silence | `correction/stepping/scene_detect.py`, `boundary_refiner.py` (its video half) | `src/stepping/scene`, `boundary`; `media::FrameReader::read_first_plane` | 163 | identical: every frame's figures to the bit on 12 made videos, every log line; a grey-only video apart (on purpose) |
| Stepping correction, S4: the speech detector | `correction/stepping/silero_vad.py` (`detect_speech_regions`), `boundary_refiner.py` (`_validate_tracks_silero`) | `src/gpu/vad`, `src/stepping/speech`, `boundary` | 229 | identical: every stretch, level and line; the real model's numbers to the bit |
| Stepping correction, S5: frame refinement | `correction/stepping/frame_refinement.py` (the pass; `frame_refinement_subprocess.py` only starts it in a process of its own) | `src/stepping/frame_refine` | 237 | identical: every likeness to the bit, every frame, every log line; and on the real pair against the Python pass itself |
| Stepping correction, S6: each cut checked against Source 1, the trial track and its verdict | `correction/stepping/verify_splices.py`, `qa_check.py` (the verdict), `audio_assembly.py` (`assemble_check_track`), `run.py` (`_run_splice_verification`) | `src/stepping/verify`; the engine's pair correlation run as the trial's | 223 | identical in lags, lines and verdicts; a window's match to the bit against the exact value (the Python figure is a Fourier transform's) |
| Stepping correction, S7a: a stepped source in the job's analysis (the first part's delay, the note for the correction, the analysis kept) | `orchestrator/steps/analysis_step.py` (`_handle_stepping`, `_record_drift_flags`, the dense data's save) | `src/engine/analyze.cpp`, `Engine::correlate_pair` | 8 jobs | identical in lines, delays, plan, noted flags and the kept file's bytes |

The finisher is also checked against ground truth inside the suite
(`tests/test_audio_flac_real.py`, our real ffmpeg): for 16-bit, 24-bit,
lossless, lossy and mono sources and five delay / video end settings the
test decodes the source and the FLAC itself and requires the FLAC's samples
to be exactly the source's with the delay applied; a damaged source is
refused, not encoded.

Track reading and extraction are also checked against the real tools
(`tests/test_tools_real.py`): a Matroska file made in the test with one audio
track 250 ms late reads back with that track's container delay at 250 and the
others at 0; every extracted file is byte-identical to what `mkvextract`
writes when run directly; the font attachment comes out whole.

### Python behaviour kept as it is, for the maintainer to decide

The port reproduces these because the Python app does them. Each looks like
a mistake or a doubtful choice. None is changed without a decision.

1. **mkvmerge finishing with warnings counts as a failure.** Any non-zero
   exit code is a failure in `CommandRunner.run`, and mkvmerge exits with 1
   when it finished with warnings. For `mkvmerge -J` that means a file whose
   identification warns cannot be read.
2. **A failed attachment extraction is not noticed.** `extract_attachments`
   ignores what mkvextract returned and hands back the paths either way.
3. **A preserved video track is dropped from the mux** (see above).
4. **A progress line that does not end in a number is dropped from the log**
   without being counted as output, so it is also missing from the tail shown
   on failure.
5. **The failure report reads a track's id back out of its own text**, so a
   track name containing "ID " changes the id shown in the suggested
   `mkvextract` command (in the reference: a track named "Signs ID 9, Songs"
   with id 2 gets `tracks 9:test_track_9.bin`).

6. **One complaint from ffprobe costs a file all its details.** A tool's
   error output is read together with its normal output
   (`stderr=subprocess.STDOUT`). When ffprobe prints anything on its error
   output (seen on a real file: an attached picture that is not a valid
   JPEG), the text is no longer JSON, "[WARN] Failed to parse ffprobe JSON
   output." is logged, and every track of that file is listed without
   resolution, frame rate, bit rate or profile. Nothing wrong is shown, only
   less. The Python app gives the same lines for that file.
7. **HEVC levels are shown wrong in the track list.** The level is printed
   from its first two digits, which is right for H.264 (41 is "4.1") and
   wrong for HEVC, whose level 5.1 is the number 153 and is shown as "L1.5".
   A level ffprobe reports as unknown (-99) is shown as "L-.9".
8. (Fixed: "Fixed here", the Ogg reader checks its pages.)
9. (Fixed: "Fixed here", the Ogg reader checks its pages.)
10. **A WAV file whose data chunk starts after its first 65536 bytes is not
    cut.** Only that much of the file is looked at for the fmt and data
    chunks; a file with a large chunk before its samples is refused ("WAV
    fmt/data chunk not found") and left to mkvmerge.

11. **A source ffprobe calls 20-bit probably cannot be made into a FLAC.**
    The finisher asks the encoder for 20 bits (`-bits_per_raw_sample 20`)
    and then requires the FLAC's header to say 20. This ffmpeg's FLAC
    encoder writes 24-bit for any 32-bit input whatever depth is asked for
    (tried by hand: asked for 20 and for 16, the header says 24 both
    times), so the check would refuse the file and the original track
    would be kept. Not seen on a real track: none of the files here is
    20-bit, and none could be made. The samples themselves would be right.

12. **The global shift's unrounded value does not follow Source 1's
    container delays.** Those delays are put in the list the rounded shift
    is taken from, but in no list for the raw one. When one of them is the
    most negative delay, the rounded shift is that delay while the raw
    shift is the size of the smallest raw correlation delay, whatever its
    sign (in the reference: Source 2 at +5 ms, a container delay of -20 ms:
    rounded shift +20, raw shift about +5), or 0 when no source gives audio
    to the layout. Only reached when negative delays are not allowed.
13. **In a file without a video track, container delays are floats** in the
    Python app (they are whole numbers otherwise), and the global shift's
    log then prints "-20.0ms" where it would print "-20ms". Printed the
    same way here.

14. **A decode that starts with silence logs a warning about text.** The
    decode checks whether ffmpeg's first 50 bytes read as plain text (an
    error message where audio should be) by asking whether every byte is
    below 0x80. Digital silence is all zero bytes, so a track that starts
    silent logs "[DECODE RAW] WARNING: First bytes decode as ASCII:
    '\\x00\\x00...'" on every run. Logged the same way here, as a
    warning with its own number (708).

15. **GCC-SCOT and Whitened Cross-Correlation are GCC-PHAT in other
    words.** GCC-PHAT divides each frequency bin of `R * conj(T)` by its
    own length. The Python app's GCC-SCOT divides it by
    `sqrt(|R|^2 * |T|^2)`, and its whitened method divides `R` and `T` by
    their lengths before multiplying them: both are the same division,
    since the length of `R * conj(T)` is `|R| * |T|`. Only the rounding
    differs. On the 545 reference windows the three give the same delay
    everywhere, and a confidence that differs from the seventh digit on
    in 20 (SCOT) and 18 (whitened) windows; on the real Blu-ray and DVD
    pair all three report the same median and confidence. (SCOT as the
    literature has it weighs by spectra averaged over several stretches of
    the signal, which is what would make it differ.) Ported as it is: the
    three settings stay, and agree. **The maintainer (2026-11-14): the two
    were meant to do something different from GCC-PHAT; to be looked into
    later.**
16. **Spectrogram Correlation reports a delay of 0 with high confidence on
    files the other methods agree about.** On Princess Resurrection
    episode 1, Blu-ray against US DVD, the five other methods give +661.8
    ms (Japanese) and +648.1 ms (English) on all 719 windows; Spectrogram
    Correlation gives a median of 0.000 ms with 98 percent confidence, 719
    of 719 windows accepted, about 310 of them far from that median. The
    native worker gives the same numbers, to the bit. Its confidence does
    not tell a wrong answer from a right one here. Made-up audio shows
    the same: on steady noise with a known shift it finds 0, on noise in
    bursts it finds the shift. Ported as it is; not a method to rely on.
17. **The pattern line of a stepped track always says the delays
    increase.** The diagnosis lists the groups by rising delay "to show
    progression" and then looks at the jumps from one to the next, which are
    therefore always upward: "All delays INCREASE (accumulating lag =
    missing content)" is logged for every stepped track, also one whose
    delay falls over time; the other two lines ("DECREASE", "Mixed
    pattern") cannot be reached. Ported as it is. (The summary of a pass
    lists the same groups by time and shows the real direction.)
18. **A line of the summary that cannot be reached**: "(no clean
    transitions detected)" needs two groups and no change from one to the
    other in time order. Ported with the rest.
19. **VideoDiff reads a video at 23.976 frames a second when ffprobe's
    answer ends in a comma.** To read every frame the Python app asks
    ffprobe for the video's rate (`-show_entries stream=r_frame_rate -of
    csv=p=0`) and divides the two numbers of "24000/1001". For a stream
    that carries side data ffprobe prints "30000/1001," with a comma
    after it; the app cannot read that as a number and, without a word,
    takes 23.976. Found on the US DVD of Princess Resurrection (MPEG-2,
    30000/1001): it is read at 23.976, 36,190 frames where 29.97 would
    give 45,238. For this disc that happens to be the film's own rate
    (the disc repeats fields to reach 29.97); for true 29.97 or 25
    material with side data it would be the wrong rate. The same
    stand-in is used for any answer that is not two numbers. Ported as it
    is (`parse_probe_fps`), with ffprobe run the same way.
20. **The separation model is given 48 kHz audio as if it were 44.1 kHz.**
    HTDemucs was trained on 44.1 kHz. The app decodes to 48 kHz and tells
    `audio-separator` that this is the rate to load at, so nothing is
    resampled and the model sees every sound about 8 % lower and slower
    than it is. Both tracks of a pair get the same treatment and the
    answer is still at 48 kHz, so delays are not moved by it; what it costs
    in how well vocals and music are told apart has not been measured.
    Ported as it is.
21. **One bad window undoes the whole separation, without a warning the
    eye catches.** A track is separated in windows of five minutes. If one
    window with its context is digital silence, the library refuses it
    ("empty or not valid"); if a stem the answer needs peaks below
    0.000001 in a window, the library does not write its file and the app
    then fails to read it. Either way the separation of that track fails,
    the app logs "... separation failed, using original audio for both"
    and correlates the two tracks unseparated, with the method and the
    delay mode chosen for separated audio. Ported as it is (the worker
    reports which window and why).
22. **A stem's level can step at a window's edge.** A stem that peaks
    above 0.9 in a window is lowered to 0.9 in that window (with its
    context) only; its neighbours keep their own level. Ported as it is.
23. **The separated audio is cut to 16 bits** on its way through a WAV
    file (towards zero, by 32,767, read back over 32,768), and the two
    channels of a stem are averaged after the cut. Ported as it is: the
    answer's samples are whole 65,536ths.
24. (No longer kept: how a subtitle file's encoding is found was redone,
    2026-11-14. See "Fixed here".)
25. (No longer kept, for the same reason: a UTF-16 file's byte order mark
    is no longer read as a character.)
26. **Every subtitle file is written with a byte order mark.** The Python
    reader's first codec is "UTF-8 with a mark, if any"; it reads every
    UTF-8 file, and the reader then records that the file had a mark. An ASS
    or SRT file that had none is written back with one. Kept: the native
    reader records the same for every file it reads (whether the file
    really had a mark is kept beside it, for the log), so the written bytes
    are the Python app's.
27. **An ASS time's fraction is read as a count of centiseconds**, however
    many digits it has: "0:00:01.5" is 1.05 s and "0:00:01.500" is 6 s.
    This is not the Python app's own idea: libass, which draws the
    subtitles in every player the files are made for, reads the fraction
    the same way. Aegisub reads it by the digits' places (".5" is half a
    second). Aegisub always writes two digits, where the two readings
    agree. Kept as libass has it, so a line is timed here as it is shown.
    A time that cannot be read at all is 0, silently. Ported as it is.
28. **A number that is no number makes the whole file unreadable**: a
    style's size of "12pt", a layer of "x", an empty margin, an SRT number
    line of a digit `int()` cannot read (a superscript two). Python stops
    with a ValueError and no file is read. Ported as it is (the native
    error says which line).
29. **Lines are cut at more than line ends.** Python's `splitlines()` also
    breaks at a form feed, a vertical tab, the characters 0x1C to 0x1E,
    0x85 and the Unicode line and paragraph separators. A dialogue line
    holding one of them is cut in two there and the rest is dropped.
    Ported as it is.
30. **Any line in square brackets starts a section**, whatever section it
    is in: such a line inside [Fonts] or an unknown section ends it.
    A font or picture without a name loses its data, and so does data
    before the first name line. Ported as it is.
31. **Writing an ASS file changes it in small ways**: section names are
    written in the usual spelling ("[events]" becomes "[Events]"; a styles
    section keeps its own), "ScriptType: v4.00+" and "Collisions: Normal"
    are added to a [Script Info] that lacks them, all comment lines of
    [Script Info] are gathered where the first one stood, and a section
    that appears twice is written once with both parts' lines. Ported as
    it is.
32. **An SRT font colour becomes an override with two backslashes**
    ("{\\c&HBBGGRR&}" where "{\c&HBBGGRR&}" is meant): the replacement
    text is given to the regular expression engine by a function, which
    takes it as it is, while the other tags' replacements are given as
    patterns, which halve their backslashes. The closing tag is right.
    Any colour that is not "#" and six characters is dropped without a
    word, named colours among them. Ported as it is.
33. **`save()` rounds an SRT file's times down** when no rounding is named,
    while `save_srt()` rounds to the nearest. Which one a step calls decides
    the times. Ported as they are.
34. **A frame's time is a text of two decimals.** ffms2 writes each time
    of its "timecodes" file as `%.02f` milliseconds and the Python app reads
    that file. Nothing is lost in Matroska (whole milliseconds); in MP4 or
    M2TS, whose times are finer, a frame at 41.7083 ms is at 41.71. The
    index's exact times are kept beside them (`FrameIndex::pts` and the
    time base) for when the choice is looked at. Ported as it is.
35. **In a video of fewer than 200 frames no hole is ever reported.** A
    frame length counts as part of the cadence when 1 % of the frames have
    it, at least one frame; below 200 frames that is every length there
    is, the hole's own included. (Seen on a three-second test clip with
    five frames taken out; the same hole in a ten-second clip is reported.)
    No real episode is that short. Ported as it is.
36. **The frame rate in a frame table's label is the average of the frame
    lengths as stored**, whole milliseconds in Matroska: 72 frames of
    24000/1001 are "~23.978 fps". It is for the log only. Ported as it is.
37. **Soft telecine is never doubted.** When mediainfo reports a variable
    rate with pulldown, the Python app means to lower its confidence to
    "medium" if ffprobe sees the video as interlaced at a constant rate.
    The flag it checks for that was set from mediainfo's own answer a few
    lines before, so the check never objects and the confidence is always
    "high". Ported as it is (the line it would log is in the native code
    and is as unreachable there).
38. **"Reverse PAL" looks the wrong way.** A source 4 to 5 % faster than
    the target is PAL speedup. The reverse test asks whether 1 / ratio is
    between 0.95 and 0.96, which is the same side again (a ratio of 1.0417
    to 1.0526): it only ever catches a ratio from 1.05 to 1.0526, and a
    film-rate source against a 25 fps target (ratio 0.959) is not seen as
    either. Ported as it is.
39. **A file ffprobe finds no video in is given a video's values**: 23.976
    frames a second (24000/1001), 1920 x 1080, progressive, and so the
    exact constant-rate frame grid of 24000/1001. The same for a file
    that cannot be read. The values are the same natively; `vsg
    video-props` ends as failed when nothing was read.
40. **A rate ffprobe prints without a slash is kept as thousandths, cut**:
    "23.976" is 23976/1000, and the rate of a variable-rate video is its
    average times 1000 cut to a whole number over 1000. Ported as it is.
41. **A style patch's field names are mapped before dashes become
    underscores**: "Font-Size" becomes "font_size", which is no field
    ("fontsize" is, and "font_size" is only known as a name to map from),
    so it is reported as unknown. "primary-color" works. Ported as it is.
42. **A style filter's mode is "include" or anything else**: "INCLUDE" or
    "keep" drop the named styles. Ported as it is.
43. **A rescale tidies what it rewrites**: the times of a `\t()` lose the
    spaces before the tags ("\t(0, 500 , \fs40)" becomes
    "\t(0, 500,\fs40)"), a tag's arguments lose the spaces around them,
    and a number written in another script's digits comes back in ASCII
    digits. Ported as it is.
44. **Stepping moves comment lines too, and records nothing on a line.**
    Every other step that moves lines leaves comments where they are, and
    the per-line stepping record (`SteppingEventData`) is defined but
    never filled. The Python file says of itself that the operation
    "needs refactoring/testing" and "doesn't work correctly in all
    cases". Ported as it is.
45. **In "majority" mode a line is given the shift of its longest
    stretch, and of two stretches of the same length the earlier one.**
    Stretches under the same shift are added up even when another shift
    lies between them. Ported as it is.
46. **The track processor accepts a size multiplier only from 0.5 to 3**
    (outside it logs a warning and does nothing), though the operation
    itself takes 0.1 to 10. To keep in mind for the job's step.
47. **A video that names no matrix is turned into RGB as BT.601, whatever
    its size; one that names a matrix is turned with its own.** The Python
    code asks for `matrix_in_s="170m"`, and VapourSynth lets the video's own
    marking win over that. So an unmarked 1080p Blu-ray (which is BT.709 by
    every convention) is converted as BT.601, while a WEB copy of the same
    episode marked BT.709 is converted as BT.709: the two are compared in
    slightly different colours. Of the three HD files among the six real
    ones tried, two name no matrix (a Blu-ray remux and a 10-bit HEVC encode).
48. **A frame the decoder marks interlaced is converted as two fields**,
    its chroma brought to full size inside each field; an unmarked frame is
    converted whole. The marking is the decoder's per frame, not what the
    content is: a progressive picture coded as interlaced gets the field
    treatment, and frames of one video can differ.
49. **A video whose colour marking zimg will not convert gives no frame at
    all**: BT.2020 constant luminance, ICtCp or chroma-derived matrices
    with no transfer named, the RGB "matrix" on a YUV picture, a YUV
    matrix on an RGB picture. In the Python app the read raises, the
    matcher logs "BACKEND ERROR" for every position and the audio delay is
    used. Here `read_rgb` fails with message 306 for the same frames.
50. **A subsampled picture with an odd width or height loses its last
    column or row** (the ffms2 plugin crops the clip to what the format
    can hold): 97x65 in 4:2:0 is read as 96x64.
51. **Pictures in a pixel format that is not planar are converted by ffms2
    first, to the nearest planar one it finds**, and that can be a
    surprising one: grey with alpha becomes 4:2:0 YUV. Kept, since the
    frames come out the same as the Python app's.
52. **The RGB a frame becomes depends on the CPU.** zimg chooses its code
    when it runs (VapourSynth asks for "the best, 512-bit allowed"), and
    its AVX-512, AVX2 and plain code do not round every value alike: with
    the choice forced to AVX2, 6 of the first 93 test videos had a frame
    with other bytes; with plain code, 18. The Python app has the same
    property. The reference and the real-file comparison were made on this
    machine (Ryzen 9 9900X, AVX-512); the test skips on a CPU without it.
53. **A match of LOW confidence is used like any other.** The matcher
    grades its answer (HIGH: nine places in ten agree and the mean score is
    0.98 or more; MEDIUM: seven in ten and 0.95; else LOW) and returns it
    whatever the grade. Two unrelated videos gave "matched, -5 frames" on
    the word of 2 places of 9 with a mean score of 0.06; a shift larger
    than the slide range does the same. Only the final audit speaks up.
54. **One hole in a timeline is reported as "INCONSISTENT divergence".**
    Places before the hole need no correction and places after it need one
    frame, so the corrections differ, which is what the warning tests for:
    a file with a single missing frame slot gets it whenever places lie on
    both sides, though every place then gave the same, right answer.
55. **When the two videos' frame grids are half a frame apart the answer
    flips between two frames.** A place's shift is its two matched frames'
    time difference rounded to whole frames; at x.5 the last bit decides.
    A source starting one and a half frames late gave 5 places -4 and 4
    places -3: LOW confidence, from perfectly matching pictures.
56. **A frame 0 whose time cannot be read counts as time 0**, so a late
    start is then not seen and the search is not centred on it.
57. **The rate test lets 23.976 against 24 through** (anything up to 1 %
    apart). Such a pair matches picture for picture while the times drift,
    so the places disagree.
58. **A window of 0 seconds makes every place a "BACKEND ERROR"** (the
    Python backends take the first frame number of an empty list); the
    result is the fallback to the audio delay. The same text is logged
    here.
59. **`video_duration_ms` is taken and worked out but never used**: the
    places are fractions of the frame count. Not an input here.
60. **Among places that tie, the answer met first wins** (the earliest
    place in the video).
61. **Where the picture does not change, a place answers "as early as the
    search goes".** Every shift of a still scene scores the same and the
    first one tried is taken, which is the far end of the slide range
    (-23 frames at ±1 s). Two videos of one still picture "matched" at
    -23 frames, HIGH, 4 places of 4, mean score 1.0; a still stretch inside
    a moving video turned 2 places of 9.
62. **An SSCD descriptor depends on where its picture sits in its batch.**
    The network is run on 32 pictures at a time, and the card's convolution
    code does not round every place in a batch alike: three identical
    black frames in one batch get three different descriptors (in the last
    bits), the same frame asked for in another window gets other bits, and
    so does another batch size (16 against 32: 64 of 70 differ; the last 6,
    a batch of 6 both times, do not). pHash has none of this. The worker
    forms the batches exactly as the Python backend does, which is why the
    bytes agree; anything that regroups frames would change last bits, and
    with them the order of shifts that score alike.
63. **Every flat picture of one colour has one pHash descriptor.** A
    picture with no detail gives the transform nothing to set bits by: all
    black frames share one descriptor, all white ones another (black,
    white, grey and red each gave one, the same for every frame). A fade
    to black is then a still picture to the matcher (see 61).
64. **A PGS subtitle ends at the next display set of a later time,
    whatever that set is**, a palette update included. A palette update
    changes the colours of what is on screen (a fade), it does not take
    the subtitle away; but the parser neither draws such a set nor looks
    past it, so a subtitle that fades ends when its fade begins (the
    picture is still shown during the fade). Kept as it is; on the list
    to look at later ("Set aside for later").
65. **PGS windows are read and used by nothing**: an object is not cut to
    its window (it is cut to its crop, and to the frame).
66. **PGS colours are converted as BT.709 and the values cut to whole
    numbers** (not rounded); the limited range of Y is not stretched, so
    white comes out as 235, not 255. A colour whose alpha is under 14 is
    not drawn at all.
67. **A VobSub subtitle's data is read on past its own end**: the reader
    takes the packets that follow too, up to about 640 KB, and decodes
    the first subtitle in what it took. Every subtitle stream's packets
    (0x20 to 0x3F) are taken, so a .sub holding two languages would mix
    them; so would its .idx, whose timestamp lines are all read whatever
    "id:" they stand under. mkvextract writes one track to a file, where
    neither matters.
68. **A VobSub stop command with a delay of 0 counts as no stop time**,
    and the made-up end rules then apply (the next start less 24 ms, or
    three seconds for the last).
69. **A moved VobSub index has its timestamp lines written afresh**:
    `timestamp: HH:MM:SS:mmm, filepos: ` and nine lower-case hex digits,
    whatever spacing, case or trailing text the line had. Blank lines
    before a timestamp line belong to the line as the pattern reads it
    and go with it; a dropped entry takes its line break along. Every
    other byte of the file is kept.
70. **"delay:" lines are taken out, not applied**: the times already in
    the file are moved as they stand. When one was taken out, every run
    of blank lines in the whole file is closed up to one blank line; with
    none taken out, the runs stay.
71. **The shifter's end times are not the OCR parser's**: the subtitle's
    own stop command when it has one (read only as far as the subtitle's
    own length), else the next entry's start less 24 ms, else three
    seconds for the last; no eight-second cap and no one-second minimum.
    They are used for the audit and the choice of the delay only; nothing
    of them is written.
72. **A PGS subtitle for the audit runs to the next presentation segment
    that is not a palette update**, whatever its time (the OCR parser,
    item 64, stops at a palette update and asks for a later time). A
    presentation segment under 11 bytes shows nothing and ends what is
    shown.
73. **A PGS decode time of 0 stays 0**; one that is given is moved with
    the time. With dropping off, a time that would be negative is put
    at 0. A time moved past the format's 32 bits: Python stops with an
    OverflowError, here the shift fails with message 807.
74. **The whole-frame count of a delay without a known exact rate is the
    delay over the grid's usual frame length, in floating point**; with
    the rate it is exact. It is only read for the log and the audit's
    "frame_shift" unless the delay is a whole-frame one that could not be
    verified.
75. **The pixel check is only counted when debug output is on.** The
    counts (clean, empty, nothing read, outside, bleed) are kept by the
    debugger, which ignores them when it is off; the report, the track's
    record and the job's final audit then get zeros, and the log has no
    "Verification" line. The count of texts found by the second question
    is kept either way. So is the count of groups by zone (debug only).
76. **A text found by the second question is checked twice**: the picture
    is first counted as "nothing read" and then, with the box of all its
    pixels, as clean, outside or bleed as well. Its recorded result is
    the second one.
77. **The pixel check never changes what is read**: a picture with pixels
    outside every box is read like a clean one; what the model did not
    read there stays unread (the Python code marks this as a thing to do).
78. **A line the model gave no box** (fewer than eight position tokens)
    **gets the whole frame as its box**: it covers no pixels for the
    check (the picture counts as "outside"), sorts after every boxed
    line, and is taken as the picture's bottom line; a real bottom line
    above it then overlaps it and becomes a positioned line.
79. **Lines side by side** (two speakers on one row) **are never one
    group**: the right one is the bottom group alone and the left one
    becomes a positioned line.
80. **A Blu-ray line belongs to the first object its centre lies in**,
    and all bottom lines of a picture are one event whatever objects
    they came from; so are all top lines.
81. **A kept colour is the middle value of each of R, G and B on their
    own** over the line's pixels (alpha above 30), so it can be a colour
    no pixel has; a group's colour is its first line's.
82. **A positioned line is counted twice as positioned** in the track's
    record: once for having a place, and once more when its box starts
    in the upper three quarters of the frame (which a top group does
    too).
83. **Only a result that has a place or is a bottom or top group gets a
    colour tag**; a positioned result at 0, 0 is written as a plain
    Default line, colour and place left out.
84. **Repeats are merged by the text as written**: a colour tag is part
    of it (two shades do not merge), a `\pos` anywhere in the text
    counts as the line's place, and a place tag the reader typed is
    passed over like one of ours.
85. **A merged run takes the latest end of its members** and the first
    one's record: the other pictures' records (their boxes, their
    confidence) are gone from the track.
86. **The sizing of a positioned line goes by its widest line** and one
    scale for both directions, cut down to a whole percent; a text with
    a character the font lacks is not sized at all.
87. **A font collection gives widths only when its file is named
    .ttc** (its first font's); the same file under another ending gives
    none. Its names are read either way.
88. **A font's names are the first record of each kind that reads as
    text**, in the file's order: in most fonts the Mac record, not the
    Windows one, and whatever language it is in.
89. **fontTools reads a font's glyph names before it gives any widths**,
    so a font whose `post` table is damaged or cut off cannot be
    measured, though nothing of that table is used.
90. **A word list that is not UTF-8 all through is read as far as
    Python's line-by-line reading gets**: every whole line before the
    8,192 bytes that hold the bad place. The lists of the validation are
    read that way (in lower case); the user dictionary and the names are
    also read whole or not at all (as written, for the spell checker's
    session), and there any Unicode line break ends a line.
91. **A byte order mark at the start of a word list is part of its first
    word**, and at the start of a JSON file it makes the file unreadable
    (no rules, the default lists).
92. **The list "SE Spell Words" takes every `<word>` of its file, at any
    depth**, where Subtitle Edit's own reader takes those right under the
    root; a `<word>` holding only spaces puts the empty word in a list.
93. **A list is asked for a word in lower case and as written.** The
    validation's lists are stored in lower case, so capitals never
    matter there; the spell checker is asked the same two ways.
94. **A hyphenated word is known when every part is known, and protected
    when any part is** (as a known compound) **or every part is** (asked
    whether it is protected): the two answers can differ.
95. **`ocr_config.json` without a "word_lists" entry means no lists at
    all**: nothing is known but what the other languages vouch for.
96. **Of a Subtitle Edit fix list only the first section of each name is
    read**, and a line with no "from" is passed over.
97. **The word splitter never splits a word.** It asks the word lists
    whether they know a word and takes the answer object itself for a
    yes, so every word counts as known. What the step does do: it puts
    each line's words back together with single spaces (runs of spaces,
    tabs, spaces at a line's ends go), and counts that as a fix
    ("word_split") when it changed the line. Only with a spell checker
    and a split list.
98. **Subtitle Edit's "PartialLines" rules are read and never applied**
    (321 of the 4,318 rules in the app's own folder).
99. **A rule of the kind "word middle" is applied only when it is
    confidence-gated; a gated rule of the kind "word start", "word end"
    or "regex" is never applied.**
100. **The pipeline hands every line over with a confidence of 90.** With
    the threshold as it comes (60) no confidence-gated rule ever
    applies, and the garbage check's branch for badly read lines (below
    35) never runs: it is always asked with 100.
101. **A replacement text Python refuses** (`\q`, a group that is not
    there) **fails the line only when its rule matches.** The line then
    keeps the text as read: no fixes at all, no unknown words. In one of
    Subtitle Edit's rules the same costs that line only Subtitle Edit's
    fixes.
102. **Stray capitals at a line's start are cut only in a subtitle of
    two or more lines**; a subtitle of one line is dropped whole or kept
    whole.
103. **Of two rules with the same pattern the later one counts, in the
    first one's place** (kinds "word", "word start", "word end",
    "regex"); literal rules are all applied.
104. **The unknown words are looked for as runs of the letters A to Z**:
    a word with any other letter is taken in pieces ("café" is asked
    about as "caf"), words of one or two letters and words with an
    apostrophe are never reported. Subtitle Edit's corrector makes a
    list of unknown words too; its caller throws it away.
105. **With the debug folder on, its "low confidence" list holds only the
    pictures nothing was read from.** Every subtitle that was read is
    given 90, an empty one 0, and the list is of those below 60.
106. **Several fields of the report are never filled**: no line is ever
    flagged as low confidence (the list is always empty), an event's
    `was_modified`, `position_x`, `position_y` and `line_regions` stay
    as they start, and every event counts as positioned, so
    "positioned_subtitles" is the number of events.
107. **The spell checker's suggestions for an unknown word come from a
    dictionary opened for that word alone**: the words the fix-ups
    taught theirs for the run (the user's, the names) are not known to
    it.
108. **In the debug folder a subtitle's unknown words are listed once for
    every line they are in**; the report counts a word's occurrences
    instead.
109. **The debug folder's grouping and object files write characters
    outside ASCII as \uXXXX; the report writes them as they are.**
110. **Each line's box and text are gathered for the debug folder and
    never written** (`region_data`).
111. **A track without a single subtitle is reported as "Failed to
    parse:" with nothing after it**, like a track whose file is
    damaged.
112. **The report names its output as the track's own name ending
    ".ass"**, wherever the track is written afterwards.
113. **A track from which nothing at all is read fails** ("OCR returned no
    subtitle data"), where one might expect an empty track.
114. **With a file as Source 1, another source that is not a file is
    dropped** (a folder, a path that is not there): the job is made
    without it. The Python app says nothing; here a warning names it
    (#555).
115. **With a folder as Source 1, another source's folder that is not
    there matches nothing** and is no error; a job whose file has no
    namesake in another source simply has fewer sources.
116. **The space around a path typed into the add pop-up is dropped**, so
    a file or folder whose own name starts or ends with a space cannot
    be given as the last part of a path.
117. **Only what is added at one time is sorted**: the queue's order
    (numbers by value, letters without case) is applied to the jobs of
    one add, which then go after what is already there. Names the same
    by that rule ("Ep 2", "EP 2", "ep 02") keep the order of their
    paths.
118. **A video is a file ending .mkv, .mp4 or .m4v** in any case; a name
    that is only the ending (".mkv") is none.
119. (A language given in two letters: fixed on 2026-12-02, see "Fixed
    here".)
120. **"Analysis Complete (No Merge)" is logged twice**: by the step
    runner and by the job.
121. **A source that mkvmerge finds no audio in is set aside with a
    warning** and the job goes on without a delay for it; so is a file
    that is no media file. When that source is Source 1 the job fails
    ("Could not locate required audio streams for correlation.").
122. **A job that is only analysed chooses no tracks**, so no source
    "gives audio": in positive-only mode no global shift is applied (the
    step says "subtitle-only exception"), and a stepped source keeps the
    delay its delay mode gives, with stepping correction on or off.
123. **The sources are taken in the order of their names as text**, so
    "Source 10" comes before "Source 2".
124. (A job's id: no longer kept as the Python app has it. See "Fixed
    here", "A job's id was made of file names alone".)
125. **A saved layout is put back by place, and its rows stand as
    saved.** When a job is opened again each saved row takes the track
    that is the same number among its source's tracks of its type; the
    row keeps the id, codec, language and description it was saved
    with, even when the file now has another track there. A row with no
    track at its place is dropped without a word.
126. **A pasted layout keeps the copied job's track facts.** The check
    asks that id, codec and language are the same, track for track;
    a row's name, description and channel count come over from the
    copied job as they are.
127. **An external subtitle in a saved layout is gone when the set-up is
    opened again** (the saved rows are matched to the sources' tracks,
    and it is no source's). It stays in the file, and in a pasted copy,
    until then.
128. **A subtitle's size multiplier is what the window's number box can
    hold**: two decimals, from 0.1 to 10 (an exact half goes up: 0.125
    is 0.13). The row's own rule (not above 0, or above 10, is 1) is
    never reached: 0 is 0.1 before it is asked.
129. **The count of tracks by source and type** that every layout file
    holds (`track_signature`) is written and read by nothing.
130. **Chapters from another source need a video ffprobe calls
    progressive.** One whose field order ffprobe does not know (MPEG-4
    part 2, for one) is refused like an interlaced one.
131. **Opening a track's settings and pressing OK is not always nothing.**
    A custom language that is not in the window's list (one a pasted or
    older layout brought) shows as "Keep Original" and is gone after OK.
    To FLAC on a codec that cannot have it is taken off. But OCR and to
    ASS on a codec that cannot have them stay ticked: their boxes are
    greyed out and keep their tick, and the row is saved with them.
132. **The sync exclusions' mode and style list go when no style is
    named**: after the track settings' OK a row without excluded styles
    has the mode "exclude" and an empty list, whatever it had.
133. **To FLAC is offered by parts of the codec's id** (PCM, MS/ACM,
    TrueHD, MLP, DTS anywhere in it, and not FLAC): a lossy DTS track is
    offered too and found out when the job runs.
134. **The saved names are offered for subtitle tracks only**, and a
    saved name is removed by its exact text (adding and renaming go
    without regard to case).
135. **A reference track chosen for the job that Source 1 has not fails
    the job.** The step warns ("Invalid track index 3, falling back to
    first track"), takes Source 1's container delay from that first
    track, and then decodes the track of the number given, which is not
    there ("ffmpeg decode failed"). A track chosen for another source
    that it has not falls back to its first track and the job goes on.
    (The set-up's window offers only the tracks there are; a layout file
    may still hold another number.)
136. **Source separation asked for a source does nothing while no
    separation mode is set** in the settings: the source is measured as
    usual and nothing says so.
137. **A source's settings window opened and OK'd is not always
    nothing**: a track that is not among the source's audio tracks shows
    as "Auto" and is gone after OK. An entry that sets nothing, as a file
    may hold one, stays in the file (the menu has no "Clear" for it).
138. **A source's audio tracks are numbered from 0 in the window and in
    the settings** (their place among the source's audio tracks), where
    the rows of the set-up show mkvmerge's track ids.
139. **An external subtitle file is what ffprobe calls it.** Its codec is
    made of ffprobe's name for the first subtitle stream (SubRip, ASS and
    PGS have their Matroska ids; an `.ssa` file comes as ASS; anything
    else is "S_" and the name in capitals, "S_WEBVTT"), its language is
    the file's own tag or "und", its name the file's name without the
    ending, and it is always "track 0". The same file can be added, and
    taken, more than once.
140. **Two things are said of a file that is no subtitle file**: "ffprobe
    found no subtitle stream" when ffprobe fails or prints nothing (a
    file that is not there, an empty one), "No subtitle streams found"
    when it reads the file and finds none.
141. **A signs track can be made of a track that is not itself in the
    output**, and of the same track more than once. One made of an
    external file is gone, like the file's own row, when the set-up is
    opened again (127).
142. **For the style editor an image track is any subtitle track whose
    codec id holds VOBSUB, PGS or HDMV**, in any case of letters: a
    Blu-ray text track (S_HDMV/TEXTST) is asked to be read by OCR like a
    PGS track.
143. **A WebVTT track of a Matroska file cannot be opened in the style
    editor**: mkvextract's file is named `.sub`, which neither app reads
    ("Failed to load subtitle file"). A WebVTT file that is in no source
    opens.
144. **The preview's fonts are those of the row's own file.** A subtitle
    file that is in no source has none, though its preview plays
    Source 1, whose fonts are not taken.
145. **In the editor's table a time is cut to hundredths of a second, not
    rounded**; the characters per second are of the text without its
    override blocks, with `\N`, `\n` and `\h` as one space each and the
    spaces at both ends left out, shown without decimals (an exact half
    to the even number); a line with no length, or one that ends before
    it starts, shows "-"; the star stands before a text that has a "{"
    and a "}" anywhere, paired or not.
146. **A style's line count leaves comment lines out**, and a line whose
    style the file does not have is counted for no style.
147. **One changed control in the Styles tab writes every control's
    value to the style.** The controls cannot hold every value a file
    can (the size from 1 to 500 and the border and shadow from 0 to 20,
    each with two decimals, an exact half going up; a margin from 0 to
    9999; a switch on for anything but 0; a colour as eight hex digits),
    so the style changes then also hold what the controls made of the
    other values: a size of 600 comes back as 500, a bold of 1 as -1,
    a colour written `&HFFFFFF` as `&H00FFFFFF`. A control set to what it
    holds already changes nothing; a font name typed again, and a colour
    picked again, do.
148. **Font replacements applied give every style that is not named its
    font from the file back**, a font name typed in the Styles tab
    included. A replacement without a new name leaves its style's font
    as it is. A replaced font is in the style changes too (the font name
    differs from the file's), beside its own record.
149. **A filter taken over from an earlier visit loses the styles the
    track has not as soon as it has one the track has**; when it has
    none of them it is kept as it is until a style is ticked or
    unticked (ticking what is ticked changes nothing). A line number
    forced in or out that the track has not is kept.
150. **Every row the editor was closed on with OK gets a filter**, a
    signs track or not: the editor always hands one back (empty for a
    row that is none). A signs track is no longer marked "to be
    configured" once it has one, also an empty one; its row still says
    "Needs Config" while the filter names no style.
151. (Was: a signs track is never checked against its source. Fixed
    here on the maintainer's word, 2026-12-03: see "Fixed here".)
152. **The check of style changes counts a style as there only when a
    line uses it**: changes for a style the file defines and no line
    uses are reported as "missing styles". For an OCR row the styles
    are taken to be Default and Top, whatever the track; a row of a
    file that is in no source always reports "Source 'External' not
    found".
153. **A paste of style edits takes a style the row has edits for whole**
    (the copied values replace the row's for that style, they are not
    joined), and the warnings of a paste stay on the row until the
    set-up is closed, also after a later paste that had none.
154. **A line "overlaps" the picked line when it starts before that one
    ends and ends after it starts**; lines that only touch do not, and a
    comment is never one that overlaps (the picked line may be one).
155. **A line has "effect tags" by a short list**: `\pos(`, `\move(`,
    `\org(`, `\fad(`, `\fade(`, `\t(`, `\clip(`, `\iclip(` (spaces
    may stand before the bracket), `\k`, `\kf`, `\ko` with a digit,
    `\an1` to `\an9`, `\p1` to `\p9`, anywhere in the text (inside
    an override block or not), in any case of letters as Python's `re`
    compares them (the Kelvin sign is a k, the long s an s, the dotless
    i an i; a digit is any decimal digit). `\frz`, `\blur`, `\K` with
    no digit and `\an0` are none.
156. **The Fonts tab's lists.** "(none)" first, then every font file of
    the user's fonts folder (subfolders too) by its family's name in
    small letters. A font is shown by its full name when that differs
    from the family's, else by the family's name, with its style in
    brackets when that is not "Regular"; the script is given the full
    name in the first case and the family's in the second. A file that
    cannot be read as a font is in the list, named by its file. A style
    has a row when the file names a font for it; the row shows that font,
    not one typed in the Styles tab.
157. **A replacement whose font is in no file of the folder gets an entry
    of its own in its style's list** (the name alone), and Apply then
    hands it back with its name and without a file: a replacement made
    with another fonts folder loses its file when Apply is pressed with
    that entry still picked. Such a name is cut at its first " (" then
    ("Elsewhere (Bold)" comes back as "Elsewhere"); a font of the folder
    keeps its whole name, brackets and all.
158. **A font picked in a list is nothing until "Apply Replacements"**,
    and "Refresh Fonts" puts every list back to what is applied. Apply
    makes the replacements anew from the lists: one that a style of the
    file no longer has a row for is gone.
159. **The favourite colours' file.** An entry counts when it has an id, a
    name and a colour that is a text starting with "#", whatever the
    colour then is ("#zebra" is listed, on a black hint); any other entry
    is passed over and gone at the next save, and what else an entry
    holds is written back. A file that is no JSON gives an empty list and
    stays as it is until a colour is saved, which then replaces it. A
    colour is kept in capital letters with "#" before it; a list shows a
    colour of nine characters without its first three (the opacity), any
    other as it is.
160. **A favourite's name.** The star saves nothing for an empty name, and
    "Unnamed Color" for a name of nothing but space; the manage window's
    Save makes both "Unnamed Color". Two favourites may have one name and
    one colour.
161. **"Manage Favorite Colors" opens with its first favourite picked**
    (the list has the keyboard, and Qt then stands on its first row), and
    after a Delete nothing is picked while the line still shows the
    deleted favourite's name, unless the list is empty.
162. **"Strip Tags" on a line** takes out, in a line that has an override
    block, everything from a backslash followed by one of these names up
    to the next backslash or "}": c 1c 2c 3c 4c fn fs bord shad b i u s
    an pos move fad fade org clip frx fry frz fax fay fscx fscy fsp fe q
    r t p. So a tag one of the names starts goes too (`\blur`, `\be`,
    `\iclip`, `\pbo`, `\shad`), `\k`, `\K`, `\alpha`, `\1a`, `\a`,
    `\xbord` stay, a tag in capital letters stays, and it is done
    outside the braces as well (`C:\path\bin {\i1}x` becomes `C:}x`).
    Blocks left empty are taken out; a line without a block is left
    alone. A comment line is stripped like any other. A drawing whose
    `\p` is stripped is plain text from then on.
163. **A line's "Change style..."** offers every style of the track, and
    a comment line can be given one too.
164. **A track's own start in its file counts only for Source 1.** Every
    source's container delays are read and logged, but only Source 1's
    audio is given its own (relative to the pictures). A track of
    another source is placed by that source's one delay, measured on
    the sound of the track the analysis decoded. So a second track of
    such a source that starts at another time in the file than the
    measured one ends up off by the difference. Seen in the made job:
    Source 2's AC-3 track starts 80 ms into its file ("Track 3 (audio,
    eng): +80.0ms" in the log), and its delay is the source's -250 ms
    alone. Ported as it is (audio step, and the options before it).
165. **The audio step's last line leaves out a track whose FLAC encode
    failed.** "Done: N track(s) baked into FLAC, N cut in their codec,
    N untouched, N corrected" counts by outcome, and such a track's
    outcome is "FLAC, not done": it is in none of the four, though it
    was kept (cut in its codec, or untouched). Seen on the made FLAC
    that does not decode: two tracks, and the line adds up to one.
166. **"Convert to FLAC" can be ticked on PCM, TrueHD/MLP, DTS and FLAC
    rows only** (the set-up window's rule, ported with it). The step's
    "codec ... is not lossless" is therefore only reached by a layout
    written by hand. A DTS row can be ticked whatever its profile; the
    step then leaves a DTS track that is not DTS-HD MA in its codec and
    lists it ("DTS profile 'DTS' is not lossless").
167. **A track of floating-point PCM ends the job at its extraction**:
    mkvextract has no writer for `A_PCM/FLOAT/IEEE` ("Extraction of
    track ID ... is not supported"), and one track that cannot be
    taken out fails the whole run. The step's "floating-point PCM
    cannot be stored in FLAC" is so only reached by an `A_MS/ACM`
    track, which is taken out through ffmpeg.
168. **A stepped source and the line "Stepping correction will be
    applied to audio tracks from ..."**: the Python analysis says it
    whenever such a source gives audio, also with stepping correction
    switched off, where nothing is corrected. Not said natively (the
    correction is not built; with it switched on a warning says so).
169. **A warning from mkvmerge fails the job.** mkvmerge ends with exit
    code 1 when it finished and has warnings (2 is an error). The
    Python job takes any code but 0 for a failure: "mkvmerge execution
    failed.", the job is Failed and the file mkvmerge wrote is removed
    with the work folder. Seen on the made AC-3 track with one broken
    frame, left to mkvmerge after the app refused to cut it ("This
    audio track contains 768 bytes of invalid data which were
    skipped"): no output. Ported as it is. The maintainer, 2026-12-03:
    that is right, "there should be no warnings, and a broken AC-3
    frame is an issue". Settled: kept.
170. **A font went into the output under its work-folder name**
    ("Source 1_att_1_Test Sans.ttf" for the attachment "Test Sans.ttf"
    of Source 1), and the same font twice when two places had it: the
    Python job's way, ported at first. **No longer kept** (the
    maintainer, 2026-12-04: "1-3, and warn for 4; add an audit so we
    can catch a case of it, and have it default to the same as 3 so
    it keeps both for now"): the app's own rules are in the Done
    table under "Font attachments" (own names; a byte-identical file
    once; two files of one name both kept; one font in two files that
    differ both kept and reported by the final audit). Still open, on
    purpose: which of two files of one font is the better one. That
    waits for a real case, which the audit will now show.
171. **The result of a failed job holds no delays**, though they were
    measured. Here they stay in the result.
172. (Fixed: "Fixed here", the job's font replacement.)

173. **`time_based_bypass_subtitle_data`** (a setting no window shows,
    on by default) would make the Python job read and write every text
    row. The native job goes by its default: a row that asks for
    nothing is passed on.
174. **A size multiplier outside 0.5 to 3.0 is passed over** with a
    warning ("Ignoring unreasonable size multiplier"), where the
    operation itself takes 0.1 to 10.
175. **Video-verified sync and a subtitle file from outside that is
    synced to no source** (found by reading, not by a run: whether the
    set-up window can leave such a row is not checked). The Python pass
    gathers the sources of the subtitle rows in a set and sorts it;
    such a row's source is None there, which cannot be sorted beside a
    source's name (the step would fail), and alone gives "No video file
    for None". Here such a row is left out of the pass; its track then
    gets the line the Python plugin ends with ("Both source and target
    videos required for video-verified mode") and is not moved.
176. **A matched track's sync is not recorded on the track.** The
    time-based sync adds a record to the track's list of operations;
    the two video-verified paths a job takes (a source matched once
    for all its tracks; Source 1's own tracks) add none, so "Track N
    complete: K operations applied" counts one less there. Ported as
    it is.
177. **An OCR report that cannot be written fails the reading.** The
    Python job's OCR saves its report into the logs folder and takes a
    failure there for a failed OCR ("[OCR] ERROR: [Errno 2] No such
    file or directory: ..."): the image track is then kept as it is,
    without text. Seen when the logs folder was not there. Here the
    logs folder is the app's own and is made when it is missing.
178. (Fixed: "Fixed here", the image track kept beside its OCR'd text.)

179. **An image row is moved in the app only when a text row would be
    read**: with the default settings (time-based, the delay left to
    mkvmerge) a PGS or VobSub row is passed on untouched, like a text
    row that asks for nothing. Ported as it is.
180. **Another source's chapters are late by the global shift when
    there is one.** Only for a job that takes its chapters from
    another source than Source 1 AND has a global shift (the sync mode
    that allows no negative delays, with a source that needs one); a
    job with "allow negative" has no global shift and is not touched,
    nor are Source 1's own chapters. The other source's chapters are
    moved by that source's delay and then by the global shift, but
    the delay the chapters step reads is the one that already holds
    the global shift, so the shift is counted twice. Seen on a made
    job: a source 250 ms ahead of Source 1, everything moved 250 ms
    later; its chapter authored at 12.500 s belongs at 12.500 s of the
    output and is written at 12.750 s (the log says "Donor offset:
    +0.000ms", then "Shifting all timestamps by +250ms"). The same
    holds for the offset a frame match gives (it holds the shift
    too). Ported as it is: the fix would be to take the shift out of
    the offset before it is used. **The maintainer, 2026-12-04: to be
    fixed, later** ("we'll deal with that fix later"): one of the
    things to come back to once the job's steps are done, with the
    font attachments (item 170). **The maintainer, 2026-12-04, when
    it came up again: left as it is** ("don't worry about it, I don't
    use positive only"). A job that allows negative delays has no
    global shift, so its chapters from another source are right as
    they are: moved by the frame match's value where there is one,
    else by the audio's delay.
181. **A chapter file with an XML namespace, or one that is not
    well-formed, is not handled as Python handles it.** mkvextract
    writes neither. Python's code for a namespace builds element
    names that match nothing, and its reader goes on past faults in a
    file; here a faulty file is an error (message 503) and the job
    goes on without chapters. Comments inside the document are
    dropped by the writer (Python keeps them); the one mkvextract
    writes, before the root, is kept.
182. **The final audit calls some untouched tracks transcoded.** Its
    codec check knows a list of name pairs (mkvmerge's codec id,
    ffprobe's codec name); a codec that is not on it is reported as
    "Codec mismatch" though nothing was changed. Seen on the made
    jobs: MP2 ("expected A_MPEG/L2, actual MP2"), ALAC, SSA (which
    ffprobe calls "ass"), and MPEG-4 video from an AVI ("expected
    V_MS/VFW/FOURCC, actual MPEG4"). It affects only the audit's
    count and log, not the output. Ported as it is.
183. **The final audit asks for the video's display shape to be the
    same text.** On the made files (MPEG-2, 720x480 shown as 16:9)
    every job gets "Display aspect ratio mismatch! Source: '16:9',
    Output: '427:240'": mkvmerge stores the shape as a whole number
    of pixels (854x480), and ffprobe then prints 427:240, 0.08 % off
    16:9. Whether a file of the maintainer's gets this line depends
    on how its own container stores the shape. Only the audit's count
    and log. Ported as it is.
184. **Two figures of the audit are always 0.** The check of lines put
    at 0 prints "Delay applied: +0.0ms" (it reads a figure no sync
    result carries), and the "FrameLocked" check lists every synced
    track with 0 events, 0 changed, 0 adjusted and says all is well
    (its figures were those of a sync mode that is gone). Ported as
    they are.
185. **The audit's attachment sizes.** An attached file is "corrupted
    ... likely truncated" when the output's copy is under 100 bytes
    and not the same size, also when it grew (50 bytes planned, 99
    found); a planned file of 0 bytes is "within tolerance" at any
    size. Ported as it is.
186. **The audit finds an audio row's stream by what the row holds.**
    Of two rows that hold exactly the same (the same track added
    twice, with the same settings) both are compared with the first
    one's stream of the output. Ported as it is (the rows are
    compared field for field here too).
187. **A tool's answer that is no JSON** is said in other words here
    ("[ERROR] Failed to get ffprobe metadata: the answer is not
    JSON"; the Python line ends in its JSON reader's own words). The
    file is then passed over, as in Python.
188. **The audit reports missing chapters where none were asked
    for.** With the set-up's chapters on "None" and a Source 1 that
    has chapters, the chapters check says "Chapters intentionally
    suppressed" and then "Source file had chapters but they are
    MISSING from the final file", as a finding (on every made merge
    without chapters). Only the audit's count and log. Ported as it
    is.
189. **The audio sync check does not know how every codec is cut.**
    For a delay before 0 it works out what mkvmerge's cut leaves by a
    fixed frame length per codec, and holds a track mkvmerge cut
    itself against that: on the made merges a Vorbis track
    ("calculated +6.000ms vs actual +17.0ms") and an ALAC track
    ("expected -250.0ms vs actual +6.0ms") are reported though they
    are where mkvmerge puts them. Tracks the app cuts are not looked
    at by this check (the passthrough check has them). Ported as it
    is.
190. **What the Python audit says of its own faults is not carried.**
    A check that fails on a value it did not expect (a codec id that
    is null, a sample rate that is no number) is caught by the Python
    audit and reported as "auditor crashed with ..."; and where a
    check catches a fault itself the line ends in Python's own words
    for it. Here such a value is passed over or read as nothing, and
    the lines for a file that cannot be read are worded here. A
    chapter file that is not well-formed is "Could not verify
    processed chapters" with expat's words. The two patterns of the
    subtitle formats check take ASCII digits only.
191. **A track's JSON dump never reaches its OCR debug folder.** With
    the OCR debug setting on, the Python job means to put a copy of a
    track's data (`subtitle_data.json`) into that track's OCR debug
    folder, and looks for the folder in the logs folder alone; in the
    app the folder lies in the job's debug folder
    (`debug/ocr_debug/`), so the copy is never made. (It was made in
    the reference runs before part J9, which ran the job without its
    debug folder.) The dump itself is in the job's work folder, which
    is removed at the job's end. Ported as it is.

192. **A changed rule is found by its pattern alone.** "Update
    Selected" changes the first rule that has the picked row's
    pattern, whatever its type: with two rules of one pattern (a
    "word" rule and a "literal" one), picking the second and updating
    changes the first. (Deleting goes by pattern and type and takes
    the right one.) Ported as it is.
193. **A rule cannot be turned off in the window, and comes out on.**
    The rule file has `"enabled"` for every rule; the window has no
    control for it. A rule that is off in the file is shown like the
    others, is left out by "Export to File...", and is on again once
    "Update Selected" has been used on it. Ported as it is.
194. **A rule file or word list that cannot be read is written over.**
    A `replacements.json` that is no JSON counts as no rules, a word
    list that is not UTF-8 as no words; the first rule or word added
    then writes the file with that one entry. What was there is kept
    once, as the `.bak` beside it, and is gone at the second save.
    Ported as it is. (The native rule file reader is stricter than
    Python's in one place, recorded with part 6f 4b: a rule whose
    pattern, replacement, type or description is no text makes the
    whole file unreadable.)
195. **What a save does not keep of a word list.** The file is written
    as one comment line, an empty line and the words by their lower
    case, with no line end after the last: comment lines a user put
    into it are gone at the first save. A word typed with "#" in front
    is added and written ("Added '#word'"), and is a comment from then
    on. The first word of an imported file that starts with a byte
    order mark keeps that character (U+FEFF) in the list's file. The
    count lines say "1 words" and "Imported 1 rules". Ported as they
    are.
196. **The Word Lists tab acts on a list's name, not on its row.** A
    tick and a move look the list up by the row's name and take the
    first of that name in the settings file: with two lists of one
    name, ticking or moving the second changes the first. Moving a
    row past one of the same order number changes nothing that shows
    (the two numbers change places). The tab's text speaks of an
    "Enabled" tick and has no column for it: a list can be turned off
    only in `ocr_config.json` itself. "Reset to Defaults" removes that
    file. The first tick or move writes the file with every list in
    it. Ported as they are.

197. **What the kana table makes of some readings.** A long vowel
    mark repeats the vowel before it ("コーヒー" is "koohii"); a small
    tsu at a reading's end,
    or before something that is no kana, is dropped; a kana the table
    does not have (ゐ and ゑ it has; ヶ, ゔ, the half-width katakana
    not) stays in the word as it is, and since it is a letter the word
    goes into the list with it. A reading with a middle dot or a space
    is no word. JMdict's own entity names in other elements do not
    matter; an entity that is not declared ends the build ("Error:
    undefined entity: ..."). The list of 118 added words is the Python
    code's own, as written there. Ported as they are.
198. **Stepping, from the groups to the edits: what the rules leave
    open.** (a) The edit list starts from the delay of the group that
    begins first among *all* groups of the kept analysis, also one the
    checks threw out (filtered mode), while the stretches are made of
    the checked groups only. (b) A stretch given back by the noise
    recovery is put last whatever its place in the file, always runs
    from the *last* group's end, and so runs backwards when its windows
    lie before that; only one group of windows is ever given back, and
    the source's time is worked out with the first group's delay. (c)
    A cut is held against the length of its piece, but not for the
    last piece, which has no end to hold it against. (d) Two cuts at
    one time, or cuts out of order by a rounding, are refused with the
    words for a cut that is too long ("shorter than the 0-sample
    cut"). (e) The delay at the start is put in to the sample however
    small, a later growth of 10 ms or less is not: the Python code
    says so on purpose (the groups' own unsteadiness). (f) The chapter
    marks are read with ffprobe, not with mkvextract as the chapters
    step reads them, and a failed read is no chapter marks, silently.
    Ported as they are.
199. **Stepping, the place to cut: what the rules leave open.** (a)
    Silence is looked for in whole 20 ms windows on a grid that starts
    where the search starts (5 s before the stretch, cut down to a
    whole sample), so a silence is found up to 20 ms later and shorter
    than it is; the last whole window before the search's end is not
    looked at, and a silence that reaches it is taken to run to the
    end. (b) The second search at -50 dB is made only when the first
    finds nothing at all: a silence too short for a small correction
    stops it. (c) The cut is put at the silence's start, not its
    middle. (d) A sudden loud moment near the cut is noted and changes
    nothing; it is looked for where the cut was before it was moved to
    a zero crossing. (e) The zero crossing taken is the sample before
    the change of sign, so at a silence's edge the last sounding sample
    lands on the far side of what is put in. (f) Without any silence a
    keyframe never moves the cut, and nothing is said. (g) The keyframe
    nearest the cut is the only one tried: when it lies outside the
    silence, another one inside is not looked for. (h) Source 1's
    packets are asked of ffprobe once for every stretch. (i) A track
    loud at the cut is reported and the cut stays, as the Python code
    says on purpose; the quietest place is searched in the silence
    only. (j) In the Python job the other tracks are looked at only
    when the speech detector is on and its model there (the map of
    tracks is made only then). Ported as they are; the command looks at
    the other tracks always, and the job will do as the Python job does.
200. **Stepping, scene cuts: what the rule takes for one.** (a) A scene
    cut is any frame whose brightness counts differ by more than 15 %
    from the frame before. A fade is a row of such frames, one "cut" a
    frame; a moving picture gives them too (a moving test picture at 24
    frames a second: about four a second); and in a coarse encode the
    keyframes of a still picture do (a made H.264 clip at crf 32 with a
    keyframe every 5 s: a "cut" at each). (b) The cut that counts is
    the first, in the order of time, that lies in any silence or within
    half a second of one, real or not; the others are not weighed
    against it. (c) A cut up to half a second before a silence counts
    as meeting it from the silence's start, so the place is then the
    silence's start, written as "at video+audio overlap". (d) A cut up
    to 50 ms past a silence's end meets it with no length; the place
    then lies outside the silence and the silence's start is taken.
    (e) A frame's time is its number over the clip's frame rate, not
    its own timestamp: in a file with frames left out or of changing
    rate the two part ways. (f) Of a 10-bit picture only values up to
    256 are counted (its darkest quarter), and "black" stays "a mean
    under 20", which a 10-bit picture's black (64) is not. (g) The
    frame at the first time looked at is never frame 0, and the frame
    at the last time is not looked at. (h) The first frame looked at
    is compared with nothing, so a cut exactly there is not seen.
    Ported as they are.
201. **Stepping, the speech detector: what the rules leave open.** (a)
    Finding speech changes nothing: it is said, and the cut stays. (b)
    A stretch of speech ends one piece (32 ms) after its last piece
    that is speech, so a single such piece counts as 64 ms; the last
    whole piece of the audio is never asked. (c) The level is taken
    from the 100 ms that begin one second into the two seconds decoded:
    at the place, unless the place is in the file's first second (then
    the two seconds begin at 0 and the 100 ms are from 1 s on) or the
    file ends inside them (then it is the last 100 ms there are). (d)
    A track under -70 dB is "SILENCE" whatever the model says. (e) A
    track that does not decode is "DECODE_ERROR" and gets no line. (f)
    The tracks are asked where the cut is before it is moved to a zero
    crossing or a keyframe. (g) The level's limits are fixed (-100,
    -70, -40 dB). Ported as they are.
202. **Stepping, frame refinement: what the rules leave open.** (a) The
    seam is the first frame that matches strictly "after"; frames that
    match both ways (black, a fade, a still) are passed over, so across
    black the place becomes the first picture after it, which may be a
    second and more from the audio's place (on the real pair: +1.46 s).
    That is harmless while it stays inside the silence, which is the
    one thing held against it. (b) A place with no silence found is
    held against nothing. (c) The two windows are five seconds long and
    three seconds from the place, fixed: a seam more than three seconds
    from the audio's place lies in a window and makes it unsure, and
    another change of delay within eight seconds does the same. (d) A
    window is "sure" at a mean likeness of 0.85; a place whose window
    is under it keeps the audio's time without more being tried. (e)
    The jump is held against the audio's within one frame, the two
    distances themselves against nothing (on the real pair they are a
    frame off the audio's delays each, and agree in their difference).
    (f) A frame's time is its number over the frame rate, and the frame
    rate is the source's (from its properties), also for Source 1's
    frames. (g) After a place is moved, its time on Source 1's line is
    left as it was. (h) The sizes are not settings. Ported as they are.
203. **Stepping, the two checks: what the rules leave open.** (a) The
    check of each cut stops nothing: a cut that does not line up is a
    note, and only the trial track decides. (b) A window that matches
    10 % or less says nothing, so a cut in silence on one side is not
    checked on that side. (c) A window's place is cut down to a whole
    sample, and one that would begin a little before the file's start
    (under a sample) begins at it. (d) The best match is looked for 50
    ms either way and no further: a side that is 70 ms off shows as
    whatever small match those 50 ms hold. (e) The check is made only
    when the source's own audio is at 48 kHz, the rate Source 1's is
    decoded at; a 44.1 kHz source is not checked. (f) The trial track
    is looked at from 5 % to 95 % of the file: a last part that begins
    after that (on the real pair the fourth part, from 23:31 of 23:44)
    is in no window of it. (g) The trial track's limits are fixed (20
    ms for the median, 15 ms for the scatter; 100 and 500 for a trial
    of a correction with pieces left out, which no caller asks for).
    (h) The median is of the windows' whole milliseconds. (i) The trial
    track is one channel of the track the analysis used, encoded to
    FLAC and decoded again before it is correlated. Ported as they are.

204. **A stepped source's subtitles alone, and no edit list: the job
    fails.** Read in the code and reached by no made job: with none of
    a stepped source's audio in the output, a correction that ends
    without an edit list (no place found, one part only) fails the job
    ("Stepping correction (subs-only) failed ... No EDL stored for
    subtitle adjustment"). Ported as it is. (The other half of this
    item, a stepped track with "convert to FLAC" ticked, is fixed:
    "Fixed here".)

205. (Fixed: "Fixed here", the zero-crossing snap of a cut.)

206. **A stepped source's moved subtitles lose the source's own delay.**
    A line is moved by how much the delay has changed since the first
    part; the sync is then left out, and mkvmerge is told to apply no
    delay to the track ("delay embedded in subtitle file"). So the
    first part's delay is in the track only when it is 0, as in a job
    whose global shift makes this source's delay 0; with negative
    delays allowed, or another source the earliest, every line is the
    first part's delay off (250 ms on the made job; the relative moves
    between the parts are right). Found by reading the written file
    (`tests/test_gpu_job_stepping.py`, `LINES_AS_WRITTEN`). The Python
    file says of the operation that it needs review; the maintainer's
    own settings have both subtitle switches off. Ported as it is. The
    maintainer, 2026-12-05: "we never had that working correctly ... so
    i always have it off"; both switches are off here unless set on
    (in the Python app they are on unless set off), and image subtitle
    tracks are not moved by the edit list at all, there or here.

207. **Stepping in the job: what else the order of the Python step
    means.** (a) The other audio tracks of the source are looked at
    where a cut falls (their level, and the speech model's word) only
    when the speech model is there: with "Silero VAD" off, or no model,
    neither look is made. (b) The correction detects both videos'
    properties itself, and video-verified sync detects them again (the
    lines appear twice). (c) The source is noted for correction, and
    its analysis kept, whether or not stepping correction is on. (d) A
    corrected track's codec id is written "FLAC", not "A_FLAC". (e) The
    edit list is found on the track the delays were measured on and
    made on every audio track of the source, whatever its codec or its
    own container delay. Ported as they are.

### Fixed here: the Python app is wrong

**The final audit says which checks it could not make** (found by a
code review, 2026-12-17; built on the maintainer's word). When ffprobe
gives no answer for the output, the eight checks that need it (video
metadata, Dolby Vision, object audio, codec, channels, audio quality,
audio length, black bars) were passed over without a word, and the audit
could end "PASSED - NO ISSUES FOUND". Now a warning after the checks
names the ones that were not made, so the job has a note. The audit's
reference runs the Python auditor with the same warning put in
(`fixed_here.apply_audit`); its two cases of an output ffprobe cannot
read are the only ones that changed.

**A Source 1 reference track picked in the set-up gives the delays its
own start** (found by a code review, 2026-12-17; built on the
maintainer's word). Another source's delay is what is measured against a
Source 1 audio track plus that track's start in the file. With a track
picked in Source 1's Correlation Settings ("Use as Reference"), the
Python job measured against it but added the start of the first track
of the analysis language; and stepping correction found and checked its
seams against that first track. Here both are the picked track. Without
a pick nothing changes (the same track either way: the job and stepping
references are as they were). Tried on the made Source 1 whose
Commentary track starts 120 ms late: picked, the delay carries the
120 ms (and AC-3's 256 samples of decoder delay), where it was lost.

**A signs track's end check no longer takes its full track's place**
(found by a code review, 2026-12-17; built on the maintainer's word). The
final audit says of every text track whether its last line ends before
the video does. The Python job kept each result by "<source>_t<track
id>", which a signs track made from a track shares with it: the signs
track's result replaced the full track's, and the full track was never
reported. Here a made track's result is kept apart ("_gen", as the frame
audit's name already has it), and both are reported. Only the audit's
report changes; neither track's content does. The merge references were
made again with the same rule put into the Python app (`fixed_here.py`):
the one case with a signs track now has the full track's line too, and
nothing else of any case changed.

**The Ogg Opus reader checks the pages it takes** (the maintainer's
ruling, 2026-12-05: Opus is what he has when a dub exists nowhere
else, "so maybe we should fix that so long as it doesn't affect or
break anything else"; were items 8 and 9). An Opus track is read page
by page before the app cuts it in its own codec. The Python reader took
every page as it came: it checked no checksum, no page number and no
"goes on" mark, so a damaged page was cut and written like a sound one,
a missing page was not noticed, and a file that ends inside a page gave
short packets. Here a page is taken only when all of it is there, its
checksum is right, it is the page after the last one, and it goes on
with a packet exactly when the last page left one open. A file that
fails is refused with the reason, which is the cut's usual way out: the
job warns, lists the track, and mkvmerge moves it as before. Sound
files are read exactly as before (the jobs and merges that cut real
Opus tracks are unchanged). The references are the Python reader with
the same check in front of it (`fixed_here.py`), 10,141 cases.

**Three small things of the track list and the extraction** (the
maintainer's ruling, 2026-12-05; were items 5, 6 and 7). (a) A failed
extraction's report suggests an `mkvextract` command for each failed
track; the Python app took the track's id back out of the report's own
line, where a track named "Signs ID 9, Songs" gave 9 for track 2. Here
it is the track's id. (b) A tool's complaints come in the same text as
its answer; one complaint from ffprobe (seen on a real file: an
attached picture that is no valid JPEG) made the answer unreadable and
every track of the file was listed without resolution, frame rate, bit
rate or profile. Here the track list reads the answer out of the text
(from the first line that begins with "{" to the last "}"). The other
readers of ffprobe's JSON are as they were (`docs/later.md`). (c) A
video's level was shown by the number's first two digits whatever the
codec: right for H.264 (41 is 4.1), wrong for HEVC (153 is 5.1 and was
shown "L1.5"), and "L-.9" for a level ffprobe does not know. Here HEVC
is counted in thirtieths, AV1 by its place in its list, the others in
tenths, and an unknown level is not shown. The references
(`track_list.json`, `extract.json`) are the Python app with these put
right in place (`fixed_here.py`).

**The job's font replacement gives each named style its font** (the
maintainer's ruling, 2026-12-05: "that seems like a bug"; was item 172
of the kept list). A row's font replacements are kept by style name;
the Python job hands that record to an operation that looks a style's
*font name* up in it, so it changed nothing ("Replaced fonts in 0
style(s)") and the new names reached the output only because the style
editor also writes them into the style changes. Here the step gives
each named style its new font (`subtitles::apply_font_replacement_by_style`),
and no longer depends on the other record.

**The image track kept beside its OCR'd text is moved like any image
row** (the same day: "it is a real track ... it should be doing the
same as a normal track does and use the video verified result and its
fall back"; was item 178). The Python job adds the kept original after
the subtitle rows have been gone through, so mkvmerge always moved it,
by its source's delay rounded to the millisecond. Here it goes the way
an image row of its own goes: moved in the app on Source 1's frames by
the delay its source's subtitles get (the pictures' in video-verified
sync, the audio's where that falls back), or left to mkvmerge in plain
time-based sync, where such a row is left to it too (item 179).

For both, the references are the Python app run with the rule put right
in place (`tests/reference/fixed_here.py`, which `gen_job.py` and
`gen_merge.py` now apply as well).

**The zero-crossing snap of a stepping cut** (the maintainer's ruling,
2026-12-05). A place to cut is moved to the nearest zero crossing, so
that the splice does not click. A crossing lies between two samples;
the Python rule gives the first of the two as the cut, which leaves
that sample on the far side of it. A cut put at a silence's first
sample was so moved one sample (0.02 ms) back into the sound: with a
removal the last sample before the silence was cut away, with an
inserted silence it was left behind the insert. Found by holding
corrected tracks against the made programme sample for sample. Here the
cut is the second of the two samples (`src/stepping/boundary.cpp`).

**A stepped track with "convert to FLAC" ticked** (the same day: "it
should use the converted track and also keep the original"). The
corrected track is a FLAC made from the original in one encode, and the
original is kept beside it; but the Python audio step's check counts a
ticked row as done only for the FLAC route, and ended the job ("flagged
for FLAC conversion but neither converted nor recorded as
skipped/failed"). Here a corrected track answers the tick
(`src/engine/audio_step.cpp`).

For both, the references are the Python app run with the rule put right
in place (`tests/reference/fixed_here.py`).

**Resample, Strip Tags and a line's "Change style..." reach the output**
(the maintainer's ruling, 2026-12-03; the run and the reasons are under
"Confirmed by a run" in the style editor's part). In the Python app the
job's output keeps the script's resolution after a Resample while the
styles are scaled (the text comes out at the wrong size), and stripped
tags and a line's new style are in the preview only. Here they are a
record of the row and the layout, applied to the file by the function
the editor shows the track with. "Strip Tags" also acts at all: the
Python tab works on a selection that nothing sets.

**A_MS/ACM audio with chosen tracks extracted the wrong track** (decided
2026-11-13: fixed in the native code; the Python app is unchanged).

- **A two-letter analysis language chose one track and decoded another**
  (maintainer, 2026-12-02: "it should pick the first matching one; en
  and eng are the same"). The Python app turns "en" into "eng" only
  where it looks for the track to decode; where it chooses the track
  (for Source 1's container delay, and the track of the other sources)
  it compares the code as typed, "en" matches no track and the first is
  taken. With a file whose first track is another language the job
  measured two tracks that do not belong together (it fails in the
  reference case). Here the language is made a three-letter code once
  and used everywhere, so "en" and "eng" give the same job; so does a
  code in capitals or with spaces around it. (`src/engine/analyze.cpp`;
  the test takes the three-letter case's answer for the two-letter one.)

- **What the Python app does.** `extract_tracks` hands A_MS/ACM audio to
  ffmpeg as `-map 0:a:N`. ffmpeg's N counts all the file's audio tracks; the
  Python code counts only the tracks being extracted. The two agree only when
  every audio track before the A_MS/ACM one is extracted too.
- **It is the normal path.** The pipeline's extract step always passes the
  chosen track ids, and every other caller passes a single id. The "every
  track" call, where the count is right, is not used by the app.
- **Shown on a real file** (audio ids 1 to 4: AC-3 440 Hz, A_MS/ACM 880 Hz,
  AC-3 1320 Hz, A_MS/ACM 1760 Hz), identifying each extracted file by its
  tone. Python app: every track chosen, all four right; only id 4 chosen,
  it extracts 440 Hz (id 1's audio); ids 2 and 4 chosen, it extracts 440 and
  880 Hz; ids 3 and 4 chosen, id 4 comes out as 880 Hz. No error or warning
  in any case.
- **The history gives no reason for it**: the count was written after the
  chosen-tracks test in the first version of this code (2025-09-06).
- **The Python app stays as it is** (the maintainer's decision, 2026-11-13:
  no changes to it during the rewrite). It still extracts the wrong track in
  this case, the deployed copy included.
- **The fix.** The native code counts every audio track of the file, chosen
  or not. On the same file every selection gives the right tone, and
  `tests/test_tools_real.py` checks six selections byte for byte against the
  stream ffmpeg extracts when named directly. Putting the Python order back
  fails five of them.
- **In the reference comparison** the two affected cases are listed in
  `PYTHON_IS_WRONG` in `tests/test_tools_reference.py`, with the Python line
  and the line the native app must log instead; everything else in those
  cases must still match.

**The encoding of a subtitle file was found by trial** (decided 2026-11-14
with the maintainer: the native reader finds it properly, by rules other
subtitle tools use and with published tables; the Python app is unchanged).

- **What the Python app does.** The reader tries a list of codecs in order
  and takes the first that raises no error. For ASS: UTF-8, UTF-16 (three
  ways), Shift-JIS, GBK, GB2312, Big5, cp1252, Latin-1. For SRT: UTF-8,
  UTF-16, cp1252, Latin-1. No error is not the same as the right codec:
  - almost any even count of bytes is valid UTF-16, so an ASS file in
    Shift-JIS, GBK, Big5 or cp1252 of even length is read as UTF-16:
    nonsense characters, no section, no styles, no lines, and no error
    (the same Japanese file as Shift-JIS gives 4 lines at 223 bytes and 0
    at 222);
  - a UTF-16 file with its byte order mark keeps the mark as a character
    in front of the text: "[Script Info]" is then no section, and in an
    SRT file the first subtitle is dropped;
  - an SRT file in Shift-JIS, or any file in an encoding that is not on
    the list (Windows-1251 Russian, Windows-1250 Polish, EUC-KR, ...), is
    read as cp1252 or Latin-1, which accept every byte: the lines come out
    as accented nonsense, with no warning;
  - the file was then written in whatever codec had been settled on, and
    mkvmerge (which the app never tells the encoding) takes text subtitles
    for UTF-8.
- **None of it shows on a UTF-8 file**, which is what Aegisub and Subtitle
  Edit write and what all 262 real files under the Tests folder are.
- **What the native reader does** (`src/subtitles/detect.h`), in the order
  Subtitle Edit uses:
  1. a byte order mark decides (UTF-8, UTF-16 and UTF-32, either byte
     order) and is dropped;
  2. a file of 64 bytes or more with a zero in over 40 % of the bytes at
     one end of each pair and under 2 % at the other is UTF-16 without a
     mark;
  3. bytes that are well-formed UTF-8 are UTF-8;
  4. anything else is shown to uchardet (the detector mpv and VLC use, and
     the one Subtitle Edit falls back on) and decoded with the Encoding
     Standard's table for its answer;
  5. when it has no answer, or names an encoding the standard has no table
     for (the DOS code pages 852 and 855 among them), the file is read as
     windows-1252, which accepts every byte.
- **The tables are the published ones**: the Encoding Standard's index
  files (`libs/encoding`), which web browsers follow and which hold the
  wide, Windows forms of Shift_JIS, GBK and Big5 that real files are
  written in. The first version of this piece generated its tables from
  Python's codecs, to give the Python reader's answers byte for byte;
  with the trial list gone there was nothing left for them to match, and
  `src/base/pycodecs` was removed.
- **Steps 1 to 3 are certain; step 4 is a judgement, and the app says
  so**: message 804 in the log names the encoding it settled on (as a
  warning when it is the stand-in of step 5), and message 805 warns when
  bytes that are no text in the file's encoding had to be replaced. `vsg
  sub-info` reports the encoding, how it was found, the detector's own
  answer and the count of replaced places.
- **What is written is always UTF-8**, with a mark (kept behaviour 26),
  whatever the file was read from: that is what mkvmerge expects.
- **One exception to step 3.** ISO-2022-JP writes Japanese in 7-bit bytes
  switched by escape sequences, so such a file is valid ASCII. A file with
  no byte above 0x7F that holds an escape byte is shown to the detector,
  and read as ISO-2022-JP only when that is its answer (text with terminal
  colour codes stays UTF-8).
- **Checked.** Lines of dialogue in 14 languages, as ASS and as SRT,
  written in 21 older encodings and in UTF-16 and UTF-32: each of the 119
  files reads to exactly what the Python app reads from the same text as
  UTF-8. The rules one at a time, with their edges, in
  `tests/test_subtitle_encodings.py`. Every UTF-8 file reads as before:
  the reference cases and the real files are identical to the Python app.
- **What it cannot do.** A judgement needs text to judge by: one accented
  word can be called the wrong one of two similar code pages (the tests
  pin "caf\xe9" coming out as ISO-8859-2, where the letter happens to be
  the same). Whole subtitle files have been right in every case tried.
- **In the reference comparison** a file that is not UTF-8 is listed with
  the Python app's answer for its UTF-8 twin, so nothing of the Python
  app's wrong reading is pinned anywhere.

**Four Blu-ray OCR settings did nothing** (found 2026-12-01; wired in the
native code, all off by default, so a run with the settings as they come
gives what the Python app gives).

- **What the Python app does.** The options dialog has "keep bottom
  dialogue colours", "keep top dialogue colours", "keep positioned
  colours" and "save object crops", and the settings file keeps them. The
  function that hands the OCR settings to the pipeline
  (`_build_ocr_settings`) does not pass these four on, so the pipeline
  always reads them as off, in a job and in a subprocess alike.
- **Here.** `ocr.pgs_keep_bot_colors`, `ocr.pgs_keep_top_colors`,
  `ocr.pgs_keep_pos_colors` and `ocr.pgs_save_object_crops` reach the
  code they are for. What that code does was compared with the Python
  pipeline's by handing it the four keys directly (two cases of the
  reference).

**A job's id was made of file names alone, so two batches with the same
file names shared their layouts** (maintainer, 2026-12-02: "that can't
happen": every batch's files are named 1.mkv, 2.mkv, ... or s1e1, ...).

- **What the Python app does.** A job's layout is kept under an id made
  of each source's name and its file's name, without the folder
  (`generate_job_id`). Two jobs whose files are named alike in other
  folders (another show, another season) have one id and one layout
  file. It did not show there: its queue held one batch at a time.
- **Here.** The id is made of each source's name and its file's whole
  path. A batch's jobs are its own: setting one up, removing one or
  pasting a layout touches no job of another batch. The same files
  named another way (a slash at the end, a ".." in the path) are the
  same job. Everything else a layout file holds is still the Python
  app's (`tests/test_layouts.py` compares the files without the id).

**A signs track was never checked against the track it is made of**
(found 2026-12-02 reading the queue's code, confirmed by a run of its
check on a row as the set-up window makes one; maintainer, 2026-12-03:
the signs track "is a phantom track until it's created for real, so the
check really doesn't do anything different than the original one because
it'd have to check the non generated one even if that main track it's
made from isn't merged").

- **What the Python app does.** The queue's check of a signs track
  compares the styles of the track it is made of with the list the row
  carries of the styles that track had when the filter was set up
  (`original_style_list`): styles that are only gone bring the list up
  to date, new styles are a warning, and the filter's own styles that
  the track has not are named. But nothing in the app writes that list:
  the set-up window saves it as it finds it, empty, and with an empty
  list the check is passed over whole. A layout with a signs track
  pasted onto an episode whose styles are named otherwise gives no
  warning, and that episode's signs track comes out without its lines.
- **Here.** When a signs track's filter is set (the editor's OK:
  `set_style_edits`), the styles that the lines of its source track use
  are written to the row. The check then runs as the Python code has it,
  against the source track taken out of the job's file, whether or not
  that track is itself in the output: when the layout is saved or
  pasted, and when the jobs are listed
  (`test_a_signs_track_is_checked_against_the_track_it_is_made_of`: two
  episodes, the layout of the first pasted onto the second).

**The style editor opened a second time on a row lost the first visit's
style changes** (found 2026-12-02 reading the code, confirmed by a run:
`reopened` in `tests/data/editor_rules.json`; put to the maintainer
2026-12-02; no answer on it yet).

- **What the Python app does.** At OK the editor saves its result over
  the file it was given, and the set-up window gives it that same file
  when "Style Editor..." is pressed on the row again in the same window.
  The editor takes the values in that file, which already hold the first
  visit's changes, as the file's own, and hands back only what differs
  from them. With nothing changed the second time it hands back no style
  changes, and the row's are removed; with something changed, only the
  new change is kept. (A new set-up window takes the track out afresh,
  so it does not happen across windows.)
- **Here.** The file that is taken out is never written to. The editor
  opens on the track as its file has it with the row's style changes put
  on it, and what it hands back is everything that differs from the
  file: the first visit's changes and the second's
  (`test_the_editor_opened_again_keeps_the_first_visits_changes`,
  `test_a_rows_steps_are_saved_and_the_editor_opens_with_them_again`).

**A tick on Default or Forced below a row that has it did nothing, a
Default could not be unticked, and Move Up / Move Down broke the row**
(found 2026-12-02 while the set-up window was run without a screen for
the reference; maintainer, the same day: "those sound like fixes so
that's fine").

- **What the Python app does.** A click on a row's Default asks the rule
  for "one Default per type" with the clicked row as the one to prefer,
  but the rule walks the rows from the top and stops at the first that
  either is that row or already has Default. So with Default on the
  first audio track, a tick on the second is taken away again; "Make
  Default" on it does nothing; and a click that unticks the first
  Default ticks it again. The Default can only move up. Forced is the
  same for a tick below the subtitle that has it (unticking works).
  "Move Up" and "Move Down" (the row's menu, Ctrl+Up, Ctrl+Down) take the
  row out of the list and put it back, which loses the row's widget: the
  row is blank, and OK then stops with an error, so nothing can be saved
  from that window. Dragging works.
- **Here.** The row that is ticked gets it (the others of its type lose
  it); unticking leaves none (an audio track is still made Default when
  the set-up is saved with none, as in the Python app); a row moves up
  and down by the menu and the keys as by a drag. The reference's steps
  leave those clicks out, and `python_defects` in `tests/data/layouts.json`
  records what the Python window does with them
  (`test_what_the_python_window_does_wrong_is_not_done`).

### Differences from the Python app, on purpose

- **The picture map** (experimental, 2026-12-10; `vsg picture-map`,
  `vsg picture-map-apply`; nothing in a job uses it yet). The app's own:
  no Python file behind it. For an interlaced or telecined Source 1 it
  finds on which half of which stored frame every frame of another
  release's video begins (both videos read through twice by our ffmpeg,
  held against each other by the GPU worker, the other's frames crossed
  off in order), and moves a text subtitle's times by that, each written
  inside its half. Worked out as scripts on the maintainer's discs and
  encodes; the app's code gives the scripts' result frame for frame on
  Yumeria's two DVDs and its encode and on Princess (three parts), and on
  Samurai's fansub but 30 of 34,771 frames (our ffmpeg 9.0.2 scales
  another picture size not quite as the system's 7.1.5, which the scripts
  ran on). After that its times were made whole numbers (1/240000 s, "a
  frame that begins exactly at a time is on screen") and its stills for
  the laying are spread evenly over the video: no frame moves on the disc
  pairs, 2 and 57 on Samurai, 375 of 35,330 on Yumeria's encode with the
  same score against the changes read by eye. OpenCV is included by
  `src/analysis` as well as `src/ocr` for it (its video module is built
  for one routine), by the maintainer's ruling.
  How a line's times are read off the map is the maintainer's rule
  (2026-12-10, `video_verified.picture_map_shift_first`, on; off is the
  first way, each time where the map has its frame): one shift for a piece
  moves every line alike, then every start and end alike is put on its
  frame, on the map's half when that is within one half of the shift or
  when the picture changes sharply there, else on the shift's own half. An
  encode made by inverse telecine has single frames a frame out of place
  (of 565 lines of Samurai's fansub that run from one change of scene to
  another, 75 are two halves or more longer or shorter on the disc), and
  those are not followed. What is decided depends on the time alone, so
  lines of the same times stay together. On the season's first three
  episodes 14 to 26 lines an episode differ from the first way, by 50 ms
  at most; on the US disc (four parts) none; Rosario's first episode
  (1080i, its ending's credits at video rate, where the encode runs at
  29.97) 24 of 551. A job's muxed times are those of the command.

- **Run Queue passes over a job that is not set up without a message
  window.** The Python queue window puts up "N job(s) are not configured
  and will be skipped." before it starts. Here such a job's row says
  "Not run: not set up" and the status bar counts them at the end; with
  no job set up nothing runs and the rows say why.
- **A job is not started when it asks for what is not built** (a
  subtitle row that needs the subtitle step), and a merged job says what
  was left out of it (chapters, the final audit). Both go away with the
  parts that build them.
- **A job never writes its output over one of its own sources**
  (maintainer, 2026-12-03). The Python job would.
- **A layout is pasted only inside a batch** (maintainer, 2026-12-02):
  onto jobs that were added together from the same folders as the job it
  was copied from. The Python queue pastes onto any selected job. The
  check that the two jobs' tracks are the same is the Python app's.
- **An external subtitle file is shown by its file's name**: in the list
  ("[S-0] extra.srt  (S_TEXT/UTF8, und)") and on its row
  ("[External] [S-0] extra.srt"). The Python window's line for such a
  file is "[S-0] " and nothing more, and its row says "N/A": two files
  cannot be told apart there. What is saved is the same.
- **"Create Signs Track..." says what it did in the window's own line**,
  not in a message box as well; and after files were asked for, the
  window says how many of them were no subtitle files (the Python app
  says it only in the log).
- **Analyze Only follows a job's source settings** (the chosen
  tracks, source separation) when the job has a set-up. The Python app's
  Analyze Only works on the main window's fields and knows no set-up;
  there the source settings act only in a full run. The rows of the
  set-up (which sources give audio) are still not handed to an analysis
  on its own: that comes with the full job.
- **A steps file cannot give a source what its window would not** (a
  track the source has not, source separation for Source 1, "clear" with
  nothing to clear): the step is refused with message 587.
- **A row of the set-up is as wide as its list**: a long description is
  cut short in the row (its tip has all of it). In the Python window a
  long row pushes its boxes and buttons out to the right, under a
  scroll bar.
- **The saved track names are kept beside the settings file in use**
  (`.config/track_names.json`, where the Python app keeps them, unless
  another settings file is named: then beside that one, like the logs).
  A file that cannot be read is a warning in the log (the Python app
  prints it to its terminal); a name that is not added, renamed or
  removed is a warning too (there nothing is said). A file that is JSON
  but no list of names is read as none (the Python app stops).
- **A steps file cannot set what the track settings window would not let
  be changed** (to FLAC on AC-3, OCR on a text track, a language that is
  not in the list): the step is refused with message 586.
- **Copy and paste of a layout say how they went on the main window**
  (the status line and the log), not in pop-ups. The Python queue shows
  a message box for each ("Paste Successful", "Paste Failed", "No
  Selection"); the entries here are simply off when there is nothing to
  copy or nowhere to paste, with the reason as their tip. A batch's own
  row selected means every job of it.
- **A job that has run shows how the run went** ("Analyzed", ...) where
  it said "Configured" before; whether it is set up is then in its
  details. The Python app's queue window was closed before anything ran.
- **Analyze Only leaves the layouts where they are.** The Python app
  removes every layout when its queue's run is over; that comes here with
  Run Queue. As there, they go when the window is closed (a window that
  crashes leaves them, and the jobs say "Configured" when added again),
  and a layout made with `vsg setup` is in the same folder: the window
  shows it, and takes it along when it closes.
- **A layout file: the order of a row's names, and what is refused.**
  The file holds the Python app's names and values. The Python app writes
  a row's names in the order they came to be (not always the same); here
  the order is fixed. A file whose field is of another kind than the app
  writes it (a text where a number belongs) is refused with a message
  saying which; the Python app takes it and fails later or not at all.
  A field that is `null` is read as not set.
- **OK with no track in the output says so** (an error line; nothing is
  saved, as in the Python app, which says nothing).
- **`vsg --steps` ends at the first step that cannot be done** and saves
  nothing. In the window such a step cannot be made at all (the track is
  greyed out, the box is not shown).
- **The videos are looked at for the chapters each time a set-up is
  opened**, with the run logged like any tool's; the Python app asks
  ffprobe once per file while it is open, and logs nothing.
- **No batch report file and no report window** (maintainer, 2026-12-02).
  The Python app writes a report file for every run into its reports
  folder, keeps them for good, and shows a "batch finished" window with
  a button to a report viewer. What the report is read for (did a job
  fail, did a source have steps, did a delay vary) is on the main window
  here: a job's status says when something wants a look ("Analyzed · 1
  note", in amber; a failure in red), a batch's row sums its jobs, and
  the details panel shows the delays, the notes, how steady each
  source's delays were, the error, and where the job wrote. It is kept
  with the queue and gone when the queue is cleared or the app closes;
  the job's log is the record that stays. A job's result carries all of
  it (`EventJobFinished`: `notes`, `sync_stability`, the stepping lists),
  so the command line prints the same. The Python app's `logs_folder`
  setting ("Reports Directory") therefore has nothing to hold.
- **A job added alone writes into a folder of its own** under the output
  folder, named after its Source 1 file (maintainer, 2026-12-02); the
  Python app puts a single job's files straight into the output folder,
  where the logs and debug files of two single jobs mix. A batch has its
  folder as there, named after the folder its Source 1 files are in;
  here a batch is a row of the queue (a folder that was added), so a
  folder with one video is a batch too, and a queue of several rows
  gives each its own folder (the Python app decides once for the whole
  run, by whether it has more than one job).
- **A job's log has the time of day in front of every line**; the Python
  app's has it in front of the lines its tool runner logs and not of the
  others. A warning is marked as one and carries its message number.
  Lines keep the spaces they begin with (the Python job log loses them).
- **Stop ends the job that is running**; the Python app can only be
  stopped between two jobs. The stopped job's row says "Stopped", the
  ones after it "Not run".
- **The measurement always runs in the GPU worker**, a process of its
  own; the Python app has a setting for that (on by default). The job
  logs the line the Python app logs when it is on.
- **After the jobs the log has a short summary** (how many went well,
  how many failed, how many were not run); the Python app's comes from
  its report, with a count of jobs with warnings.
- **The settings window has rows the Python one has not**: the paths of
  the tools, the fonts and OCR folders, the model folders, the GPU, the
  VideoDiff numbers and a few more are settings of the Python app (or of
  its environment) without a control there; here each is in the tab it
  belongs to, after that tab's own rows.
- **The settings file is inside `.config`** (`.config/vsg.toml` next to
  the programs); the Python app's `settings.json` is beside the app. All
  models are under `.config/models`; the Python app has `models/` beside
  the app for some and `.config/audio_separator_models` for others. The
  output and temp folders are where the Python app has them
  (`sync_output`, `temp_work`).
- **There is an app log.** The Python app has none: what is not a job's
  goes to the terminal it was started from, and is lost without one.
- **The style editor's window: what is not as in the Python window.**
  - One frame back and one frame on are buttons (and Ctrl+Left,
    Ctrl+Right); the frame's number stands beside the time (maintainer,
    2026-12-02). The Python player has neither.
  - The slider is in frames (one notch is one frame) and shows a frame as
    it is moved; the Python slider is in thousandths of the length and
    seeks when it is let go.
  - What the window says (the track is being taken out, why a row cannot
    be opened, why there is no picture, a step that was refused) is in
    the set-up window's line or under the preview, not in message boxes.
  - A source without pictures: the editor opens without a preview and
    says why; the styles can be changed. (The Python player's thread
    stops with an error there.)
  - The lines that overlap the picked one are marked in a colour that
    fits a light and a dark theme (the Python colour is for a dark one);
    a colour button's words are black or white, whichever is read on it.
  - While the video plays and the pictures come slower than it runs,
    frames are left out so that the time stays true (they are still laid
    out, so a line keeps its place); the Python player shows every frame
    and falls behind.
  - The lines table selects several lines (Ctrl, Shift), for "Strip
    Tags"; the panels follow the line clicked last. The Python table
    selects one.
  - A line's menu has "Restore stripped tags": a stripped line is kept
    on the row, so there must be a way back. A line given the style it
    has in the file again, and a resample to the script's own size, are
    no edit any more.
  - Beside "Resample..." and "Strip Tags" the panel says the script's
    resolution, and what it was resampled from.
  - A resample is always made from the file, not from the script as it
    stands: a second resample replaces the first (in the Python editor it
    is made on top of it, and the first one's rounding stays). The style
    changes after a resample are the values the user changed, scaled
    along; in the Python editor every style's scaled values become
    style changes.
  - Reset after a resample gives a style the values of the resampled
    script; the Python tab gives it the file's values on the resampled
    script.
  - The script edits are made in one order whatever order they were done
    in: lines' styles, lines' tags, the resample. It only shows on a
    drawing whose tags are stripped: its numbers, plain text by then, are
    the file's (in the Python editor they are the resampled ones when the
    resample came first).
  - A resample of a script whose resolution is no whole number is
    refused with a line under the preview; the Python tab stops with an
    error. "From Video" takes the size of the preview's picture; the
    Python window asks ffprobe.
  - "Paste Style Edits" also resamples the row's script to the size the
    copied row's is resampled to: the copied sizes were made at it.
  - An image track is read for the editor as the job will read it: by the
    OCR settings in effect and in the track's own language. The Python
    window runs a "preview OCR" of its own, with a short list of settings
    of its own (confidence 60, clean-up on, no custom word list) and in
    the row's custom language or English, so its editor can show another
    text than the job then makes. Here the editor's text is the job's
    (the layout is the blueprint: what the editor shows is what the
    output gets). Neither a report nor a debug folder is written by that
    reading.
  - The reading is said in the set-up window's line, with a "Stop"
    beside it; the Python window puts a progress window with "Cancel"
    over the set-up. A reading that failed is said in that line too, not
    in a message box.
  - The text OCR read is kept as a subtitle file in the visit's folder
    and read again from it; the Python window keeps a JSON file beside
    it that nothing reads.
  - The favourite colours: a file the Python manager stops with an error
    on (its top no object, its favourites no list, no UTF-8) is said as a
    file that cannot be used, and an entry that is no object is passed
    over. The command line refuses a colour that is not "#" and six or
    eight hex digits (the Python manager keeps any text; its windows only
    ever give it colours). An id or a name that is no text (a file
    changed by hand) is shown as JSON writes it. Letters other than a to
    z in a colour are not made capitals. The manager's `reorder` and
    `clear_all`, which nothing calls, are not ported. Colours kept or
    refused are lines of the log, not of the terminal.
  - The Fonts panel shows a style's replacement again by the
    replacement's own file. The Python tab takes the first entry whose
    name starts with the replacement's name: of two fonts of one name it
    shows the first whichever was picked, and a "Bold" can come back as
    the "Bold Italic" listed before it; the next Apply then saves that
    other font.
  - No font file is copied for the preview. The Python tab copies a
    picked font's file into the folder of the track's own fonts at
    Apply; here the files the document's replacements name are read and
    given to libass from memory whenever they change, also when a row
    that has replacements is opened.
  - Every entry of a list is drawn with its file's own member of its
    family (a Medium as Medium, a Bold as Bold); the Python tab draws
    every file of a family with the family's first font.
  - "Edit Generated Track..." opens the editor on its Filtering panel
    (the Python entry opens it on Styles, like the row's button).
  - What the table shows of the filter follows the filter: the ⚠️ marks,
    their count and "Next" change as styles are ticked or a line is
    forced in or out. In the Python table the marks are worked out when
    "Flag excluded lines with effects" is ticked and stay as they were
    until it is ticked again.
- **The preview picture is libass's own drawing of the script, on our own
  RGB picture of the frame.** The Python preview decodes with PyAV and
  has FFmpeg's `subtitles` filter draw. Here the frame is the frame
  reader's (ffms2, then zimg: the video's own matrix and range), the
  script goes to libass from memory, and the pieces are blended as
  FFmpeg blends them. What differs from the Python picture:
  - The video's colours: PyAV turns the frame into RGB with swscale's
    defaults; here the conversion is the one the rest of the app uses.
  - The frame: a click on a line shows the first frame the line is on
    (`first_frame_from`). The Python player shows the frame that
    "contains" the line's start by the nominal frame length, which for a
    line starting between two frames is the frame before the line
    appears.
  - The text's edges, slightly: on the machine's FFmpeg 7.1 the
    `subtitles` filter (the file read by FFmpeg and handed to libass
    line by line) and the `ass` filter (libass reading the file) differ
    in about a thousand pixels of a 320 by 240 test frame, by up to 61
    of 255. Ours is the `ass` filter's picture, byte for byte.
  - A script's colours are drawn as they are (see the later list: "YCbCr
    Matrix").
  - The first time a video is shown its frames are indexed (seconds for
    an episode); the index is kept (`vs_indexes`) and is the one
    video-verified sync will use.
- **The style editor writes nothing but what it takes out of a file**
  (maintainer, 2026-12-02: one extraction, the rest in memory). A track
  is taken out with mkvextract into the work folder and read; that file
  is not written to again. SubRip is made into ASS in memory (the Python
  app writes the `.ass` file), a subtitle file that is in no source is
  read where it is (the Python app copies it), and no preview file is
  written at every change. `vsg edit-track` without `--folder` removes
  what it took out when it ends.
- **A source's track and fonts are taken out into a folder named after
  the source's whole path**, and the fonts once for a source and folder.
  The Python app names the fonts folder after the file's name alone, so
  two sources whose files have the same name (a batch: every source's
  episode 1) put their fonts into one folder, and it takes them out
  again every time the editor opens.
- **A WebVTT file that is in no source has a script for the preview.**
  The Python editor opens on it and then cannot write one (it stops with
  "Unsupported output format: .vtt" at the first change).
- **The editor's steps: what Python passes over is refused.** A step on
  a style whose colour is no hex number (the Python tab stops with an
  error when such a style is picked, and its controls then still show
  the style picked before), a control given a value of another kind, an
  empty colour, a filter mode that is neither "include" nor "exclude":
  errors (#595), and nothing is changed. The styles of a filter are kept
  in the track's order (Python: a set, in no order).
- **The queue's checks take a track out into the work folder**
  (`style_editor/check_...`, removed again); the Python queue uses the
  system's temp folder. They run when a layout is saved or pasted and
  when jobs are added, not every time the queue is drawn.
- **A row shows "Styled" for style changes**; the Python row says
  "Edited" instead once the editor was opened on it in that window,
  changed or not (it goes by the file it took out).
- **SubRip that cannot be made into ASS is an error.** The Python window
  logs a warning, hands the SubRip file on, and the editor then fails to
  load it.
- **The queue is in the main window** (maintainer, 2026-12-01), not in a
  window of its own, and a folder's jobs are one row that opens into
  them: the batch moves and is removed as a whole, and a job of it moves
  only inside it. The Python queue is one flat list.
- **Why nothing was added is written in the add pop-up**, which stays
  open; the Python app opens a message box over it. The pop-up has a
  "File…" and a "Folder…" button for each source; the Python app's one
  "Browse…" can only pick a file.
- **A file name with digits that are no decimal digits standing alone
  between numbers** ("x1²2.mkv": a superscript two) stops the Python
  queue with an error while it sorts; here such a piece is ordered as
  text and the jobs are added.
- **A source that cannot be looked at for want of permission** is an
  error with its own number (#554); the Python app stops with an
  exception its dialog does not catch.
- **A tool that cannot be started**: the log line starts with the Python
  app's "[!] Failed to execute command: " but our own words follow.
- **`mkvmerge -J` output that is JSON but not an object** is reported as
  unreadable. The Python app crashes on it.
- **A raw audio file that ends inside a header** is reported as cut short.
  The Python app stops with an IndexError in two places: a TrueHD or MLP
  access unit of 8 bytes that is all major sync at the very end (ours:
  "major sync cut short at byte N"), and a DTS core frame followed by an
  extension header the file ends inside (ours: "truncated last packet at
  byte N", the units before it kept, as for any cut-off last packet). 52 of
  the crafted cases; none of the 350 real files.
- **An AC-3 / E-AC-3 frame that ends inside its header** is refused by the
  dialogue normalisation edit ("frame of N bytes ends inside its header")
  and left untouched. The Python app stops with an IndexError, in one case
  after it has already changed the first of two levels. No real frame is
  that short.
- **One frame at a time.** The Python app edits a film's frames many at
  once with numpy because CRCs byte by byte are slow there; its test
  requires both paths to give the same bytes, and the reference generator
  checks it again. Natively the plain loop does a film in a second.
- **Ogg Opus: an error where the Python app stops with an exception of
  another kind.** A file that ends inside a page header ("Ogg page cut
  short at byte N"; Python: struct.error or IndexError), an empty Opus
  packet or one that ends before its frame count ("an Opus packet is
  empty"; IndexError), a packet of 65,025 bytes or more, which does not fit
  one page ("a packet of N bytes does not fit one Ogg page"; ValueError:
  the Python app never spreads a packet over pages, and a large OpusTags
  with cover art would hit this), and a head packet under 12 bytes when
  writing ("OpusHead of N bytes has no pre-skip"; struct.error). 1,818 of
  the crafted cases; none of the real files.
- **Passthrough cuts: a refusal where the Python app stops with an
  exception of another kind.** An Opus file with an empty packet or a head
  under 12 bytes; a WAV whose ds64 chunk is cut short ("WAV ds64 chunk is
  cut short"), whose fmt chunk is under 16 bytes ("WAV fmt chunk of N bytes
  is too short") or whose block align is 0 ("unusual PCM packing", where
  the Python app divides by zero). 108 of the crafted cases; none of the
  real files.
- **The check of a cut file compares the bytes themselves**, not SHA-256
  sums of them as the Python app does: the same answer, one pass less.
- **FLAC finisher: an error where the Python app stops with an exception of
  another kind.** An answer from ffprobe that is not JSON (seen on real MLP
  files: ffprobe's complaint lands in the text, as in item 6 of the kept
  behaviour) or that lacks the sample rate or the channel count; a source
  with no channels; more than 8 channels with no layout named; an encoded
  file that is not a FLAC. The track is refused and the original kept.
- **`vsg audio-finish` refuses a source whose sample rate reads as 0**
  before planning; the Python step goes on and fails at a later stage.
- **The silence check takes its logarithm exactly.** The Python app works
  out a window's level as `20 * log10(rms)` in 32-bit floats with numpy's
  own `log10`, which on this machine is not the nearest 32-bit value for
  more than half of all inputs (measured: 36,372 of 64,001) and differs
  between CPUs. The native code takes the exact logarithm of the same 32-bit
  rms (the rms itself is numpy's, bit for bit). The two answers differ only
  for a window whose level is within a millionth of the threshold: 23 of
  the 963 reference windows, all of them made to sit there.
- **A window or a hop of no samples, a scan range that starts before the
  audio, and sizes beyond 4e18 samples are refused.** The Python app divides
  by zero for a hop of nothing, reads odd pieces of the audio for the other
  two, and counts in unbounded whole numbers for the last.
- **Several methods at once are measured in one worker run**, window by
  window, where the Python app makes one pass over the file per method. The
  values are the same; the "Done" line of every method shows the time of the
  whole run, and the progress line counts the windows the worker has to do
  (the silent ones are set aside before it starts).
- **Two delays are in one group when they are at most 20 ms apart
  (`|x - y| <= eps`)**, to the last digit. scikit-learn searches with a
  tree and, for two values exactly that far apart, its answer depends on
  how the tree happened to split: on ordinary data the two agree (2,000 of
  2,000 random sets, and 180 of the 182 reference sets); of 2,000 sets
  made to hold such pairs, scikit-learn differed on 63, from either simple
  rule.
- **The slope of a drift is by the plain formulas for a straight line.**
  numpy's `polyfit` solves the same problem through LAPACK, whose last
  digits depend on the maths library. On the 79 reference drifts the far
  digits differ in 67, never by more than a billionth of the value, and no
  logged line (two decimals for the slope, three for the fit) differs.
- **The stability check with no accepted window and a setting that asks
  for none** gives the "too few" record. The Python app stops with a
  StatisticsError. (The setting's range starts at 2, so only a settings
  file edited by hand gets there.)
- **The frame rate for the PAL test is read through FFmpeg's library**,
  not by running ffprobe: the same number, without the tool run's log
  line. It is the only line the Python app logs in a whole run that the
  native one does not.
- **VideoDiff matches the earliest of several equally near frames.** For
  a target frame the Python app sorts the reference frames by how many
  bits their fingerprints differ in and takes the first one not taken yet;
  it sorts with numpy's default sort, which does not keep equal values in
  order and on this machine does not (numpy uses different sort code on
  different CPUs). Which of several equally near frames is matched is
  therefore not a rule of the Python app but an accident of the machine.
  The native code takes the earliest. It matters where a video holds still
  pictures (many frames with one fingerprint): see "Piece 5f".
- **VideoDiff with a frame rate of nothing** (ffprobe printing "0/1") uses
  the stand-in of 23.976; the Python app divides by zero. A failing ffmpeg
  is logged by the tool runner (its error output, its exit code) and a
  warning with the runner's error; the Python app logs the first 200
  characters of the error output. ffprobe and ffmpeg are run through the
  tool runner, so their commands are logged; the Python app runs both
  directly and logs neither.
- **Separation gives the same answer every time.** The Python library
  runs the model twice on the mix moved by two amounts it draws at random
  (`random.randint(0, 22050)` samples, no seed), so two runs of the Python
  app on the same file give different separated audio. The native code
  moves it by 0 and by 11,025 samples (the range cut in as many equal
  steps as there are runs). The reference is the Python app with its two
  draws replaced by these numbers. See "Piece 5g".
- **Attention in the separation model is worked out with plain matrix
  products**, not with the GPU library's own attention kernel, which
  PyTorch picks by default. The kernel's last digits change from one
  torch release to the next (2.12.1 and 2.14.1 differ from the first
  attention layer on); the plain products give the same bytes in both.
  The reference is the Python model with the kernel switched off
  (`torch.backends.cuda.enable_flash_sdp(False)` and
  `enable_mem_efficient_sdp(False)`). See "Piece 5g".
- **What the log says about a separation** is the Python app's lines for
  the work itself (mode, model, which pair, each track, the model folder,
  the time limit, "Separation complete", both done, or which failed and
  that both tracks are used as they are). Left out: its "DEBUG" lines, the
  lines about its Python program and the `audio-separator` package, and
  whatever the library prints. A failure's reason is a warning with a
  message number and our own words.
- **No setting for the separation device.** The Python app has
  `source_separation_device` (auto, cpu, cuda, rocm, mps), but only "cpu"
  ever changed anything, the app turns "cpu" back into "auto" when it
  loads its settings, and its options window has no control for it. The
  worker runs on the GPU the `gpu.device` setting names.
- **The separation model's name has a default that exists**:
  `htdemucs.yaml`. The Python app's is "default", which lets the library
  pick (a Roformer it downloads when first used). The native app downloads
  nothing: a model that is not in the model folder is a warning, and the
  pair is correlated as it is.
- **A separation model's weights are checked against the checksum in
  their file name** before the worker starts, with a message that says the
  file is damaged. The Python library makes the same check when it loads
  the file and stops with a `ModelLoadingError`.
- **Whole numbers in a subtitle file are 64 bits wide.** Python's have no
  limit: it reads a layer or a margin of 99999999999999999999, an SRT
  subtitle of that number, an ASS time with that many hours. The native
  reader refuses the file for the first two, and reads such a time as 0
  (as it does any text that is no time). A time beyond 64 bits of
  centiseconds or milliseconds, which Python would still write out, is
  refused when writing.
- **A subtitle file is always written as UTF-8.** The Python writer used
  the codec the reader had settled on (see "Fixed here": the encoding of a
  subtitle file).
- **Bytes that are no text in a marked file are replaced, not refused.** A
  file with a UTF-8 mark and a stray byte made the Python reader fail (or
  fall through to cp1252); the native reader believes the mark, puts
  U+FFFD in the bad place and warns (message 805).
- **A stem holding a number that is not finite** fails the separation
  (the worker says "not_finite"). The Python library cuts such numbers to
  16 bits all the same, which gives whatever the CPU makes of them.
- **A run can be cancelled**, and a child process dies with the app.
- **`vsg --json` writes plain ASCII**, every other character as a `\u`
  escape, so no character inside a record can split it into two lines.
- **The frame index is kept where the caller says**: there is no fallback
  to the system's temporary folder.
- **ffprobe and mediainfo are run through the tool runner** for a video's
  properties: their command lines are in the log, they can be cancelled,
  and they have no time limit of their own (the Python app gave up after
  10, 15 and 30 seconds). mediainfo's place can be set
  (`tools.mediainfo`).
- **Where a video's property cannot be read**, the log line ends in our
  description of the fault, not Python's. What is returned is the same
  for every answer ffprobe can give; JSON of a shape it never writes (a
  number where it writes text) is refused at that field.
- **A style patch's value must be of its field's kind**: a text for a
  font or a colour, a number for a size, a whole number for a margin (a
  truth value for bold, italic, underline and strike-out). The Python app
  stores whatever it is given, a number in a font's place included, and
  then cannot write the file (checked: a TypeError in its ASS writer). A
  value of the wrong kind is refused with a warning in the log and the
  rest of the patch is applied; so is a colour that is no hex number
  (the Python app stops there), and a name that is no field of a style.
- **A rescale to a size or an aspect that is not above 0 fails**
  (message 802); the Python app divides by zero. A PlayRes that is no
  whole number fails the same way, where the Python app stops with a
  ValueError.
- **The styles a filter reports as found and as missing are in
  alphabetical order.** The Python app lists them from sets, in an order
  that changes from run to run.
- **The colour conversions are matched for ASCII text.** A colour holding
  any other character is refused; the Python app's answer for one
  depends on its Unicode case rules, and no colour is written so.
- **Of mediainfo's answer only the six fields asked for are kept.** The
  Python app keeps a line with any other key too, and uses none; whether
  there was any line at all, which it does go by, is kept.
- **The OCR model's arithmetic is not the Python app's in two places**,
  as for separation: attention is computed from plain matrix products,
  not by the GPU library's fused kernel, and torch's kernel auto-tuning
  is off (the Python app turns it on, and its tuning file is written
  wherever the app was started). Both change last digits only, and the
  answer with them now and then. Measured against the Python backend as
  the app runs it, on 60 real subtitles: the words of every line the
  same; 2 of 77 boxes off, by 1 and 2 pixels (58 of 60 answers token for
  token). The price is speed: 0.45 s a DVD subtitle against 0.33 s, and
  1.29 s a 1080p subtitle against 0.74 s. Which way the app should run
  is the maintainer's to decide ("Open items", 7).
- **The OCR model needs the GPU**: without one the task fails with a
  message. The Python backend has no other way either (it moves the
  model to the card and stops when it cannot).
- **The prompt's token numbers are built by the tokenizer's own rule**
  from the model's `tokenizer.json`, not taken from a list; they are
  compared with Python's for both prompts.
- **Font files are read without a font library**, and three things
  fontTools reads are left out: WOFF and WOFF2 files (the file then
  counts as unreadable: no widths, called by its file name), character
  maps of formats 2 and 14 (no widths), and names stored in the old
  Japanese, Chinese, Korean, Greek, Cyrillic and Central European
  encodings (the record is passed over; the next record that reads,
  usually the Windows one, names the font). None of 2,827 real font
  files needs any of them. Damage inside a font's glyph-name tables
  (`post`, `CFF `) beyond their size is not looked for either.
- **The fonts folder is scanned in path order.** The Python app takes
  the files as the file system lists them, so which of two fonts with
  one name it finds is not fixed; here it is the first in path order.
- **An XML file in an encoding expat does not know itself is refused**
  (anything but UTF-8, UTF-16, ISO-8859-1 and US-ASCII). Python hands
  expat one of its own codecs for those. Subtitle Edit's files are
  UTF-8.
- **The spell checker's answers are the machine's**, in the Python app
  and here alike: enchant uses the checkers and dictionaries installed.
  Both load the same system library, so on one machine they agree; the
  reference for the test names the dictionaries it was made with.
- **Subtitle Edit's files of one kind are taken in the order of their
  names** (two fix lists: the rules of the first by name come first).
  The Python app takes them as the file system lists them.
- **A settings or rule file whose values are of the wrong kind is
  refused whole** (a rule's pattern that is a number, a list's name
  that is not text, an order that is no whole number): no rules, or the
  default lists, and an error in the log. The Python app keeps such a
  value and fails later, in the middle of a track. A yes-or-no setting
  written as a number or a text is read as Python reads it.
- **The rules' regular expressions are run by PCRE2, not by Python's
  modules**, through a reader that takes each pattern by Python's rules
  and writes it out again in constructs that mean the same in PCRE2
  (`src/ocr/pyregex.h` has the list). What Python decides by its own
  tables (\w, \d, \s, \b, ignored case) is decided by those tables
  here. What is not carried over is refused, the rule is left out and
  the log says so (message 854): for a rule written for `re`, the flag
  "a" and \N{name}; for Subtitle Edit's rules, what the `regex` package
  has beyond `re` other than \p{..} with a general category, named
  groups written (?<name>...), look-behinds of more than one width and
  flags switched inside a pattern. No rule of the app's own folder is
  refused. The Python app would apply such a rule.
- **A negated list holding a kind of character and its opposite**
  (`[^\S\s]`) is among the refused: the `regex` package matches every
  character with it where it should match none.
- **The unknown words of a line come in alphabetical order.** Python's
  come out of a set, in an order that changes from run to run.
- **The fix-ups log nothing themselves.** What could not be read or used
  is handed back when they are set up; the per-line summary the Python
  code logs is left to the command that runs a track (part 7).
- **The debug pictures are PNG files written by us** (with zlib), where
  the Python app saves them with Pillow: the same kind of picture, the
  same pixels, other bytes in the file.
- **The labels on the debug pictures are OpenCV 5.1.0's.** The Python
  app takes whichever OpenCV its setup installs (5.0.0 where it is
  deployed now) and each release draws the small text its own way; the
  boxes are the same in all of them. The reference is made with 5.1.0.
- **`low_confidence.txt` lists equally sure subtitles by their numbers.**
  The Python app's order among them is that of a set of numbers, which
  is not rising for every set.
- **A debug folder or a report that cannot be written is an error with
  its number** (857, 858). The Python app passes over a picture it
  cannot save without a word and stops the track on anything else.
- **The model is not asked a first time "to warm up".** The Python
  pipeline reads the first picture once before the run and throws the
  answer away; nothing here is tuned by a first call, so the question is
  not put.
- **OCR settings that are not carried over**: which engine (there is
  one), `ocr_run_in_subprocess` (the model always runs in the GPU
  worker), `ocr_output_format` (the output file's ending decides),
  `ocr_language` (the track's language is the command's `--lang`),
  `ocr_custom_wordlist_path` (read and never used by the Python app),
  `ocr_enabled` (the job's). New: `ocr.spell_checker` (off: only the OCR
  folder's lists are asked), `ocr.model_dir`, `ocr.config_dir`,
  `fonts.directory`.
- **Where things are found**: the model in
  `.config/models/ocr/PaddleOCR-VL-1.5-transformers` and the OCR folder
  in `.config/ocr`, both next to the programs unless the settings name
  another place. The Python app keeps the model under `models/ocr` and
  looks for the OCR folder from the folder it is started in.
- **What the model said can be saved and replayed** (`--save-answers`,
  `--answers`): not in the Python app. It is how a whole run is compared
  with it without the two models having to agree to the pixel.
- **The fix-ups' line-by-line summary is not logged** (the Python code
  sends it to Python's own logging, not to the job's log); the same is in
  the report and the debug folder.
- **The dictionary editor's rules hold nothing between two calls.**
  The Python window reads the rule file, the word lists, Subtitle
  Edit's rules and the word lists' counts when it is opened and keeps
  them: the Word Lists tab's word counts stay what they were until the
  app is started again, whatever is added or deleted meanwhile (in the
  reference run, after 67 of the 154 steps the window the steps were
  done on showed something else than a window opened anew, nearly
  always those counts), and a word typed with "#" in front stays in
  its list until the window is closed. Here every call reads the
  files as they are, so what is shown is what the next OCR run reads.
  The reference takes what the Python window shows from one opened
  anew after every step.
- **A word list is shown in the order its file is written in** (by the
  words' lower case). The Python window's list control sorts by the
  machine's language rules instead (an accented word beside its plain
  letter), whatever order the code gives it. Two words that differ
  only in case, which Python writes in an order that changes from run
  to run, are written here in the order of the words themselves.
- **Several saves in a row are written once.** An import, or several
  words deleted together, saves the file after every single entry in
  the Python code, each time with a backup of the save before. What
  that leaves on disk (the last text, and as the backup the text
  before the last entry) is written here in one go.
- **Why a file to bring in could not be read** is said in this app's
  words ("the file cannot be opened", "the file is not UTF-8 text"),
  not in a Python exception's.
- **A JMdict file that cannot be unpacked or decoded** (no gzip file,
  cut short, a wrong checksum, text that is not UTF-8) ends the build
  with "Error: " and this app's words for the fault, not a Python
  exception's; a fault of the XML itself is said in the same words as
  Python's (they are expat's in both). Text that is not UTF-8 is found
  by the XML reader here ("not well-formed (invalid token)"), by the
  text decoder in Python.
- **The JMdict file is asked of the https server first.** The Python
  code tries `http://ftp.edrdg.org/...` first and the https address
  second; here the https one is first and the plain one is what is
  left when it fails. The file is the same.
- **"Rebuild" does not delete before it has the new file.** The
  Python window deletes the list and the JMdict file and then
  downloads: a download that fails leaves the folder with neither.
  Here the new file is fetched beside the old one, the list is made
  of it, and only then is the old file gone; a fetch that fails, or
  brings something the list cannot be made of, leaves both as they
  were. The same holds for a first build's fetch: a fetched file
  that cannot be read is not kept.
- **Small things of the dictionary editor's window that are not the
  Python window's**: several picked words are deleted in the order
  the list shows them (the Python window: in the order its list
  control hands them over); the Romaji tab's texts say what a build
  fetches and makes today (about 10 MB, about 200,000 words; the
  Python texts say 20 MB and 100,000) and its Rebuild question says
  that the current list stays until the new one is made; the Word
  Lists tab's text does not speak of an "Enabled" tick, which
  neither window has, nor of dragging rows, which neither can.
- **The models are fetched by a list of this app's own.** The Python
  app left that to three other programs (huggingface_hub fetched the
  OCR model's whole page, torch.hub the picture model, the
  audio-separator package its own models by its own lists), each
  with its own checks. Here one list names every file with its
  address, size and SHA-256, and a file is taken for the right one
  by those two alone. Only the files the native code reads are
  fetched: two of the OCR model page's twenty-one, the one picture
  model the frame matcher has, the one separation model the app
  runs. The Demucs list file (one line) is written by the app, not
  fetched. Where the Python set-up kept the models (`models/` beside
  the program, and the separation models in a folder of the
  settings), the app's model folders are the ones `vsg folders`
  lists.
- **A download is checked more than Python's was**: the certificate
  of an https server always (Python's `urlopen` does that too), no
  step from https down to http, and no half file left behind under
  the file's own name (Python wrote to a temporary file as well).
  The request names the app as "Video-Sync-GUI" (Python:
  "Video-Sync-GUI/1.0").
- **A kept stepping analysis is checked when it is read.** The Python
  loader takes whatever the file holds (a group's id that is a text, a
  time range of one number) and fails later, where the value is used.
  Here a value of another kind than expected makes the file unreadable
  (message 750). A file the app wrote itself is not affected.
- **Scene detection reads a video's frames from ffms2, without
  VapourSynth**, and keeps the frame index in the work folder with the
  app's other indexes; the Python code let the plugin write
  `<video>.ffindex` beside the source file. **A video that is not YUV**
  (grey only, RGB) is passed over, with the line the Python code has for
  a clip it cannot convert ("Cannot convert clip format — skipping"):
  the Python code brings such a clip to 8-bit YUV first and looks at
  that. No disc video is such a clip; of the videos the detection is let
  at, a monochrome encode would be.
- **The speech model is fetched like the other models, not by a job.**
  The Python job downloads `silero_vad.jit` the first time it is needed
  and, when that fails, writes "Silero VAD unavailable ... falling back
  to WebRTC VAD" (there is no such fallback: the tracks are then not
  asked). Here the model is an entry of the models list, checked by its
  size and SHA-256, and a job (or `stepping cuts`) that does not find it
  says so in its own words (message 756) and goes on without asking the
  tracks. The Python code loads the model anew for every track at every
  place; here it is loaded once and its state reset before each piece,
  which gives the same numbers.
- **A window's match in the check of a cut is added up plainly.** The
  Python code has scipy correlate two one-second windows through a
  Fourier transform and takes the largest value within 50 ms; the
  native code adds the products up for each of those lags. The two
  agree to about twelve digits (the transform's own error); the lag and
  what is logged come out the same. **The trial track's samples are
  handed to ffmpeg in a file**, not on its standard input as the Python
  app does (the tool runner has no input side); the FLAC is the same.
- **Source 1's frame rate is not probed again for every text subtitle
  track** (2026-12-13). The Python job runs ffprobe on Source 1 for each
  text track in its subtitle step and reads nothing of the answer: the
  rate comes from the properties read once for the job, the frame times
  from the frame index. The port kept the call so that the job's lines
  matched; it is gone, and with it the two `[FPS Detection]` lines a
  track. The comparisons with the Python job set those lines aside
  (`tests/helpers.py`, `is_rate_probe_line`); `media::detect_video_fps`
  stays, checked against the Python app on its own (`video_properties`).

### Next

(The record of the order the pieces were built in, with each piece's
notes. Nothing here is still to come: see "Where it stands now".)

Step 4 (`audio`) is done: all six pieces of
`python/vsg_core/audio_processing/` are ported and matched.

| | Piece | Python | Command |
|---|---|---|---|
| 4a | Sample arithmetic, edit plan, tags | `samples.py`, `types.py`, tags of `finisher.py` | `vsg audio-delay` |
| 4b | Packet rules: how mkvmerge frames each codec | `frames.py` | `vsg audio-frames` |
| 4c | Dialogue normalisation | `dialnorm.py` | (part of `audio-cut`) |
| 4d | Ogg Opus | `ogg_opus.py` | `vsg audio-opus` |
| 4e | Passthrough cuts: plan, cut, verify | `passthrough.py` | `vsg audio-cut` |
| 4f | FLAC finisher: encode, scan, verify | `encoder.py`, `verify.py`, `finisher.py` | `vsg audio-finish` |

The step that calls them (`audio_processing_step.py`: which route a track
takes, the stepping edit plans, the summary lines) comes with the engine's
steps.

Step 5 is `analysis` (`python/vsg_core/analysis/`, about 6,000 lines), with
the `gpu` correlation kernels. Its pieces, in the order proposed:

| | Piece | Python | State |
|---|---|---|---|
| 5a | Delay selection | `delay_selection.py`, `types.py` | done |
| 5b | The logic around a run: container delays, which audio track, the global shift, language codes | `container_delays.py`, `track_selection.py`, `global_shift.py`, `correlation/decode.py` (stream choice) | done |
| 5c | Decoding to samples, and the filters (scipy's `butter`, `firwin`, `lfilter`, ported) | `correlation/decode.py`, `filtering.py` | done |
| 5d | The correlation itself in `vsg-gpu`: SCC, GCC-PHAT, GCC-SCOT, whitened, onset, spectrogram (torchaudio's two transforms written out), and the dense run over a file | `correlation/methods/`, `gpu_correlation.py`, `dense.py` and its runners | done |
| 5e | What a run's results say: the summary, the clusters (scikit-learn's DBSCAN, ported), drift and stepping diagnosis, sync stability | `dense.py` (summary), `drift_detection.py`, `sync_stability.py` | done |
| 5f | VideoDiff | `videodiff.py` | done |
| 5g | Source separation (1,781 lines around the `audio-separator` package and its models) | `source_separation.py` | HTDemucs done; the Roformer models set aside for later: see "Piece 5g" |

Found before starting 5c (2026-11-14): **the Python app's own maths depends on
the CPU in the last bit.** On a CPU with AVX-512 (this one) numpy uses its
own vector code for some functions, and it does not always give the same
last bit as the system's maths library, which numpy uses on other CPUs and
which C++ uses. Measured here, numpy against the system library on 200,000
values each: `tan` differs on 0.5% of them, `exp` on 4.6%, `log10` on 5.1%;
`sin`, `cos`, `sqrt` and the complex `exp` and `sqrt` never.
For the band-pass filter (`scipy.signal.butter`, which takes a `tan`): the
default filter (order 5, 300 to 3400 Hz at 48 kHz) has the same coefficients
either way and filters 480,000 samples to the same bits; of 300 other
settings, 1 gets different coefficients. (`Tests/native_port/analysis/filter_bits.py`,
run with and without `NPY_DISABLE_CPU_FEATURES`.)
Measured next, at the maintainer's request (2026-11-14): the system's maths
library (glibc 2.41) and numpy's two code paths against CORE-MATH, a library
whose functions always give the correctly rounded value, and CORE-MATH
itself against an independent calculation at 300 bits (mpmath).
(`Tests/native_port/core_math_test/`: `check/mathcheck.c`,
`check/compare_numpy.py`; CORE-MATH at commit 018fa97c of 2026-11-10.)

| Function | CORE-MATH wrong (of 40,000, against 300 bits) | System library wrong (of 2,000,000) | numpy with AVX-512 wrong (of 200,000) | numpy without AVX-512 wrong (of 200,000) |
|---|---|---|---|---|
| `sin` | 0 | 0.14% | 0.13% | 0.13% |
| `cos` | 0 | 0.14% | 0.14% | 0.14% |
| `tan` | 0 | 0.25% | 0.39% | 0.24% |
| `exp` | 0 | 0.08% | 4.60% | 0.09% |
| `log` | 0 | 0.02% | 0.05% | 0.02% |
| `log10` | 0 | 8.05% | 0.05% | 8.09% |
| `atan` | 0 | 0.03% | 0.04% | 0.03% |

"Wrong" is one step in the last place: not the double nearest the true value.

- **CORE-MATH gave the nearest double every time**: 280,000 checks, none wrong.
- **The system library is not always right**, and for `log10` it is off on 1
  value in 12.
- **The system library changes with the CPU.** With one CPU feature switched
  off (`GLIBC_TUNABLES=glibc.cpu.hwcaps=-FMA,-FMA4`, as on a CPU without it)
  the results of all seven functions change on some values (a different
  checksum for each; the count of wrong values moves a little, `exp` from
  1,614 to 1,979 of 2,000,000). Switching AVX off as well changes nothing more.
- **numpy without AVX-512 is the system library**; with AVX-512 it is its own
  code, better on `log10` and worse on `exp`.

So neither "what the Python app gives" nor "what the system library gives" is
one fixed answer for these functions: both depend on the CPU. Only the
correctly rounded value is the same everywhere.

**Decided 2026-11-14: CORE-MATH is in `libs/core-math` and is used wherever
the native app takes one of these functions on a value that matters**
(`src/base/crmath.h`), from piece 5c on. For such values the reference is the
true value computed at high precision, not what numpy gives; where the
Python app's own result differs from it, that is counted and recorded, not
matched.

Speed, measured the same day (`check/mathspeed.c`, `check/numpyspeed.py`;
nanoseconds per call on this CPU, best of three runs over 5,000,000 values):

| Function | System library | CORE-MATH, built for any PC | CORE-MATH, built for this CPU | numpy with AVX-512 | numpy without |
|---|---|---|---|---|---|
| `sin` | 12.1 | 8.2 | 4.5 | 14.4 | 14.1 |
| `cos` | 12.8 | 8.2 | 4.5 | 14.4 | 14.9 |
| `tan` | 15.7 | 52.2 | 21.0 | 3.5 | 17.6 |
| `exp` | 4.4 | 4.7 | 2.8 | 0.7 | 4.9 |
| `log` | 2.7 | 9.9 | 3.0 | 0.7 | 2.2 |
| `log10` | 4.9 | 12.7 | 3.2 | 0.8 | 5.2 |
| `atan` | 11.8 | 8.8 | 7.1 | 0.8 | 12.0 |

- Built for this CPU, CORE-MATH is as fast as the system library or faster,
  except `tan` (a third slower). Built for any PC it is up to 3.7 times
  slower on `tan`, `log` and `log10`, because the fused multiply-add it leans
  on becomes a call into the system library instead of one instruction.
- On a CPU with no fused multiply-add at all (before about 2013) that call
  is done in software: 100 to 2,200 ns per call (mimicked with
  `GLIBC_TUNABLES=glibc.cpu.hwcaps=-FMA,-FMA4`). Still correct, only slow.
- numpy's AVX-512 code is the fastest by far (eight values at a time), which
  is what it gives up accuracy for.
- Both CORE-MATH builds give the same answers (compared on 2,000,000 values
  per function).
- For what the app does with these functions on the CPU (a `tan` or two per
  filter, a `log10` per window of a run) any of these speeds is far below
  anything that could be noticed: a thousand calls at the slowest figure is
  2 ms. It would only matter in a loop over every sample.

#### Piece 5g: source separation, what the maintainer has said so far (2026-11-14)

- **Only the installed models count for now.** They are in
  `<deployed app>/.config/audio_separator_models`, seven models of three
  families:

  | Family | Files |
  |---|---|
  | Demucs v4 (HTDemucs) | `htdemucs.yaml` with `955717e8-8726e21a.th` (the one the settings name today, mode "instrumental") |
  | BS-Roformer | `model_bs_roformer_ep_368_sdr_12.9628.ckpt`, `bs_roformer_vocals_revive_v3e_unwa.ckpt`, `bs_roformer_instrumental_resurrection_unwa.ckpt`, each with its `.yaml` |
  | MelBand Roformer | `mel_band_roformer_kim_ft2_unwa.ckpt`, `mel_band_roformer_kim_ft2_bleedless_unwa.ckpt`, `mel_band_roformer_instrumental_bleedless_v3_gabox.ckpt`, with two `.yaml` |

  That is two network designs to write on torch C++ (Demucs; the Roformer,
  whose two kinds differ in how the spectrum is cut into bands), the way
  `audio-separator` runs each (about 5,500 lines of Python there: loading
  and normalising the audio, chunks with overlap, the stems), and reading
  the weight files, which are PyTorch's own zip-and-pickle format.
- **The model folders are put in order with this piece.** Today the
  Python app has two: `.config/` (settings backups, logs, reports, fonts,
  OCR dictionaries, and the separation and ISC models) and `models/` (ISC,
  OCR, Silero VAD, SSCD). **Decided (maintainer, 2026-11-14): one hidden
  `.config` folder next to the programs, everything in it, the models too;
  the settings file stays beside the programs.**

  ```
  vsg, vsg-gui, vsg-gpu, ffmpeg, ffprobe
  vsg.toml                  the settings
  .config/
    logs/  reports/
    fonts/  ocr/            dictionaries and the like
    models/
      separation/  isc/  sscd/  ocr/  silero_vad/
  ```

  Where a kind of model is looked for stays a setting (the Python app has
  `source_separation_model_dir`), empty meaning its folder under
  `.config/models/`. Not built yet: it comes with the first command that
  loads a model by name.
- **HTDemucs first** (maintainer: the one normally used).
- **How the Python app runs HTDemucs, as read from the code** (to be
  ported step for step):
  1. The app writes the 48 kHz mono audio as a WAV and, for a track longer
     than 5 minutes and 15 seconds, separates it in windows of 5 minutes
     with 15 seconds of real audio either side, keeping only the middle.
  2. `audio-separator` (0.44.2) loads the WAV at the rate it is told, which
     is the audio's own 48 kHz: nothing is resampled, and the model, which
     was trained on 44.1 kHz, is given 48 kHz samples as they are. Mono
     becomes two equal channels.
  3. The mix is brought to zero mean and unit spread, and the model is
     applied the way Demucs does: twice, each time moved by a random number
     of samples up to half a second and moved back (the "shift trick"), in
     segments of 7.8 s (39/5, from the weights file) that overlap by a
     quarter and are blended with a triangle.
  4. Each of the four stems is brought down to a peak of 0.9 when it is
     above that, cut to 16-bit whole numbers and written as a WAV.
  5. The app reads the stems back (16-bit to float, the two channels
     averaged) and takes the vocals, or for "instrumental" adds up the
     three that are not vocals.
- **The random shifts make the Python app's separation differ from run to
  run**: `random.randint` without a seed. **Maintainer, 2026-11-14: that
  should not be; separation must give the same result every time, like
  the correlation.** The native code uses fixed shifts (see "Differences
  on purpose").
- **Order of work for 5g**: the weights reader (done); the HTDemucs
  network on torch C++, checked stage by stage against the Python model on
  the GPU (done); the way it is applied (steps 3 to 5 above) and the app's
  windows (done, in the worker); the settings (mode, model, model folder,
  timeout, method and delay mode for separated pairs) and the use from
  `vsg correlate --separate` (done); then the Roformer and its two kinds
  (**set aside by the maintainer on 2026-11-14 until the rest of the app
  is ported**: see "Set aside for later").
  Still open for HTDemucs: the `.config/models/separation` folder is only
  looked in, nothing puts models there yet (the setting can point at the
  Python app's folder meanwhile); which pairs of a job are separated is
  the analysis step's matter (the Python app keeps a switch per source in
  the job layout, and separates Source 1 once for all its pairs).

##### What was built and found (HTDemucs, 2026-11-14)

- **The network** (`src/gpu/htdemucs.cpp`) follows the Python model
  (`demucs/htdemucs.py`, `hdemucs.py`, `demucs.py`, `transformer.py`,
  `spec.py` in `audio-separator`'s copy) operation by operation, reading
  its sizes from the weights file. Compared with the Python model on the
  GPU stage by stage (`Tests/native_port/separation/compare_forward.py`):
  the spectrogram, the four encoder layers of each branch, the transformer
  after each of its five layers, the four decoder layers of each branch,
  the way back from the spectrogram and the output, 37 stages in all, on
  five blocks (real audio of a full segment, real audio shorter than one,
  noise, 5,000 quiet samples, silence). Every stage the same bytes.
- **`F::linear` of the C++ API is not Python's `F.linear`.** It multiplies
  and then adds the bias as a step of its own; Python's calls
  `torch.linear`, one operation, and the last digits differ (found in the
  cross-attention layers, about 1e-6 apart). `torch::linear` is the same
  function as Python's. Every linear step uses it.
- **The GPU library's attention kernel changes between torch releases.**
  Built against 2.12.1 the worker matched the Python model (2.12.1) on
  every stage; built against 2.14.1, the pinned version, it differed from
  the first attention layer on, by up to 8e-6 where the numbers reach 40.
  The two releases carry different builds of that kernel (AOTriton 0.11.2
  and 0.13.0). With attention worked out by plain matrix products
  (PyTorch's own other path) the worker built against either release and
  the Python model give the same bytes on all 37 stages of all five
  blocks. The model therefore turns the kernel off (see "Differences on
  purpose"); `vsg-gpu htdemucs-forward` can turn it back on for
  measurements.
- **How the model is applied** (`src/gpu/separate.cpp`) follows
  `apply_model` and what surrounds it: mean and spread of the mix (torch's
  own sums on the CPU, with one thread as the Python worker runs), the two
  shifted runs, segments of the model's own length a quarter overlapping
  (each widened to full length with the real audio around it), triangle
  weights, the stems back at the mix's level, the peak rule, the cut to 16
  bits, the channel average, the stem or the sum of three.
- **Read from the code and confirmed by the bytes**: the stems' WAV files
  are 32-bit (the input is a float WAV, so the library asks ffmpeg for
  `pcm_s32le`) holding the 16-bit numbers in their upper half, and the app
  divides by 2^31 - 1 in 32-bit floats, which is 2^31: a sample is its
  16-bit number over 32,768, not over 32,767.
- **Compared with the Python app on real audio**
  (`Tests/native_port/separation/compare_separate.py`: the app's own worker
  script with the installed model; Princess Resurrection episode 1,
  Blu-ray, track 3, 48 kHz mono): 0.3 s (shorter than the shifts), 40 s,
  30 s made loud (a stem above the peak), 315.5 s (two windows, the
  second half a second long) and 640 s (three windows); "instrumental"
  for all, "vocals" for the three short ones. Every window's four stems
  as the model gave them and the final answer: the same bytes, with the
  worker built against torch 2.12.1 and against 2.14.1. The 640 s took
  the Python app 47.9 s and the worker 41.9 s.
- **Where the Python app's separation fails, the worker fails** and says
  why: a window of digital silence, a window with no spread (in Python a
  check inside the model trips over the division by zero), a needed stem
  too quiet to be written. See "Python behaviour kept as it is", 21.
- **How far apart two runs of the Python app are** (40 s of real audio,
  the app as it is, run twice): 97 % of the "instrumental" answer's
  samples differ, by up to 0.040 where the signal reaches 0.11, on average
  by 28 steps of 1/65536; 75 % of the "vocals" answer's, by up to 0.012
  where the signal reaches 0.38. The fixed version differs from either
  run by the same amounts (it is one more run, with shifts that happen to
  be 0 and 11,025). So nothing is lost by fixing them, and the answer
  stops changing.
- **Whole runs of `vsg correlate --separate` against the Python app**
  (`Tests/native_port/separation/compare_run.py`; the release build on
  torch 2.14.1 against the app's own path on 2.12.1: decode, the app's
  `apply_source_separation` starting its worker script, filter, the
  correlation job, delay selection; the worker script given three lines
  that hold the shifts still and turn the attention kernel off), two whole
  episodes with the installed model, each track 23.6 minutes in five
  windows:

  | Run | Windows | Delay | Python | Native |
  |---|---|---|---|---|
  | Blu-ray Japanese against the Blu-ray's English dub, "instrumental", the defaults for separated pairs (GCC-PHAT, Mode (Clustered)) | 655 | +4 ms | 218 s | 189 s |
  | Blu-ray Japanese against the US DVD's Japanese, "vocals", SCC, Mode (Most Common) | 703 | +662 ms | 211 s | 187 s |

  Every window's place, delay and confidence the same 64-bit values, the
  delay chosen, the diagnosis and the stability record the same, and every
  log line of the native run is one of the Python app's, in its order. The
  lines only the Python app logs are its "DEBUG" lines, the library's
  progress bars and the lines about its Python program.
- **Thread count matters for the mean and the spread**: torch splits a
  long sum between its CPU threads. The Python worker runs with one
  thread (`OMP_NUM_THREADS=1`); the native worker sets one thread for
  this task.
- **In the suite** (`tests/test_gpu_separate.py`, reference by
  `tests/reference/gen_separation.py`): a small HTDemucs with made-up
  weights (`tests/data/separation_tiny/`, 1 MB, written the way the
  library writes its own) run through the library and the app's worker
  script on made-up signals, six runs in both modes (three windows, one
  pass, shorter than a segment, shorter than the shifts, silence, a flat
  signal), compared on the model's own 32-bit stems of every window and
  on the answer; 20 sets of stems through the library's own stem writing
  and the app's reading for the rules after the model (peaks at, just
  above and just below 0.9; stems at, just above and just below the
  silence limit; numbers a hair to either side of a 16-bit step; one and
  two samples; numbers that are not finite); 74 window plans out of the
  app's own loop.
- **The engine's side in the suite** (`tests/test_correlate_separated.py`,
  the small model): a pair separated and correlated in both modes; the
  method and delay mode for separated pairs; nothing separated unless the
  pair asks and a mode is set; a track that cannot be separated (silent,
  flat) leaving both as they were, with the numbers of the plain run; the
  time limit; a track of 320 s done in two windows; the model list in five
  spellings; a model missing, damaged (checksum), listing none or two, of
  another kind, with two weights files, and the default folder.
- **The engine's side broken on purpose** (15 breaks): the count of
  five-minute pieces, "0 is two hours", the two-hour cap, when the time
  line is logged, a mode not known as one, the checksum not checked, any
  weights file taken, two listed models accepted, the method for
  separated pairs not used, the delay mode for them not used, the pair's
  own wish ignored, the first track kept separated when the second fails,
  the window length doubled, the first track separated twice in place of
  the second, the time limit not kept: each fails tests.
- **The worker's side broken on purpose** (23 breaks): the silence
  limit, the cut towards zero, the channel average, the scale of the peak
  rule worked out in 64 bits, a wrong stem in the sum, a shift one sample
  off, the widening of a segment off by one, the trim, the triangle, the
  mean left out, the spread taken another way, both rules of the window
  plan, and in the network the frequency embedding, sines and cosines
  swapped, a side branch's scale, a cross-attention scale, the wrong
  input to a cross layer, the spectrogram one column off, each of the two
  position embeddings, and the attention kernel left on: each fails
  tests. Two do not, and cannot: lowering a peak of exactly 0.9 is a
  multiplication by 1, so "above" and "at or above" are the same rule;
  and `F::linear` in place of `torch::linear` gives the same bytes at the
  small model's sizes (it shows on the installed model, which is where it
  was found).
- **VideoDiff is to be reworked later** (maintainer): the port is as the
  Python app has it; its weak results on real files are a matter for that
  rework, not this port.
- **Nothing may be lost on the way: options, settings, features.** Checked
  2026-11-14: the Python app has 164 settings; 60 are in the native app
  under the same name (54 before source separation, which brought six;
  its seventh, `source_separation_device`, is not carried: see
  "Differences on purpose") and a few more under another (the log and mux
  settings, the tool paths). The other 104 belong to pieces not ported yet
  (OCR 18, stepping correction 27, video-verified 13, subtitles 5,
  chapters, post-mux, paths), to the analysis step (`analysis_mode`,
  `analysis_lang_source1`, `analysis_lang_others`, `sync_mode`,
  `stepping_enabled`), or are switches of the Python implementation with
  nothing to switch here (`correlation_run_in_subprocess`,
  `audio_decode_native`, `ocr_run_in_subprocess`,
  `video_verified_run_in_subprocess`; `videodiff_path`,
  `videodiff_error_min`, `videodiff_error_max` are read by no code).
  Proposed: a table of every Python setting with where it went (ported
  under which name, comes with which piece, or dropped and why), and a
  test that fails when a Python setting is not in it.

#### Piece 6d: video-verified sync, what was read and measured before the port (2026-11-14)

- **What the Python code is** (5,938 lines): the matcher
  (`sliding_matcher.py`, `sliding_core.py`), six ways to describe a frame
  (`backends/`: ISC, SSCD mixup, SSCD large, pHash, dHash, SSIM), the step
  that runs it once per source (`preprocessing.py`), the sync mode
  (`plugin.py`), the frame audit (`frame_audit.py`), the visual check
  (`visual_verify.py`, a report that is off unless
  `video_verified_visual_verify` is set), the subprocess entry
  (`sliding_subprocess.py`; here the GPU worker), and
  `frame_utils/frame_hashing.py`.
- **`frame_hashing.py` is called by nothing** (398 lines; only
  `frame_utils/__init__.py` names its functions). It is the only user of
  `imagehash`, and with `visual_verify.py` the only user of Pillow. Not
  ported unless the maintainer says so. Nothing in this piece uses OpenCV.
- **How the Python app gets a frame's pixels.** `core.ffms2.Source(video,
  cachefile)` gives the decoded picture in the video's own format (the
  plugin asks ffms2 for no conversion when the format is planar and in the
  machine's byte order), then
  `core.resize.Bicubic(clip, format=vs.RGB24, matrix_in_s="170m")` turns it
  into 8-bit RGB. That resize is the zimg library called with settings
  VapourSynth builds per frame (`vsresize.cpp`, R73, read for this):
  bicubic for the chroma with zimg's default parameters, no dither, full
  range RGB out, CPU type "auto, 512-bit allowed"; from the frame, as the
  ffms2 plugin sets them: chroma position, range (limited when the video
  does not say), matrix, transfer and primaries. **The frame's own matrix
  wins over `170m`**: `170m` is only used when the video does not say. A
  frame the decoder marks interlaced is converted as two fields, each
  half the height.
- **Measured: ffms2 and zimg alone give the Python app's pixels.** A test
  program (`Tests/native_port/frames/rgb_probe.cpp`: ffms2's own interface
  at the commit in `libs/`, our FFmpeg, the system's zimg 3.0.5, which is
  the one the Python app's VapourSynth loads) against the Python app's own
  `open_clip` (`python_side.py`), on six real files, 142 frames each (30
  in a row, 60 anywhere, 8 places walked backwards, the first and last
  two): **all 852 RGB frames byte-identical.** The files: 1080p H.264 WEB
  (matrix given), 1080p H.264 BD remux (no matrix given), 1440x1080
  10-bit HEVC, 720x480 H.264 marked interlaced (the two-field path),
  720x480 H.264 progressive, 720x480 MPEG-2 DVD. So frame reading needs
  no VapourSynth.
- **What the times and the rate are.** A frame's `_AbsoluteTime` in the
  plugin is `((time base num / 1000) * pts) / time base den` in doubles,
  from the index: no decoding needed here (the Python code fetches the
  frame to read it). `clip.fps` is ffms2's `FPSNumerator /
  FPSDenominator`, reduced.
- **Which sources are matched.** MPEG-2 or MPEG-1 video, and anything
  whose content type is "interlaced", is not matched: the audio delay is
  used. Rates more than 1 % apart are not matched either.
- **The descriptors are made on the GPU, the scoring on the CPU.** Both
  pHash and SSCD mixup put the RGB planes on the GPU as float32 / 255 and
  resize there (`F.interpolate`, bilinear): pHash to 128x128 (hash size
  32), then luma, a DCT by matrix products, the low 32x32, a bit per
  number above the median of all but the first; SSCD to 320x320, ImageNet
  mean and deviation, the TorchScript model. `cosine_slide` and all that
  follows (the best slide, the real time difference of the matched pair,
  the vote, the confidence) is numpy and plain Python.
- **The model file is on this machine** (the deployed app's
  `models/sscd/sscd_disc_mixup.torchscript.pt`); nothing to fetch for it.
- **zimg releases**: 3.0.5 (2023-06, the system's) and 3.0.6 (2025-08:
  two fixes to AVX-512 code this conversion does not use). No VC-1, M2TS
  or TS file was found to try BestSource against ffms2 on.

#### The report on the main window, notes (2026-12-02)

- **A job's notes are the engine's** (`src/engine/analyze.cpp`): a source
  whose delays come in steps (with stepping correction on, off, or the
  source separated), and a source whose delay varies (the stability
  check's own finding). The window counts and shows them; it does not
  decide what one is. The summary after a run has "Jobs with notes".
- **How steady each source's delays were** is the record the Python job
  hands its report (`sync_stability_issues`); the reference now holds it
  and the native result is the same on all 23 cases, a source that
  wobbles by 2.5 ms and a stepped one among them.
- **6 rules broken on purpose; all fail a test.** Whole suite, debug
  build: 1,828 passed, 2 skipped.

#### SoXR in our FFmpeg, notes (2026-12-02)

- **Found by the first run on a real file**: a job failed at its first
  decode ("Requested resampling engine is unavailable"). `libs/soxr`
  (0.1.3, as published), `mk/soxr.mk`, FFmpeg `--enable-libsoxr`.
- **Installed into our FFmpeg's prefix**, so that whatever links our
  FFmpeg statically finds it where FFmpeg's own pkg-config file points;
  FFmpeg's configure wants the maths library named for a static SoXR
  (`--extra-libs=-lm`). The GUI's CMake build asks FFmpeg's link list
  again at every configure (it kept the old one in its cache).
- **`vsg decode` took no notice of `analysis.use_soxr`** (it always
  decoded with FFmpeg's own resampler); it reads the setting now, as its
  help says ("as the correlation gets it").
- **Same samples as the machine's FFmpeg**: a 44.1 kHz tone resampled by
  ours, by `/usr/bin/ffmpeg` and by the fork's own build is the same to
  the bit (`tests/test_ffmpeg_soxr.py`).
- Whole suite, debug build: 1,820 passed, 2 skipped.

#### GUI, step 4: the analysis step, notes (2026-12-02)

- **The first step, and the job's shell with it.** `src/engine/analyze.cpp`
  holds the queue's loop (the Python worker's), a job's shell (the
  Python job's: folder, log, tools, work folder, the step, the lines
  around it) and the analysis step. The step calls what was ported
  before (`src/analysis`: track choice, container delays, the delay
  chain, the global shift; the measurement itself is the `correlate`
  command's, now a function both use: `Engine::correlate_pair`, and
  `videodiff_pair`). A failure inside comes back as its error and the
  job words it as the Python app does ("[FATAL] Analysis phase failed:
  ...").
- **The reference is the Python job itself**: `tests/reference/gen_analyze.py`
  calls `JobPipeline.run_job(and_merge=False)` on files made by
  `analyze_media.py` (noise moved by known amounts, PCM in Matroska,
  with container delays, languages, a step, a file without audio, one
  that is no media) and keeps every line it logs and its result. The
  first comparison had 17 of 19 cases the same to the line; the other
  two were the reference's: the Python app had decoded the pictures with
  another FFmpeg (it is given ours now, as its FFmpeg folder setting
  would), and one case passed a file the job discovery never lets
  through.
- **What a comparison sets aside**: the lines that run a program, the
  "[Tools]" lines, the time of day, how long the windows took, the
  audit trail's lines, and the native run's one line saying the
  measurement has its own process.
- **numpy's spread of 32-bit audio** (`np::std` of floats, worked out in
  32 bits) was added for the step's "[DECODE DEBUG]" lines; they match
  the Python app's to the last digit shown.
- **`--log <file>` and a job's own log** are one stream: with `--log`
  the job's lines go to that file and the job's folder gets no log.
- **A warning of a job is in the app log too** (the rule that warnings
  and errors always are); the job's other lines are not.
- **In the window** the queue cannot be changed while it is worked
  through. The test step "stop-at" presses Stop as a given job begins.
- **12 rules broken on purpose; all fail a test.** Whole suite,
  debug build: 1,816 passed, 2 skipped.

#### GUI, step 3: the settings window, notes (2026-12-02)

- **The layout is the Python window's own.** `tests/reference/gen_settings_window.py`
  builds the tabs of `python/vsg_qt/options_dialog` without a display and
  reads off every control that holds a setting: its tab, the box it is
  in, the bold line it stands under, its label, its kind, its tip. It
  writes the reference (`tests/data/settings_window.json`) and, from the
  same, the table the native window is laid out by
  (`src/gui/settings_layout.inc`).
- **Which native setting stands behind a Python one is found by name**
  when the window opens (`nativeFor`): the Python name is the native key
  ("dense_window_s", "output_folder") or the native group and key
  ("ocr_font_name", "log_compact"). So a setting added to the engine under its usual name turns
  its row on without the window being touched; the test's list then has
  to lose the name.
- **A native setting nobody gave a place** would be shown in a tab
  "Other", never out of reach; the test requires that there is none.
- **A box that comes a second time** in the Python window's order (the
  stepping tab's main box, around the Rubberband box nested in it) is a
  second box here, titled "(continued)".
- **Saving is one engine command** for everything that changed; a value
  that is refused does not keep the others from being stored.
- **A number is set in a box with arrows** (maintainer, 2026-12-02: the
  arrows are how values were tried and adjusted). One press goes as far
  as in the Python window and the unit after the number is its (" s",
  " ms", " dB", " %": read off the Python boxes with the rest of the
  layout); the range is the engine's. The box shows as many decimals as
  the Python one, and never fewer than the value, its default or its
  range are written with, so that showing a value cannot round it; a
  value that was not touched is sent to nobody. Six more rules broken on
  purpose, all caught (the settings and window tests; the engine was not
  changed, so the whole suite was not run again).
- **10 rules broken on purpose; all fail a test.** An eleventh showed a
  table of two renamed settings to be dead code (the name rule already
  finds them); it was removed. Whole suite, debug build:
  1,783 passed, 2 skipped.

#### GUI, step 2: the folders and the app log, notes (2026-12-02)

- **What the app log takes** (`src/base/log.cpp`, `for_app_log`): a
  warning or an error; a line with a source (a library: Qt, FFmpeg,
  "stderr"); any line logged while no command runs (the program starting:
  the settings file brought up to date); and the lines written for it
  alone (`log_app`: the start with the command line, every command's
  end, a window's folders and its orderly end). A command's own info
  lines go to the front end and to a job's files, not here. The engine
  marks a command's start and end (`log_in_command`).
- **A line that comes before the file is open is kept and written once it
  is** (`log_app_ready`): Qt speaks up while the window opens, before the
  engine has read where the logs go.
- **The terminal's error stream is captured by the window only**
  (`log_capture_stderr`): the stream becomes a pipe, a thread hands every
  piece on to the real terminal as it is and makes a log line of every
  whole line. The command line's terminal is its user interface and is
  left alone. Before the window ends the stream is put back and the
  thread waited for (`log_release_stderr`); at a fatal signal the crash
  handler empties the pipe itself (`log_drain_stderr`, only calls that
  are safe there).
- **Times in the log are local**; they were UTC.
- **The settings file from before** (`vsg.toml` next to the programs) is
  moved into `.config` the first time a program starts without
  `--config`; the app log says so. The old `logs/` folder next to the
  programs is left where it is.
- **The logs are beside the settings file in use**, so a test's settings
  file has its own logs; every other folder is next to the programs or
  where its setting says.
- **Tests of the folders next to the programs** give the built program a
  second name in a folder of the test's (a hard link).
- **22 rules broken on purpose; all fail a test.** The release build's
  own tests (the crash record of the command line and of the window)
  pass. Whole suite, debug build: 1,773 passed, 2
  skipped (the two tests of the crash record, which run in the release
  build).

#### GUI, step 1: job discovery and the main window, notes (2026-12-01)

- **`src/jobs` is a new module** (on `base` only): which files make a
  job and the queue's order. The selection rules and the layouts go
  there too. The engine's call sorts what it found for the queue, so the
  command line and the window show the same order.
- **Paths are Python's**: a path is taken as `pathlib` writes it
  (`py::path_str`: repeated slashes, "." parts and a slash at the end
  go), a file's ending as `Path.suffix` has it in Python 3.13, a folder's
  files in the order of sorted paths. A name that is no UTF-8 is compared
  with Python's stand-in characters for its bad bytes, so such names
  sort as they do there.
- **The window holds no rule.** It asks the engine for the jobs
  (`Engine::jobs`) and for a file's tracks (`Engine::track_list`) and
  shows the answers; the tests require the rows to be what `vsg jobs`
  and `vsg track-list` print.
- **How the window is tested**: `vsg-gui --test-script <file>` takes a
  list of steps that do what a user would (drop paths, fill the pop-up,
  press a button by its name, select rows) and writes what the window
  shows as JSON (`state`) or as a picture (`snapshot`). Each step waits
  for the engine to end what the one before set off. It runs without a
  display (`QT_QPA_PLATFORM=offscreen`); the pictures are for looking
  at, the tests read the JSON.
- **Events reach the window queued**, whichever thread a line comes
  from: a message Qt writes while a widget is being drawn must not
  change the log widget right then.
- **Not in Python's reference**: a source without permission (a test
  would not hold under root); the window's drag and drop itself (the
  step "drop" starts where a drop ends).
- **23 rules broken on purpose** (13 of the discovery and the queue's
  order, 10 of the window); all fail a test. Whole suite, debug
  build: 1,760 passed, 1 skipped.

#### Piece 6f, part 7: a whole track, notes (2026-12-01)

- **The loop is a module's, not the engine's.** `ocr::run_track` takes
  the parsed track, the model as two questions and the settings, and
  gives back the track and what was written; the engine reads the file,
  starts the worker, and writes the outputs.
- **One worker for a track**: `vsg-gpu ocr-session` loads the model once
  and answers a line per picture; the app decides the next question from
  the last answer (a picture nothing was read from is asked again for
  its text alone). The earlier `vsg-gpu ocr` (a list of pictures in one
  request) stays for the model's own test; both go through the same
  code for a picture.
- **Compared in two steps, because the two model runs are not the same
  to the pixel** (the exact way against the Python app's fused one; see
  "Set aside for later"). Given the same answers, everything the command
  writes is the Python app's; given its own model, what differs is told
  apart from that.
- **Real tracks** (the first 30 pictures of each; a copy of the app's own
  OCR folder; spell checker and debug folder on):

  | Track | Subtitles | From Python's answers | Answers the same | Same words | Track lines identical |
  |---|---|---|---|---|---|
  | Lupin the Third: The Fuma Conspiracy (DVD) | 30 | 141 files, all the Python app's | 26 | 30 | 28 of 28 |
  | 009-1 (DVD) | 19 | 82 files, all | 16 | 19 | 17 of 17 |
  | Aesthetica of a Rogue Hero (Blu-ray) | 31 | 185 files, all | 30 | 31 | 29 of 29 |
  | 18if (Blu-ray) | 17 | 115 files, all | 16 | 17 | 17 of 17 |

  Where the two models' answers differ it is in a box's numbers (a
  thousandth of the frame here and there); after the boxes are shrunk to
  the pixels the tracks came out the same. Time: 109 s for the Python
  app, 114 s for the native command, model loading included.
- **Unknown words are compared in any order** wherever they are listed:
  the Python app's order comes from a set and changes from run to run.
- **Message numbers 859 to 862.**
- **Left for the job (piece 7)**: `wrapper.py` (the kept copy of the
  image track, the track's new codec, attaching the OCR font), the job's
  logs folder and debug folder as the places handed in, and the final
  audit's reading of the pixel check's counts.
- **10 rules broken on purpose; all fail a test.** Whole suite, debug
  build: 1,692 passed, 1 skipped.

#### Piece 6f, part 6: the report and the debug folder, notes (2026-12-01)

- **OpenCV is in `libs/`** (maintainer, 2026-12-01): the whole 5.1.0
  release as published, the newest, rather than a trimmed copy or the
  5.0.0 the Python app happens to have. `mk/opencv.mk` builds its core
  and image-processing modules, the two those need (geometry, flann)
  and the HarfBuzz in its own `3rdparty/` (5.1 draws text through it);
  everything else is off by name, nothing of the host is looked for,
  nothing is downloaded, no code path is picked by the CPU at run
  time. About 100 s the first time a build folder is made.
- **The size of the repository was looked at before taking the whole
  release**: everything on all branches was 48 MB stored; GitHub's
  figures for a repository's size are advice (1 GB "ideal" on one of
  its pages, 10 GB on another), the enforced ones are 100 MB a file and
  2 GB a push.
- **Which OpenCV draws the labels matters to the reference, not to the
  app.** 5.0.0 and 5.1.0 draw the same boxes and differently spaced
  label text. The Tests venv's `opencv-python` was moved to 5.1.0.95 so
  the reference is made with the release in `libs/`; the generator
  refuses to run with another.
- **Only the drawing is OpenCV's.** PNG files are written by
  `src/ocr/png` with our zlib (OpenCV's own file module would bring
  libpng); the picture laid on black is three lines of our own.
- **Python's JSON layout has one writer now**, `src/base/pyjson.h`, used
  by the track's JSON form (6c) and by these files.
- **`record_subtitle` is the pipeline's bookkeeping**, between reading a
  picture (part 2) and writing the track (part 3); part 7's command
  calls it for every subtitle.
- **Left for part 7**: where the report and the folder go and what they
  are called (`_get_report_path`, the logs folder, the time stamp), the
  settings `ocr_debug_output`, `ocr_generate_report` and
  `ocr_pgs_save_object_crops` (the debugger takes a Blu-ray subtitle's
  objects as pictures; making them from the track is the command's),
  and the two summary lines the pipeline logs.
- **libass was missing then** (in since 2026-12-01): the job's final
  audit draws rescaled subtitles with `ffmpeg`'s `ass` filter.
- **The first comparison had 8 of 1,516 files off**: 4 from the
  reference script reading its own files with line ends translated, 4
  the order within `low_confidence.txt`. Every picture matched at once.
- **11 rules broken on purpose; all fail a test.** Whole suite, debug
  build: 1,660 passed, 1 skipped.

#### Piece 6f, part 5: the fix-ups, notes (2026-11-29)

- **Two regular expression modules, not one.** The user's rules
  (`replacements.json`) go through Python's `re`, Subtitle Edit's through
  the package `regex`. They differ in what they take and in what a word's
  character, a digit, a space and a letter's other case are (each has
  its own Unicode tables: `re` Python 3.13's 15.1, `regex` 17.0), so
  the native reader has both as dialects.
- **PCRE2 gets a pattern with nothing left to interpret**: every plain
  character by its number, lists written out, ^, $ and the dot by what
  they mean in Python, no flags. \w, \d, \s and \b are questions
  PCRE2 asks back while it matches (callouts), answered from Python's
  tables. Ignored case is written out letter by letter from tables made
  by matching in the two modules, so PCRE2 never folds case itself.
  \p{L} and the other general categories go to PCRE2 as they are: its
  Unicode is the `regex` package's (17.0), and the test compares all 36
  on every character.
- **A pattern is refused as Python refuses it** (a look-behind of more
  than one width in `re`, a group referred to before it is closed, a bad
  escape, flags not at the start), because a rule Python leaves out must
  not run here. Refusals have their own numbers: 853 (Python refuses it
  too), 854 (not carried over), 855 (a replacement Python refuses), 856
  (PCRE2 gave up on a line).
- **Going through a text match by match follows Python**: after a match
  of no characters the next one may start at the same place but not be
  empty there again. The `regex` package's two oddities with
  replacements are kept too (a group number that is not there is only
  noticed when a match is replaced; a text too short to match is given
  back before the replacement is looked at).
- **The tables are generated and committed**: `src/ocr/pyregex_tables.inc`
  (`gen_pyregex_tables.py`), and the letters and capitals added to
  `src/base/pytables.inc` (`gen_pytables.py`).
- **The first comparison had 22 of 834 cases off, all in how patterns
  and replacements are refused; the fix-ups matched Python's on the
  first run.**
- **For part 7**: the settings `ocr_cleanup_enabled` and
  `ocr_low_confidence_threshold` are the two the Python app passes in;
  the per-line summary and the word lists' counts go to the log there.
- **16 rules broken on purpose** (8 in the regular expression layer, 8
  in the fix-ups)**; all fail a test.** Whole suite, debug
  build: 1,655 passed, 1 skipped.

#### Piece 6f, part 4b: the OCR folder and the word lists, notes (2026-11-28)

- **Only the reading half of `dictionaries.py` is ported** in this
  part. Changing the files (add, remove, import, export, backups) is
  the dictionary editor's and came with it (`src/ocr/dict_edit`, the
  editor's part D1, 2026-12-04); building the romaji list from JMdict
  and its download are the editor's part D2. The list itself
  (`romaji_dictionary.txt`) is read here like any other.
- **The OCR folder is handed in**; which folder it is (`.config/ocr`
  beside the programs) is decided where the run is set up (part 7). The
  Python code looked for it from the working directory.
- **A manager is made for a run**, where the Python module keeps one for
  the process; with the app's setting (each track in its own process)
  that is the same thing.
- **What is logged**: errors and warnings carry message numbers 850 and
  851; their wording is ours.
- **11 rules broken on purpose; all fail a test.** Whole suite, debug
  build: 1,644 passed, 1 skipped.

#### Piece 6f, part 4a: the dictionaries' tools, notes (2026-11-28)

- **Part 4 is done in two steps.** This one is the three tools, each
  against Python's own; the word lists, the rule and settings files,
  Subtitle Edit's lists and the validation that uses them are next (4b).
- **enchant is the host's** (maintainer, 2026-11-28): kept for what it
  was chosen for, using whatever checkers and dictionaries the machine
  has. pyenchant only loads the system's `libenchant-2`, so linking that
  library is the same thing. It must be installed with its development
  files (`libenchant-2-dev`); the build stops with that message when it
  is not. The dictionaries stay the system's too (an earlier note here
  said to put them in the repo).
- **PCRE2 and expat** are in `libs/`, built directly (`mk/pcre2.mk`,
  `mk/expat.mk`). expat's messages for a faulty document are word for
  word Python's (whose own expat is an older release). PCRE2 is built
  but not used yet: the fix-ups (part 5) are its first user, and its
  place in the layers test comes with them.
- **`str.lower()` is Unicode's full mapping**, and its one rule that
  looks at context (a capital sigma) needs two character properties
  Python does not hand out; the table generator reads them off what
  `lower()` itself does around a sigma.
- **Message numbers 850 to 852** are OCR's first.
- **5 rules broken on purpose; all fail a test.** Whole suite, debug
  build: 1,635 passed, 1 skipped.

#### Piece 6f, part 3b: font files, notes (2026-11-28)

- **In `src/subtitles`**, not in `src/ocr`: the job's font attaching and
  the GUI's font manager read fonts too. `FontWidths` moved there; the
  OCR module uses it.
- **The real files came first**: before any test font was made, the
  reader was run against fontTools on all 2,827 real files (14 s) and
  agreed on every one. The made fonts then showed the one rule the real
  files never meet (item 89).
- **Wiring left for part 7**: the pipeline's `_find_ocr_font_file`
  (find the OCR font's file, load its widths, warn when it is missing).
- **9 rules broken on purpose; all fail a test.** One gap the first pass
  showed (no character used a glyph that shares the last stored width)
  was closed in the test fonts. Whole suite, debug build: 1,586 passed, 1 skipped.

#### Piece 6f, third part: results into a track, notes (2026-11-28)

- **Split in two.** This part takes a font's widths as given numbers.
  Reading them out of a font file (`line_fit.py`'s `load_font_widths`)
  and finding the file of a font by its name in the fonts folder
  (`find_font_file`, `font_manager.py`'s scan) is the next part, so that
  real font files are compared with fontTools on their own.
- **Python adds floats up with a carried error** since 3.12 (`sum()`);
  the mean confidence is taken that way (`pystats::builtin_sum`). A
  plain sum differs in the last digit on one of the random tracks.
- **Not ported**: `output.py`'s branches for "line_regions", which only
  the removed engines filled.
- **The frame audit's OCR mark is now set** from the track's OCR record.
- **9 rules broken on purpose; all fail a test.** Whole suite, debug
  build: 1,508 passed, 1 skipped.

#### Piece 6f, second part: a picture read, notes (2026-11-28)

- **A new module, `src/ocr`**, above `subtitles` and below the engine.
  The model is not called from it: its two questions come in as
  functions, as the frame matcher takes its descriptors. The fix-ups
  come in as a function too until they are ported (part 5).
- **A result carries each line's way through the fix-ups** (text as
  read, what the fix-ups returned, a failure), which the Python record
  does not: the report and the debug folder (part 6) are fed from it,
  where the Python loop feeds them as it goes.
- **Checked on made pictures only.** Real answers of the model on real
  tracks go through this code in part 7, where whole tracks are compared
  with the Python app.
- **10 rules broken on purpose; all fail a test.** One gap the first
  pass showed (nothing told an alpha of 10 from 11 where it matters) was
  closed with a case.
- **Whole suite, debug build**: 1,481 passed, 1 skipped.

#### Piece 6f, first part: the model in the worker, notes (2026-11-28)

- **The picture question, answered by test**: the whole frame goes in.
  The test hands the worker full RGBA frames and compares the picture as
  it enters the model (laid on black) with Python's, by its bytes.
- **torch 2.12 and 2.14 differ in one more call than was known**:
  `softmax(x, dtype=float32)` of 16-bit numbers. torch 2.12 has a path of
  its own for it that gives other last digits on long rows (the vision
  encoder's 1,768 patches; not on the language model's 455); from 2.14
  on it is the same as making the numbers 32-bit first. transformers'
  plain attention makes exactly that call, so the reference script
  changes that one line (cast, then softmax) and the worker does the
  same: Python on 2.12.1 and the worker on 2.14.1 then agree in every
  byte. Found by running each step of plain attention under both
  versions (`Tests/native_port/ocr/attn_probe.cpp`); the worker built
  against 2.12.1's libraries matched the unchanged Python line on all 76
  stages, which showed the port itself was exact. (The earlier trial's
  "attention by hand" took the softmax in 16-bit floats, which is why
  it did not meet this.)
- **`vsg-gpu ocr` takes a list of pictures in one run.** The form that
  stays up for a whole track and answers picture by picture (as
  `describe-session` does) comes with the engine call in part 7, with the
  warm-up the Python pipeline does.
- **`"taps": true`** writes every layer's value, for finding where a
  difference begins (`Tests/native_port/ocr/taps_python.py`,
  `taps_compare.py`).
- **6 rules broken on purpose; all fail a test.** Whole suite, debug
  build: 1,472 passed, 1 skipped.
- **Not ported: the other three engines.** `paddleocr-vl-2x` (Pillow's
  Lanczos upscale first), `paddleocr-vl` (the GGUF file through
  llama.cpp) and `qwen35-4b`; and a frame whose sides are more than 200
  to 1 is refused, as Python refuses it.

#### Piece 6f: OCR, read and split into parts (2026-11-28)

The Python OCR package was read whole (`python/vsg_core/subtitles/ocr/`,
9,800 lines without the two parsers of 6e). What a track goes through,
as the app is set up today (`paddleocr-vl-native` for VobSub and PGS,
report and debug output on, font "Roboto Medium", colours kept for
positioned PGS lines):

1. the parser's full-frame picture of each subtitle (6e), laid on black,
   goes to the model whole, never cropped, with the prompt "Spotting:";
   the answer is lines of text, each with a box in thousandths of the frame;
2. the pixels are checked against the boxes (clean, empty, nothing read,
   pixels outside, bleed); nothing read but pixels there: asked again with
   "OCR:"; each box is then shrunk to the pixels inside it;
3. the lines are grouped: bottom, top, or positioned (VobSub by walking
   the lines up from the bottom and down from the top, PGS by the disc's
   own objects);
4. each line's text is put through the fix-ups (garbage lines, the user's
   replacement rules, Subtitle Edit's lists, the word lists and the spell
   checker for unknown words);
5. events are made (styles Default and Top, `\an4\pos` for positioned
   lines, sized to their disc box by the font's widths, a colour tag),
   repeats of one line across pictures are merged, and the report and
   the debug folder are written.

**Parts, in order:**

| | Part | Python | Brings |
|---|---|---|---|
| 1 | The model in the GPU worker: the picture's way in, the network, the answer as text | `vlm_backends/paddleocr_vl_torch.py`, transformers' model and image processor | nothing new |
| 2 | Lines from the answer, the pixel check, box shrinking, grouping, colours | `pipeline.py` (`_process_subtitles_vlm`), `_parse_spotting_output` | nothing new |
| 3 | Events and styles, the OCR records of a track, merging, the sizing rule | `output.py`, `line_fit.py` (the arithmetic), the OCR parts of `data.py` | nothing new |
| 3b | A font file's widths and names; the file of a font by its name | `line_fit.py` (`load_font_widths`, `find_font_file`), `font_manager.py`'s scan | a font file's tables read by us |
| 4a | The tools: Python's lower case, an XML file as a tree, the spell checker | `str.lower()`, ElementTree, pyenchant | PCRE2 and expat (in `libs/`), the host's enchant |
| 4b | Dictionaries and word lists: replacements, user words, names, romaji list, Subtitle Edit's files, which words are known, protected, or good results of a fix | `dictionaries.py`, `word_lists.py`, `subtitle_edit.py` (the files) | |
| 5 | The fix-ups | `postprocess.py`, `subtitle_edit.py` (the corrector, word splitting); `re` and the package `regex` | PCRE2's first use; Python's patterns read by Python's rules |
| 6 | The report and the debug folder | `report.py`, `debug.py`, `annotator.py`, the pipeline's calls of them | OpenCV 5.1.0 in `libs/` for the drawing; PNG files written with zlib |
| 7 | `vsg ocr <track>`: the engine call, one worker for a track, settings, events; whole tracks against the Python app | `pipeline.py` (`process`), `__init__.py`, `unified_subprocess.py` | done 2026-12-01: `vsg-gpu ocr-session`; answers saved and replayed |

Left for the job (piece 7): `wrapper.py` (the kept copy of the image
track, the track's new codec, attaching the OCR font). Left for the GUI
(piece 9): the dictionary editor's operations (add, remove, import,
export: done since, the editor's part D1), building the romaji list
from JMdict (a download: its part D2), and the style editor's preview
OCR.

**What the read showed:**

- **The picture question** (maintainer, 2026-11-28): the Python pipeline
  hands the model the whole frame (`sub_image.image`, laid on black by
  `rgba_to_rgb_on_black`), and the native `ImageSubtitle::image()` gives
  those same bytes (6e: 12,417 real subtitles). Part 1's test compares
  the picture as it enters the model.
- **Engines.** Four names are accepted: `paddleocr-vl-native` (in use),
  `paddleocr-vl-2x` (the same model after a Pillow Lanczos upscale),
  `paddleocr-vl` (a GGUF file run by llama.cpp; also what the style
  editor's preview uses) and `qwen35-4b` (another model, through a path
  the pipeline itself marks as incomplete). Part 1 ports the one in use.
- **The model's numbers.** Python runs torch 2.12.1 with the fused
  attention kernel and with torch's kernel auto-tuning on; both change
  last digits, and with them now and then a box edge by 1 of 1000 (see
  "torch package" and the PaddleOCR-VL findings). The reference for the
  tests is therefore the same Python model with attention computed from
  plain matrix products (transformers' "eager") and tuning off, which is
  what the worker does, as it does for separation. How far the app's own
  setup is from that is measured on real tracks in part 1.
- **Unknown words come out of Python in no fixed order** (a `set` turned
  into a list; the order changes from run to run). Compared as sets.
- **The debug pictures are drawn with OpenCV** (boxes, labels in its
  built-in font) and saved by Pillow. Part 6: drawn with OpenCV here
  too, saved as PNG by us.
- **`preprocessing.py`, `region_detector.py` and `preview_subprocess.py`**
  are reached only through the engines not in use or by nothing.

#### Piece 6e, second part: moving an image track, notes (2026-11-28)

- **Nothing of a picture is touched**: a VobSub track gets a new .idx
  (the .sub is only read, for the stop times), a PGS track a new .sup in
  which only the segments' times differ. One whole number of milliseconds
  moves the whole track.
- **The .idx comes in as bytes read one character a byte** (Latin-1), as
  the Python step hands it over. That step reads the file in text mode,
  which turns `\r\n` into `\n` first, and writes it back as Latin-1: the
  reading and writing of the file belong to the job (piece 7).
- **Left for the job (piece 7)**: which mapping a track gets (verified
  offset, whole-frame delay, audio delay), the two settings, the step's
  handling of a failed shift, and the final audit's use of the sanity
  counts (`postprocess/auditors/bitmap_timing.py`).
- **8 rules broken on purpose; all fail a test.** One gap the first pass
  showed (nothing reached the closing up of blank lines) was closed with
  two index texts.
- **Whole suite, debug build**: 1,449 passed, 1 skipped.

#### Piece 6e, first part: the two parsers, notes (2026-11-28)

- **For image subtitles and OCR the Python app is matched as it is**
  (maintainer, 2026-11-28): its VobSub, PGS and OCR behaviour was arrived
  at over a long time and much of what looks odd in it is deliberate.
  Differences are still listed; none is changed, and a concern goes on
  the "Set aside for later" list instead of being raised as a fault.

- **The test tracks are written by the reference script itself**, byte by
  byte: our ffmpeg cannot make a VobSub or PGS track from text. They are
  tiny (48 KiB in all) and each meets a rule on purpose; the real tracks
  compared outside the suite are the check that real discs read the same.
- **Python's reading of the index file is kept to the letter**: digits of
  any script count as digits (`\d`, `int()`), a language id may be in any
  script (`\w`), a palette colour is read as `int(text, 16)` reads it
  (a sign, `0x`, underscores), bad bytes become U+FFFD, a line ends at
  `\n`, `\r\n` or `\r`.
- **12 rules broken on purpose; all fail a test.** One gap the first
  pass showed (nothing checked that an epoch start forgets earlier objects
  and colours) was closed with a case.

#### Piece 6d, fifth part: the frame audit, notes (2026-11-28)

- **The audit changes nothing**; it is a count and a report. Which track
  it is run on, where the report goes and the setting that asks for the
  report (`video_verified_frame_audit`) belong to the sync step (piece 7).
- **`ocr_origin` is never set yet**: the Python audit marks a track that
  came from OCR; the mark comes with the OCR piece (6f).
- **The report's file name keeps letters and numbers of every script**
  (Python's `str.isalnum()`), so a Japanese job name stays readable. The
  table of those characters is generated from Python like the digit
  tables (`src/base/pytables.inc`), and checked for every character.
- **The frame index's folder is now made when it is missing**, as the
  Python app makes its `ffindex` folder (`src/media/frame_index.cpp`).
- **6 rules broken on purpose; 5 fail a test.** The sixth cannot change a
  count: a line whose times are whole centiseconds already is never
  shortened or lengthened by storing it.

#### Piece 6d, fourth part: the command, notes (2026-11-28)

- **One worker for a backend's whole pass** (maintainer, 2026-11-28: a
  "run" is one backend doing all its windows, then cleaning up, as the
  Python subprocess does). `GpuSession` (`src/engine/gpu_worker`) starts
  `vsg-gpu describe-session`, which makes the model ready once and then
  answers one line of standard input per batch (`{"count", "width",
  "height"}`: the pictures are in a shared block, the descriptors come
  back in another). The worker's reading runs on a thread of the engine;
  requests are made from the thread that runs the command. The process
  runner can now hand a caller the child's standard input (a socket, so a
  worker that has died is an error and not a signal).
- **The engine forms the batches**: a window's frames in order, 32 at a
  time, the rest at the end, one request each. That is the Python
  backend's grouping, and an SSCD descriptor's last bits depend on it
  (item 62): sending a window as one batch was caught by the first case.
- **On a real 1080p video against itself** (9 places, 10 s windows, ±5 s:
  6,480 frames a pass): 0 frames, HIGH, both backends; 81 s for the two
  passes together.
- **Lighter checks from here on** (maintainer, 2026-11-28: the break runs
  and repeated suite runs were taking too long): a handful of rules
  broken per part (here 5, all caught), the whole suite once at the end.
- **The job's own part** (which sources are matched, the per-source log,
  handing the result to the subtitle step as `MatchDetails`) comes with
  piece 7.

#### Piece 6d, third part: the descriptors in the worker, notes (2026-11-27)

- **After a break of twelve days** the branch was as left (`8ba2d6fd`),
  `main` had not moved, and the suite still passed (1,235 and 1 skipped)
  on the updated system (kernel 7.3.4). Two of the six real videos used
  for the frame reader are no longer on disk (the Ogre's Bride WEB
  episode, the Princess Resurrection SD-on-Blu-ray one); another WEB
  episode stands in for the first here.
- **The worker gets pictures, not a video.** `vsg-gpu describe` reads N
  pictures as bytes (each its R, G and B planes) from a file or a shared
  memory block and writes N rows of floats. Decoding stays in `src/media`;
  the worker still includes nothing but torch.
- **Python on torch 2.12.1 and the worker on 2.14.1 give the same bytes**
  for both backends: the SSCD network (convolutions through the card's
  MIOpen library) included. One more answer to the torch question.
- **A picture's values are divided by 255 on the CPU**, as numpy does it
  in the Python backends (a table of the 256 answers); multiplying by a
  255th instead was caught.
- **The model file is not in the repo** (99 MB). The reference names it
  by its SHA-256; the test looks for it in `VSG_SSCD_MODEL`, then
  `.config/models/sscd/` beside the programs, then the deployed Python
  app's `models/sscd/`, and skips the SSCD cases when it is not that file.
- **`N ** 0.5` in the Python code** (the transform matrix's scale) is the
  square root exactly for every square side in use (32 to 256); the
  worker takes the square root.
- **41 rules broken on purpose, one at a time**; 39 make a test fail. The
  two that do not: leaving the network in training mode (this TorchScript
  file behaves the same either way), and accepting a memory share above 1
  (torch itself refuses it, so the request still fails).
- **What a worker run costs** (release build, 240 frames of a 1080p video,
  2026-11-27): 0.8 to 1.0 s to start, reach the card and make the model
  ready, whatever the number of frames; describing the 240 frames 1.5 s
  with SSCD and 0.8 s with pHash; reading them from the video 0.8 s. A
  match is 18 windows a backend (9 places, source and target), so
  starting the worker for each window costs about 18 s a backend on top
  of about a minute of real work.
- **Still to do in 6d**: the engine's call and `vsg video-verify` (the
  frame reader feeding the worker for each window of each place, the
  cross-check), then the frame audit. Open there: start the worker once
  per window (no new machinery, about 1 s lost each time), or keep one
  worker alive for a whole match (the worker and the engine then need a
  way to pass more than one request).

#### Piece 6d, second part: the matcher's CPU side, notes (2026-11-14)

- **How the reference is made without a video.** A case describes two
  made-up videos by rule: frame count, rate, each frame's time (a start,
  holes, whole milliseconds, frames whose time cannot be read) and which
  picture each frame shows (the picture of its time slot, moved by a
  shift, with breaks). A frame's descriptor is a small formula on the
  picture's number (whole-number hashing turned into 24-bit values, which
  a 32-bit float holds exactly), plus the same kind of noise scaled by a
  power of two. numpy and C++ therefore hold the same bits, and the Python
  matcher runs its own `cosine_slide` on them. Only `open_clip` and the
  backend's `score` are stood in for; the clock is too (0.25 s a reading),
  so the times in the log agree.
- **numpy's arithmetic in `cosine_slide` is in 32-bit floats**: a row's
  squares and a pair's products are added by numpy's pairwise sum
  (`np::sum` of floats), the mean of a shift's pair scores is the 32-bit
  sum divided in 64 bits and cut back to 32. Adding left to right, or in
  64 bits, was caught by the tests each time.
- **103 rules broken on purpose, one at a time**; 102 make a test fail.
  The one that does not: the mean of the places' scores added left to
  right instead of numpy's way. The scores are 32-bit values, so their
  sum in 64 bits is exact in any order. Seven gaps the first pass showed
  were closed with 17 more cases (a vote of exactly 7 and of exactly 9 in
  10; still pictures, where shifts tie; a pair score of exactly 0.5; a
  late start with rates a hair apart; a one-frame video whose time cannot
  be read).
- **The result is a struct** (`FrameMatch`) with the Python dictionary's
  fields; the unit runner writes it out under the dictionary's names for
  the comparison. The grids' `MatchDetails` (piece 6b) is filled from it
  by the engine.

#### Piece 6d, first part: the frame reader, notes (2026-11-14)

- **zimg 3.0.6 was chosen** (maintainer: "yes, download it"), the newest
  release; the Python app's VapourSynth loads the system's 3.0.5. Built
  from source with the flags of its own `Makefile.am`, 3.0.6 gave the same
  852 real frames as 3.0.5 before it went into `libs/`.
- **The output format is asked of ffms2 exactly as the plugin asks**
  (`FFMS_SetOutputFormatV2` with every planar format in this machine's
  byte order, then with the one ffms2 picked). After that ffms2 reports
  the stream's colour markings, not each frame's, and turns MJPEG's
  "full-range" pixel formats into the plain ones with the range marked
  full. A first test program that skipped this call still matched the six
  real files; the made videos (MJPEG, packed RGB, grey with alpha) need it.
- **zimg wants every row to start on a 64-byte boundary** when its
  512-bit code runs. The planes are copied into such buffers on the way in
  and out, as VapourSynth's own frames are laid out.
- **zimg's bicubic, given no parameters, is b=0, c=0.5** (Catmull-Rom):
  forcing those two numbers changed nothing, forcing 1/3 and 1/3 changed
  65 videos.
- **The index is the frame table's** (`read_frame_index`): one function
  now opens a video for both, so a job indexes a video once.
- **71 rules broken on purpose, one at a time**; 61 make a test fail. The
  other 10 change no frame, and why: a palette format is refused by the
  next check anyway; no decoder hands out a big-endian format; asking
  ffms2 a second time for the one format matters only if a video's format
  changed midway; there is no planar format with two components; the time
  formula with the division done first gives the same number (every time
  base's numerator is a multiple of 1000); ffms2 itself refuses the frame
  one past the end; where the chroma sits means nothing without
  subsampling; Catmull-Rom is zimg's default; converting 8-bit RGB to
  itself is a copy; a conversion kept from an earlier frame is never the
  wrong one because a video's markings do not change within whole
  pictures or within fields. Four gaps the first pass showed were closed
  with eleven more videos (RGB and grey marked limited; matrices that
  convert only with a transfer or primaries named).
- **Not tried, for want of a way to make them**: float pictures (our
  ffmpeg cannot write one), a video whose size or format changes midway
  (ffms2 scales every later frame to the first one's size, with swscale;
  here the same calls are made, untested).
- **Still to do in 6d**: the matcher's CPU side, the descriptors in the
  GPU worker (frames go to it as these RGB planes), the command, the frame
  audit; BestSource against ffms2 on VC-1, M2TS and TS (no such file was
  found, and the visual check (`visual_verify.py`) are set aside: see
  "Set aside for later".

#### Piece 6c: time-based sync and the operations, notes

- **In parts**, because it is about 4,400 lines of Python: (1) moving a
  track by a delay or by frames, time-based sync, saving with a frame
  grid, lines past the video's end: done; (2) the style operations
  (`operations/style_ops.py`: style patch, font replacement, size
  multiplier, rescale, style filter) and `style_engine.py`; (3) the edit
  plan (`edit_plan.py`); (4) what is left of `sync_dispatcher.py` and
  `track_processor.py` once the job's own parts are taken out (those come
  with the job), the stepping operation, the JSON form of a track,
  checkpoint selection, the timestamp diagnostics.
- **The last row of an interlaced picture with an odd height is black
  here.** Converted as two fields of half the height, such a picture has
  one row that neither field writes. VapourSynth hands on whatever its
  memory held there, so the Python app's row changes from run to run; a
  frame read here is the same every time. (Only 4:4:4, 4:2:2 or grey
  pictures can have an odd height.)
- **A frame's time comes from the index, without decoding the frame.** The
  Python code fetches the frame to read its `_AbsoluteTime`; the number is
  the same (it is the plugin's own formula on the index's values).
- **The matcher is handed its two videos and its descriptors**; in the
  Python app it opens the videos (VapourSynth) and loads a backend (torch)
  itself. Here `match_frames` takes a function that opens both clips, and
  a backend made of three functions (make ready, describe these frames,
  clean up); the engine fills them with the frame reader and the GPU
  worker, a test with made-up ones. The order of what happens, and of the
  log, is the Python app's.
- **A backend is asked for descriptors, not for scores.** The Python
  backends return a place's scores; all but SSIM do so by calling
  `cosine_slide` on descriptors, and that call is the matcher's here. SSIM
  (not ported) scores pairs of pictures directly and would need its own
  path.
- **The matcher's warnings carry message numbers** (740 to 746); in the
  Python app every line is plain text. The text is the same.
- **The fallbacks "no VapourSynth" and "no torch" do not exist here**:
  neither is needed to run the matcher. A GPU worker that cannot start
  shows as the backend failing to load.
- **A rate of 0 is "the video cannot be opened"**; the Python code would
  divide by zero (ffms2 gives no such rate).
- **The frame matcher's settings offer two backends**, `sscd_mixup` (the
  default here) and `phash`: the two ported. The Python app's default is
  `isc`, and it has `sscd_large`, `dhash` and `ssim` as well (not ported:
  see "Order of work").
- **The GPU worker of a backend's pass is the app's own worker kept
  running**, where the Python app starts a Python subprocess that does the
  whole match (frames, backend and matcher). Here the app reads the frames
  and runs the matcher; the worker only describes batches of pictures, and
  exits after the pass, which frees the card as the subprocess's exit does.
- **A subtitle's picture is made when it is asked for.** The Python
  parsers hand on every subtitle of a track as a whole frame of RGBA (8 MB
  each at 1920x1080; numpy only fills the pages it writes). Here a
  subtitle keeps the colour-numbered bitmaps it is made of and
  `ImageSubtitle::image()` lays them on the frame; the bytes are the same.
- **The black-on-white VobSub pictures are not ported** (`VobSubParser`'s
  own `_decode_rle_image`): the app only ever asks for the disc's own
  colours (`RawVobSubParser`). Nor are the PGS objects' separate pictures
  kept for debugging (`pgs_raw_images`): a subtitle's parts are those.
- **A sync mode is a function here**, not a plugin looked up by name: the
  step that runs a job picks one. The Python registry has two entries.
- **An operation's parameters and details** are a dictionary in the
  Python app; here a list of named values (nothing, a truth value, a whole
  number, a number, a text), in the order they were given. Enough for
  what part 1 records; to grow with the operations that need more.
- **With a frame grid, the rounding asked for only applies to comment
  lines.** Every other line goes through the frame-keeping rounding (down;
  up only where down would put it on another frame). That is the Python
  writers' behaviour, kept.
- **A time that is not a finite number cannot be written with a grid**
  (message 803). The Python writer stops with a ValueError there; either
  way no file is written.
- **Broken on purpose, 54 rules**: 52 failed tests as they were (6 after
  rewording so that they compile). Two showed gaps and got cases: a line
  of no length exactly at the video's end, and a line ending exactly at
  the video's end (which is not past it).
- **Part 2, the style operations.** The fractions of the rescale
  geometry are exact, as Python's `Fraction` is (whole numbers of 128
  bits, far more than a video size needs), and become floats once, at the
  end. The override tags are read by a scanner written out from the
  Python code's regular expressions, with Python's meaning of a digit
  (of any script) and of a number (`float()`).
- **Part 2 broken on purpose, 96 rules**: 89 failed tests as they were
  (3 after rewording so that they compile). Six showed gaps and got
  cases: a script whose glyphs change shape though nothing moves is not
  "already at the target"; a `\clip` of three parts ending in a drawing
  is no vector clip; a third number of `\pos` is left alone; the spaces
  around a tag's arguments are trimmed; a shown line whose effect starts
  like a karaoke template's is scaled all the same; a field name written
  with a dash. One is no rule: counting the parentheses inside a `\t()`
  cannot change what comes out, because what follows an early closing
  parenthesis is scaled the same way outside the block as inside it.
- **Part 3: stepping, the JSON form, the diagnostics.** The JSON text is
  written by a small writer of our own that lays it out as Python's
  `json.dump(indent=2, ensure_ascii=False)` does (floats as Python prints
  them, the same escapes), so the documents are the Python app's byte for
  byte. One thing cannot match: a number the Python app happens to hold
  as a whole number in a decimal field (a font size patched to 60) is
  "60" there and "60.0" here. The OCR records join the document with the
  OCR piece.
- **Part 3 broken on purpose, 53 rules**: 44 failed tests as they were
  (3 after rewording so that they compile). Four showed gaps and got
  cases: a line that lasts longest under one delay in two separate
  stretches; a line of a track that was made and not read (its place in
  the file is written as null); a time of four parts; and the order the
  delay changes are added up in, which in floating point is not the last
  delay minus the first ((0.2 - 0.0) + (0.9 - 0.2) is 0.8999999999999999).
  Five are no rules: the code around them already gives the same answer
  (a time before the first entry meets no later entry either; a line of
  no length has no boundary inside it; an entry at a line's start is
  passed over, and its end is always a boundary; Python's `int()` takes
  the spaces around a number anyway).
- **The diagnostics read the file as every subtitle file is read** (the
  encoding found by `detect.h`); the Python code has its own short list
  of codecs to try, which gives the same text for a UTF-8 file.
- **Not ported, because nothing in the Python app uses them** (set aside
  for later by the maintainer): `edit_plan.py` (874 lines: a saved list of edits
  to a track, with its JSON form; exported by the package, called by
  neither the pipeline nor the GUI), `checkpoint_selection.py` (97 lines,
  no caller), `SubtitleData.from_json` and the `from_dict` methods (the
  JSON form is only ever written). The `StyleEngine` class of
  `style_engine.py` is used, by the GUI's style editor, and comes with it.
- **What is left of `track_processor.py` and `sync_dispatcher.py`** is the
  job's own step: which operations run for a track and in what order
  (style filter, stepping, sync, the clamp and the duration check, font
  replacement, style patch, rescale, size multiplier, JSON, the file), with
  the job's settings and the log lines around them. Every operation it
  calls is ported; the step itself is written with the job (piece 7),
  from those two files.
- **Seen on the command's own test**: a 1280x720 script that does not say
  ScaledBorderAndShadow, moved to 1920x1080, keeps its outline of 2 and
  gets LayoutRes 1280x720. Its borders are in the video's pixels, and
  the LayoutRes keeps them (and `\blur`) the same size against the text.
  That is the Python app's rule (and Aegisub's), not an accident.

#### Piece 6b: frame timing, notes

- **ffms2 is its own library, not part of FFmpeg**: it is written on top
  of FFmpeg's libraries and keeps an index of a video (every frame's
  position and time). It goes into `libs/`, built against our FFmpeg.
- **6b needs ffms2 alone, not VapourSynth.** The Python app reaches ffms2
  through VapourSynth (`core.ffms2.Source(source, cachefile, timecodes)`),
  but for the frame table it only has the plugin build the index and write
  the timecodes file; no frame is decoded. The plugin's steps are plain
  calls of ffms2's own C interface (`FFMS_CreateIndexer`,
  `FFMS_DoIndexing2` with `FFMS_IEH_CLEAR_TRACK`,
  `FFMS_GetFirstIndexedTrackOfType`, `FFMS_WriteTimecodes`). VapourSynth
  comes with 6d, where frames are read and resized.
- **Tried on real files.** A small program calling that interface, built
  from the commit the installed plugin was built from (`adf56fb`,
  2025-12-23, "5.0-24") against our FFmpeg fork (9.0.2), wrote the same
  timecodes file, byte for byte, as the Python app's plugin (the system's
  FFmpeg 7.1) on six small files: two H.264 at 24000/1001 (1,546 and 4,795
  frames) and four interlaced MPEG-2 at 30000/1001 (300, 300, 300 and 428
  frames). Two files without video are refused by both. Not tried yet:
  MP4 and M2TS, HEVC, VC-1, a soft-telecined DVD, whole episodes. Probe:
  `~/Desktop/Makemkv/Tests/native_port/frame_table/`.
- **The Python app's frame times are text with two decimals**: ffms2
  writes each time as `%.02f` milliseconds and the app reads that file.
  Whole milliseconds in MKV; in a container with finer times they are
  rounded to 1/100 ms.
- **Upstream**: the last numbered release is 5.0 (2024-05-28). The
  installed plugin is master 24 commits after it; master today
  (`3af2ef2`, 2026-04-27, calls itself 5.1.2, no release) is 8 commits
  further, with changes in indexing, the track and the decoder's packet
  search.

- **ffms2 against BestSource, measured (2026-11-14).** BestSource is the
  newer library by ffms2's first author, who calls ffms2 obsolete; ffms2
  has another maintainer and commits from April 2026. Three programs built
  against our FFmpeg fork: ffms2 at the installed plugin's commit
  (`adf56fb`), ffms2 at master (`3af2ef2`), BestSource R23 (2026-10-28,
  which asks for FFmpeg 9.0). Five whole files: a 1080p H.264 WEB episode
  (34,526 frames), an H.264 Blu-ray episode (34,069), an interlaced MPEG-2
  DVD episode (43,347), a 480p H.264 encode that declares 2997/100
  (35,083), a 10-bit HEVC file (42,624). The truth is every frame decoded
  in order by the `ffmpeg` program, each picture hashed.

  | | ffms2 (both commits) | BestSource R23 |
  |---|---|---|
  | every frame in order | the truth's picture, all five files | the same |
  | 1,080 frames a file asked for out of order (600 anywhere, 80 places walked backwards for 6 frames) | none wrong | none wrong |
  | every frame's time | the same in both commits | the same as ffms2's |
  | first open of a file | 0.08 to 0.65 s | 4.2 to 81 s (one whole decode: WEB 24 s, Blu-ray 50 s, DVD 4 s, 480p 6 s, HEVC 81 s) |
  | one frame out of order | WEB 37 ms, Blu-ray 79 ms, DVD 1 ms, 480p 17 ms, HEVC 190 ms | 28 ms, 63 ms, 2 ms, 12 ms, 117 ms |

  The two ffms2 commits gave the same result in every measurement. Not
  tried: VC-1, M2TS and TS (where ffms2's own manual says a seek can be
  off by a few frames), MP4, a file with holes in its timestamps. The
  programs and scripts are in
  `~/Desktop/Makemkv/Tests/native_port/source_filters/` (`run_file.sh
  <name> <video>` runs one file through all three).

- **The library chosen: ffms2, today's master** (maintainer, 2026-11-14:
  "for now use ffms2, we can swap it out later"; not the older commit the
  installed plugin was built from). The app reaches it only through
  `src/media/frame_index`, so swapping it touches one file. BestSource is
  to be looked at again in 6d, where frames are fetched by jumping: on
  VC-1, M2TS and TS files, which were not at hand.
- **ffms2 turns FFmpeg's log off for the whole program** when it starts
  (`av_log_set_level(AV_LOG_QUIET)`). The app's own FFmpeg messages must
  keep coming, so the level is put back right after.
- **What the matcher found is a struct here** (`MatchDetails`), with the
  fields the grids read. The Python code takes a dictionary and checks
  each value's type as it goes; the native matcher will only ever fill
  the struct, so those checks have nothing to check.
- **Where the pieces went**: reading the index and the video's properties
  in `src/media` (the only module that includes FFmpeg and ffms2, and the
  one that runs tools); the grids, the shift and the rounding in
  `src/subtitles`, which builds a `FrameTable` from media's index. The
  functions of `frame_grids.py` that keep one table per video for a job
  and gather its notes come with the job; `sync_utils.py` comes with 6c.
- **Broken on purpose, 169 rules.** Frame grids, rounding, the exact sum
  and the index's name (82): 79 failed tests as they were, 3 showed gaps
  (next note). Video properties, the index on real files and the two
  commands (87): 74 failed tests as they were; 7 showed gaps in the cases
  and got them (no average rate given, a variable rate's fraction cut and
  not rounded, MPEG-1 at a DVD size, a rate over 0, rates 0.1 % apart,
  a ratio of 1.05, a time base that is not thousandths); 3 fail since the
  index reader was cut back to the Python app's own flow (next note but
  one). Three are no rules, because the edge cannot be reached: an average
  of exactly 24 is never more than 1 % from a stream rate near 23.976; an
  original rate of 0 is never kept; two confidences of the same rank are
  the same word.
- **Found by breaks that were not caught**, then given cases: a time
  exactly where the next frame would be past the last one (no frame is
  there); paired times that step by more than a millisecond between two
  neighbours while drifting less than half a frame in all (no creep); a
  sum exactly half way between two floats but for a part far below.
- **Found by the tests' own first run**: the sum of nothing but negative
  zeros is +0.0 in Python (`math.fsum`), and was -0.0.
- **A check of mine that was no difference.** The first version asked
  ffms2 whether an index file belongs to the video before using it, and
  called that a difference from the Python app. Taking the check out
  changed nothing any test could see: ffms2 itself refuses another
  video's index when the video is opened, and the Python app's "remove
  the index and try once more" then builds it again. The check is gone;
  the flow is the Python app's.

#### Piece 6a: subtitle files, notes

- **The encodings are the Encoding Standard's**, not Python's and not the
  system's (see "Fixed here"). The decoders are written from the
  standard's text and checked against a browser's decoder, which follows
  the same standard: Chrome 156, asked through `tests/reference/
  gen_encoding.js`.
- **Where the browser leaves the standard's text, the text is followed.**
  Four places, each read in the standard itself and quoted in
  `tests/test_encoding.py`: four Big5 byte pairs that stand for a letter
  with a combining mark (the browser gives two other characters); in
  EUC-JP, a failed three-byte sequence makes the browser read the next
  two-byte character from the wrong table; in ISO-2022-JP, the browser
  drops the second byte of a broken escape sequence, and reads an escape
  cut short by the end of the text in the wrong mode. None of them can
  happen in a well-formed file; they decide only what broken bytes turn
  into.
- **The browser's decoder must be a new one for every text.** One that is
  used again carries state over from the text before (the EUC-JP table
  flag, an ISO-2022-JP escape): the first reference had 60 wrong digests
  from that.
- **Python's regular expressions are written out** as the scans they
  amount to, with Python's meaning of a digit (of any script) and of
  whitespace, and its folding of letters when case is ignored (the dotted
  capital I and the dotless small one count as "i").
- **Broken on purpose, 24 rules**: 22 caught. Two are no rules: turning
  "\r\n" and "\r" into "\n" before an ASS file's lines are split changes
  nothing (the split breaks at all three already), and cutting an event
  line only as often as there are fields before the text gives the same
  as cutting it at every comma (the text's pieces are joined again).
- **Found by a break that was not caught**, then given cases: an SRT time
  without hours is no time (a WebVTT one is).
- **The encoding code broken on purpose, 62 rules** (40 in the decoders
  and the names, 19 in the detection, 3 in what the engine says): 60
  failed tests as they were. Two did not, and got cases: a replacement
  character that is already in a UTF-8 text was not told apart from one
  the reader put in when both are in one file; and no reference text had
  two ISO-2022-JP escape sequences in a row (the second is an error),
  now seven texts with the browser's answers. With those, all 62 fail.

#### Piece 5f: VideoDiff, and the one rule that had to be fixed

`vsg videodiff <file> <other file>` reads every frame of both videos (or a
sample, `analysis.videodiff_sample_fps`) through ffmpeg as 32 x 32 grey
pictures, reduces each to a 64-bit fingerprint, matches frames whose
fingerprints differ in few bits, and takes the delay most matched pairs
agree on. The step for a job (the delay chain with the video's container
delay) comes with the analysis step.

- **numpy's random numbers are ported.** The delay is found by trying the
  time difference of one matched pair picked at random, 2,000 times
  (`default_rng(seed=42).integers(0, n)`). To give the Python app's answer
  the native code draws the same numbers: numpy's SeedSequence, the PCG64
  generator, and numpy's way of turning a draw into a number below n
  (`src/base/nprandom`). 12,960 numbers of 162 sequences are the same.
- **Which of several equally near frames is matched was not a rule in the
  Python app**: it depends on numpy's sort, which differs between CPUs
  (see "Differences on purpose"). The native code takes the earliest, and
  the reference is the Python app with numpy's sort made stable. Measured
  against the Python app as it is, on the machine the reference was made
  on:
  - made-up videos: another answer in 8 of 83 analyses, every one with
    still pictures or heavy differences. In one (still stretches of 60
    and 190 frames, true delay 208.5 ms) the fixed rule gives 208.542 ms with 340
    of 395 pairs agreeing, HIGH; numpy's order gives 198.115 ms with 168
    agreeing, LOW.
  - real files (`Tests/native_port/videodiff/compare_real.py`, Princess
    Resurrection episode 1): the native result equals the Python app with
    the stable sort to the last bit on all four runs, with the same log
    lines. The Python app as it is has fewer pairs agreeing every time
    and, reading every frame, another delay:

    | Run | Native, and Python with a stable sort | Python as it is |
    |---|---|---|
    | US DVD against the encode, every frame | 56 ms, 13,179 of 32,695 pairs agree | 34 ms, 11,405 of 32,553 |
    | US DVD against the Japanese DVD, 6 frames a second | -2000 ms, 1,517 of 7,027 | -2000 ms, 1,149 of 6,980 |
    | Blu-ray against the US DVD, 2 frames a second | 500 ms, 1,216 of 2,152 | 500 ms, 999 of 2,134 |
    | The encode against the US DVD, 4 frames a second, looser settings | 0 ms, 3,512 of 5,548 | 0 ms, 2,700 of 5,529 |

  - Every one of these real runs has LOW confidence, and their delays do
    not agree with the audio correlation's (Blu-ray against US DVD: +662
    ms by audio). On these sources VideoDiff is not a measurement to act
    on, in the Python app or here.
- **The frame rate quirk** is item 19 under "Python behaviour kept as it
  is": the first comparison differed because the native code read the US
  DVD at its 29.97 where the Python app silently takes 23.976.

#### Piece 5d: how the GPU correlation is split, and what was measured

The worker (`vsg-gpu correlate`) does only what needs the GPU: for each window
start it is given, the delay and the confidence of each method asked for. The
window schedule, the silence check, rounding a delay to whole milliseconds and
what counts as a match stay in the app (`src/analysis`), where they are tested
without a GPU. One worker runs per pair of sources and does every enabled
method on each window (the window is sent to the card once).

- **The audio is handed over in shared memory** (`src/base/shared_block.h`),
  not in `.npy` files as the Python app did. The block is anonymous: it has no
  name in any folder, exists only while one run is going, and the system gives
  the memory back when the last user lets go of it (the app at the end of the
  run, the worker at its exit, either one's death included). Nothing can be
  left behind or pile up while the app stays open. The worker opens it
  read-only by the app's handle (`/proc/<pid>/fd/<n>`); it also takes an
  ordinary file, which is how the tests and the comparisons feed it.
- **The command** is `vsg correlate <file> <other file>` (`--ref-track`,
  `--tgt-track`: which audio stream of each, counted from 0). Choosing the
  track by language, the container delays and the Python step's
  "[DECODE DEBUG]" lines belong to the analysis step and come with it. The
  engine decodes and filters each track, copies it into its shared block and
  frees the decoded copy, so one track is in memory twice only for the
  moment of the copy.
- **Whole runs compared on real files** (`Tests/native_port/gpu_correlate/
  compare_run.py`): `vsg correlate` (release build, the worker on torch
  2.14.1) against the Python app's own path (its `decode_audio` with the
  same ffmpeg, `_apply_filtering`, `run_correlation_job` on the GPU with
  torch 2.12.1, `calculate_delay`), on six pairs of Princess Resurrection
  episode 1 with different settings: the defaults; SCC with the peak fit;
  both methods at once with Mode (Clustered); no filter with Average; the
  low-pass filter with 5 s windows every 1.5 s over 5 to 95 percent and
  First Stable; SCC with Mode (Early Cluster) and a -45 dB threshold; each
  of the other four methods alone; all six at once. 12,369 windows in
  eleven runs: every window's place, delay and confidence the same bits, the
  same delay chosen, and every native log line one of Python's in the same
  order. A 24 minute episode takes 11 s in the release build, 4.7 s of it
  the silence check and the correlation.
- **With piece 5e** the command also logs the summary of each pass,
  diagnoses the first method's results (one delay, drift, or steps) and
  checks how steady the delays are. For the diagnosis it reads the first
  file's video frame rate (FFmpeg's library) and the second file's audio
  codec (`mkvmerge -J`; "unknown" when mkvmerge names none, as for a WAV
  file). A stepped track is reported, not corrected: what the Python step
  does next (`_handle_stepping`, the stepping correction) is a later piece.
  `compare_run.py` now compares these too, on twelve runs: the kind, the
  stability record, and the log in both directions.
- **The memory cap** is torch's own setting (`PYTORCH_ALLOC_CONF`,
  `per_process_memory_fraction`), set by the worker from the request's
  `memory_share` before torch first touches the card; a value already in the
  environment wins. Checked on both torch versions: a share of 0.0005 fails
  with torch's out-of-memory error ("8.18 MiB allowed"), 0.75 runs. It is a
  share and not a size because reading the card's size needs the ROCm
  headers, which the torch package does not carry. The setting for it
  is `gpu.memory_share` (default 0.75, which is 12 GiB of this machine's
  16).
- **The torch question is answered for all six methods: 2.12.1 and 2.14.1
  give the same bits.** The worker was built against both
  (`Tests/native_port/gpu_correlate/build_worker.sh`) and compared with the
  Python app on torch 2.12.1: made-up signals (`compare_seeded.py`: 800
  windows of 4,096 and 48,000 samples with every method; 800 more of 1,000
  and 30,000 samples, the two feature methods on the 400 long enough for
  them and refused, as Python raises, on 160 requests for the short ones)
  and 1,408 windows of real audio with every method (`compare_real.py`: six
  minutes each of Princess Resurrection episode 1, Blu-ray against the US
  DVD in Japanese and in English, Japanese against the English dub, and an
  encode's two tracks unfiltered), with the peak fit on and off. No delay
  and no confidence differs, with either version. This covers the Fourier
  transforms, torch's STFT, its Hann window and the mel filter bank made on
  the CPU.
- **torchaudio is written out.** The two feature methods use torchaudio's
  `Spectrogram` and `MelSpectrogram`, which are Python (torchaudio 2.11.0).
  The worker does their steps with the same torch calls: `torch.hann_window`
  made on the CPU and moved to the card; `torch.stft`'s own centring (the
  signal mirrored by half a slice at both ends, done in Python there) and
  the transform; `melscale_fbanks` with the "htk" scale (two `linspace`s,
  `10 ** (mel / 2595)`, the triangles). One step is plain Python arithmetic
  there, `2595 * math.log10(1 + f / 700)` for the top of the mel scale:
  the worker takes the correctly rounded `cr::log10` (CORE-MATH's log10 is
  linked into the worker for it), which equals the system's value on this
  machine for every usual sample rate from 8 to 192 kHz.
- **A window shorter than 1,025 samples** cannot be mirrored by half a
  slice: the two feature methods raise in Python, and the worker fails with
  torch's message. With the settings' shortest window (2 s) it cannot
  happen in the app.
- **`** 0.5` in the SCC confidence**: Python's is the system's `pow()`, the
  worker uses `sqrt` (always exact). No confidence compared differs because
  of it.
- A result that is not a number (the phase method's confidence when a sample
  is not a number) is sent as `null`, since JSON has no such value.
- The reference is tied to the card: the values come from the card's own
  transform library, so on another card the suite's GPU tests may differ
  without the port being wrong. The file records the card and the torch that
  made it.

The stepping correction (`python/vsg_core/correction/stepping/`, about 4,700
lines) builds on 5e and on the audio step; it is not in this list yet.

## Why

- The Python environment is 18 GB and painful to keep working (pinned
  PySide6, PyAV built from source, VapourSynth bindings tied to the system
  core). Updates stopped happening because of it.
- One build folder with debug and release builds, as in Disc-Remuxer
  (`~/Desktop/Programs/Disc-Remuxer`), is easier to run and to test.
- The GUI and a command line should both drive one engine directly, so any
  piece (OCR one track, analyse one pair, cut one audio file) can be run and
  tested alone.

The size does not shrink much: 14 GB of the 18 GB is torch's ROCm build, and
the C++ torch package carries the same GPU libraries.

## Decisions

| Topic | Decision |
|---|---|
| Language | C++ for the engine and the GUI |
| GUI | Qt 6 Widgets, the host's Qt |
| GPU | torch C++ (libtorch) on ROCm. No llama.cpp, no ONNX for now |
| Python at run time | None. Python stays only as the reference to test against |
| Scope | Port everything; no feature is dropped |
| Python app | Frozen until the rewrite is complete; moved into its own folder in this repo and kept as the reference |
| Libraries | Source in `libs/`, built by the build script, pinned. Check the newest version of each when it is added |
| torch | Not built by us. PyTorch's prebuilt C++ package (the libtorch ROCm zip), version **2.14.1+rocm7.2** (decided 2026-11-13), unpacked once into `/opt/libtorch/<version>/` so worktrees do not re-download 6 GB, found by the build script, built against. The Python app runs 2.12.1, whose zip is unusable: see "torch package" |
| mkvmerge / mkvextract / mkvpropedit | The globally installed MKVToolNix-Mod, run as programs |
| Settings | A TOML file written by the program, as in Disc-Remuxer: every setting with its help, new settings added at their default, dead ones removed (both logged), written as a new file then swapped in, previous file kept as `.bak`. One-time import of `settings.json` with a report of what did not carry over |
| OpenCV | Built in `libs/` (core and image-processing modules only). In since 2026-12-01: OpenCV 5.1.0, the whole release in the repo (maintainer: the whole release rather than a trimmed copy, and the newest rather than the 5.0.0 the Python app happens to have installed), of which `mk/opencv.mk` builds those two modules and what they need |
| Frame source | ffms2 (its master of 2026-04-27, in `libs/`), called through its own C interface, not through VapourSynth. BestSource was measured beside it on five whole files: the same pictures and times, a first open of 4 to 81 s against under a second (maintainer, 2026-11-14: ffms2 for now, it can be swapped later) |
| VapourSynth | Not needed by the app (found 2026-11-14, piece 6d): its two uses, `ffms2.Source` and `resize.Bicubic`, are ffms2's own interface and zimg, and those give the Python app's frames byte for byte. (Before: "kept, newer version, plugins built in". The Tests harness's `vivtc` and `bwdif` are not the app's.) |
| Text encodings | The Encoding Standard (WHATWG): its published tables in `libs/encoding`, its decoders written out in `src/base/encoding`. Finding a subtitle file's encoding: byte order mark, UTF-16's zero bytes, UTF-8, else uchardet (in `libs/`), the order Subtitle Edit uses (maintainer, 2026-11-14: a real standard, not what Python happened to give; no word lists) |
| Spell check | enchant, the host's (maintainer, 2026-11-28; it was "enchant with hunspell under it, both in `libs/`" on 2026-11-14). enchant is kept for what it was chosen for: it uses whatever spell checkers and dictionaries the machine has, in any language. The Python app loads the system's `libenchant-2` through pyenchant, so linking that same library gives the same answers; building it ourselves would mean building GLib as well |
| Repo layout | Python app in `python/`; native tree at the root: `src/`, `libs/`, `mk/`, `build.sh` |
| Program names | `vsg` (command line), `vsg-gui` |
| Build system | As Disc-Remuxer: `build.sh`, a top `Makefile`, `mk/*.mk`, each library built by its own build system (adds `meson` and `ninja` to the tools needed) |
| C++ version | C++23 for our code; confirm torch's headers compile under it in the skeleton step, else only `gpu` drops to C++20 |
| torch location | `/opt/libtorch/<version>/`, created once with sudo and owned by the user |
| Libraries, order | Two batches. With the skeleton: settings reader, JSON, zlib, the FFmpeg fork, the torch hook-up. Later, as the first module needing each starts: OpenCV, VapourSynth and plugins, libass and its font libraries, hunspell, PCRE2, ffms2 |
| FFmpeg source | The fork as in Disc-Remuxer's `libs/ffmpeg`, built with libass and the subtitle filter |
| Tests | pytest drives `vsg --json` and compares with the Python app; a direct bridge only if the command line proves too coarse |
| Platform | Linux only |
| GPU workers | One worker per task (one subtitle track's OCR, one job's correlation): started when needed, loads its model once, exits when the task ends. Not kept alive across a batch |
| Commits | The move of the Python app is the first commit on the branch; the skeleton follows |

## Layout

```
src/gui/        Qt front end            -+ both use only the engine's
src/cli/        command line            -+ calls and events
src/engine/     jobs, queue, orchestrator, steps, events, workers
src/audit/      final audit and reports
src/ocr/        image-subtitle parsers, OCR pipeline, fix-ups
src/subtitles/  subtitle data, read/write, operations, sync modes
src/analysis/   correlation, delay selection, stepping, drift
src/stepping/   stepping correction: where a stepped source is cut,
                its edit list, the edits in samples
src/audio/      edit plan, FLAC finisher, passthrough cuts
src/mux/        mkvmerge options, extraction, chapters, attachments
src/jobs/       which files make a job, the queue's order (later: the
                selection rules, the layouts)
src/media/      probing, frame tables, running external tools
src/gpu/        the only module that includes torch
src/base/       log, errors, settings, exact time and frame types
libs/           every library, built from source
```

### Rules (enforced by the build and a layers test)

1. **Dependencies point down only.**
2. **A module cannot see the job.** Modules below `engine` do not get the
   engine's headers: plain inputs in, a result out. This is what lets the
   command line call each one alone.
3. **A step cannot see the libraries.** Steps get no FFmpeg, torch or other
   library header. A step only decides which module calls to make for each
   source and track, and in what order.
4. **torch only in `gpu`, Qt only in `gui`.**
5. **Front ends use only the engine's interface**: typed calls and typed
   events. The command line renders events as text, or as JSON records with
   `--json`.
6. **Every step is also a command** (`vsg analyze`, `vsg ocr`, `vsg audio-cut`,
   `vsg mux`, `vsg audit`, ...).
7. **Distinct types** for milliseconds, nanoseconds, frames, samples and exact
   fractions, so they cannot be mixed by accident.

### Three levels, one job each

| Level | Its only job |
|---|---|
| Main orchestrator | The order of the steps; stopping on a fatal failure |
| Step | For its stage: which module calls, for which source and track, in what order |
| Module | The work itself, knowing nothing about jobs or steps |

Test for where code belongs: could the command line run it without a job? If
yes, it is module code.

### What changes from the Python design

| Python today | Native |
|---|---|
| Log is plain text; "fatal"/"warning" are prefixes in the string | Typed events: log line (level, number, source), progress, step start/finish, job result, audit issue |
| One shared context of about 55 fields, readable and writable by every step | A fixed job description in, one typed result per step |
| Orchestrator repeats the same try/fail block per step | A table of steps, each marked fatal or not, run by one loop |
| Steps hold the logic (analysis 1,182 lines, audio processing 1,006) | Thin steps; logic in modules |
| GUI imports about 23 core modules directly | GUI and command line see only the engine |
| Helpers started six different ways, only one is ever stopped explicitly | One worker mechanism (below) |

### Workers

GPU work and anything that may crash runs in a child process: the app's own
binary started with a command. Typed messages both ways; cancel asks, waits,
then kills; a worker dies when the app dies (parent-death signal); a crash is
reported with its exit code or signal and the worker's last lines; the process
ending frees GPU memory and ends the ROCm idle spin.

A worker lives for one task and then exits (decided 2026-11-13). Reloading per
task is cheap: the C++ test read the OCR weights in 0.2 s against about 0.3 s
of work per subtitle. Steps in a job run one after another, so two models are
never in GPU memory together. Revisit only if a model proves slow to load.

### Error log

One log funnel as in Disc-Remuxer: levels, numbered messages, library lines
tagged with their source, a per-job log and a debug log. Added here: an
app-wide log file that survives between jobs, a crash handler that writes a
backtrace, errors returned as values so none is swallowed.

### Checks

clang-format (formatting), clang-tidy (lint), warnings as errors
(`-Wall -Wextra -Wconversion -Werror`), address and undefined-behaviour
sanitizers in the debug build.

## Dependency map

### Already C or C++: use the real library

| Python package | Used for | Native |
|---|---|---|
| PySide6 | GUI (QtCore, QtGui, QtWidgets only) | Qt 6, host's |
| torch | correlation, VAD, frame matching, OCR | torch C++, shared folder |
| VapourSynth | `ffms2.Source`, `resize.Bicubic`; the Tests harness also uses `vivtc` (VFM, VDecimate), `bwdif`, `std.*` | ffms2 and zimg in `libs/`, called directly (`src/media/frames`); no VapourSynth |
| PyAV | subtitle editor preview | the FFmpeg fork's libraries |
| opencv-python | colour convert, threshold, median blur, contours, drawing, one resize. On the path in use (the Paddle native engine) only the debug pictures: boxes, labels, a PNG | OpenCV 5.1.0 in `libs/`. The Python app does not pin a version (5.0.0 where it is deployed); 5.0 and 5.1 draw the same boxes and different label text (5.1 moved text drawing onto HarfBuzz), as did 4.x and 5.0 |
| lxml | chapter XML | a small XML library |
| pyenchant | OCR spell check | the host's enchant (`libenchant-2`), the library pyenchant loads (decided 2026-11-28) |
| fontTools, `fc-query` | font names, glyph widths, font info | FreeType, fontconfig |
| regex, and `re` in 24 files | OCR fix-up rules, parsing | PCRE2 (10.49, in `libs/`). The rules' patterns are the user's files, written for Python: `src/ocr/pyregex` reads them by Python's rules and hands PCRE2 the same meaning |

### Python-only: ported, with Python as the reference

| Package | What is used | Notes |
|---|---|---|
| numpy | arrays; median, percentile, histogram, polyfit, corrcoef and other basics | small helpers |
| scipy | `butter`, `firwin`, `lfilter`, `correlate`, `resample_poly`, WAV read/write | `resample_poly` feeds the VAD and source separation: match carefully |
| scikit-learn | DBSCAN in two files, one-dimensional | small |
| Pillow | open, convert, resize | the resize feeds the OCR model: must match exactly |
| imagehash, scikit-image | four image hashes, SSIM | |
| torchaudio | two spectrogram transforms | on top of torch |
| pydantic | settings validation | part of the settings loader |

### Models

| Model | Today | Native |
|---|---|---|
| Correlation methods | our own torch code | direct port. GCC-PHAT core proven byte-identical |
| SSCD (mixup, large) | TorchScript file | loads as is. Mixup proven byte-identical |
| Silero VAD | TorchScript file | loads as is (load proven, audio not yet run) |
| ISC | model code from `timm` | export once to a file, or written by us |
| PaddleOCR-VL 1.5 | model code from `transformers` | written by us on torch C++. Proven identical on 736 VobSub subtitles (see status) |
| htdemucs, other separation models | model code from `audio-separator` | written by us, htdemucs first |

### Easy to miss

- **libass**: the subtitle editor preview draws through FFmpeg's `subtitles`
  filter, and the final audit's check of rescaled subtitles against black
  bars runs `ffmpeg` with the `ass` filter (`subtitle_bars.py`). libass
  needs FreeType, HarfBuzz, FriBidi, fontconfig. All five are in `libs/`
  and in our `ffmpeg` since 2026-12-01.
- **Programs besides the main four**: `mkvpropedit`, `mediainfo` (looked up),
  `fc-query`, `videodiff`, `xdg-open`.
- **Exact fractions**: seven files use Python's `Fraction` for frame maths.
- **Downloads**: Silero model, romaji dictionary, model weights over HTTPS.
  Running `curl` is lighter than linking a download and a TLS library.
- **Text encodings, zip, gzip**: free in Python, need a library or our code.
  (Text encodings: done, the Encoding Standard's tables and uchardet.)
- **Spell-check dictionaries** are the system's (`/usr/share/hunspell`
  and the like), found by enchant; they stay so (2026-11-28).
- **The Tests harness** imports `vsg_core` about 90 times. It needs a bridge
  to the new engine (Disc-Remuxer's tests use cffi) before the Python goes.
- **Seeded random numbers** in `analysis/videodiff.py`: the same picks need
  numpy's generator reproduced.

### Mismatches in today's dependency list

`webrtcvad` is declared but never imported. `scikit-image` and `torchaudio`
are imported but not declared. The `ffms2` Python package is declared, but
ffms2 is only reached through VapourSynth.

## Matching the Python app

The Python app is the reference. Each ported piece is run against it on real
files and the outputs compared:

- **Whole-number values** (frames, samples, milliseconds, cut points,
  mkvmerge option files): must be identical.
- **Same library underneath** (torch): byte-identical is the target and has
  held so far.
- **Numbers that feed a decision** (correlation peak, cluster of a delay):
  the decision must be identical; a last-decimal difference in an
  intermediate value is reported, not hidden.
- **Numbers that feed a model** (image resize into OCR, resampling into the
  VAD): exact, not close.

No tolerance is added to make a comparison pass. A mismatch is reported.

## Proven so far

| What | Result | Where |
|---|---|---|
| C++ linked against torch 2.12.1+rocm7.2 libraries, no Python in the process, on the RX 7900 GRE | works | `~/Desktop/Makemkv/Tests/Scratch/libtorch_probe/` |
| GCC-PHAT core (rfft, conj, band mask, PHAT, irfft) | output file byte-identical to Python | same |
| SSCD mixup descriptors | byte-identical to Python | same |
| Silero VAD file | loads in C++ | same |
| The official C++ zip (`libtorch-shared-with-deps-2.12.1+rocm7.2.zip`, sha256 `d8118791fbfbac516091c51101216068add80dfe4973122ee8a0f378b72b8ff1`) | **not usable here**: see "torch package" below | |
| The same GCC-PHAT check built against `/opt/libtorch/2.12.1+rocm7.2/` (the wheel's libraries) | output file byte-identical to Python's | `~/Desktop/Makemkv/Tests/Scratch/libtorch_probe/` |

## torch package: the wheel, not the libtorch zip

Found 2026-11-13 when `vsg-gpu` was first linked against the unpacked zip.

**What fails.** `libtorch_cpu.so` in the official
`libtorch-shared-with-deps-2.12.1+rocm7.2.zip` is refused by the loader:
"ELF load command address/offset not page-aligned". One of its load segments
is empty (file size 0, memory size 0) and its file offset `0x14d47b08` does
not match its address `0x1539c000` modulo the page size. The loader checks
every load segment, empty or not. The unpacked file's CRC matches the zip's
own record, so the file is as PyTorch shipped it.

**Why it is like that.** The zip's library and the wheel's library are the
same compiled file (same build ID `b95a9036...`, same `.dynstr`, same RPATH);
only the packaging differs.

1. Both copies were first modified by patchelf, which appended three load
   segments (each run that grows the string table adds one and leaves the
   older copy behind as dead bytes).
2. For the libtorch zip, PyTorch's `.ci/manywheel/build_libtorch.sh` then
   runs `strip --strip-debug` and `objcopy --add-gnu-debuglink` on
   `libtorch_cpu.so`. The zip's copy has the `.gnu_debuglink` section that
   step adds; the wheel's does not. The wheel script (`build_common.sh`) only
   strips when `BUILD_DEBUG_INFO` is 1, and `build_rocm.sh` sets it to 0 with
   the comment "TODO: libtorch_cpu.so is broken when building with Debug
   info": PyTorch knows the step breaks this library and switched it off for
   the ROCm wheel. The zip script strips unconditionally and never looks at
   that setting, so the ROCm zip still gets the broken file.
3. strip rewrites the file and drops the dead bytes. The middle appended
   segment then holds no section at all. The binutils in PyTorch's build
   image keeps that emptied segment in the program header table and gives it
   whatever file offset it had reached, which is not page-congruent with the
   segment's address.

**Reproduced.** Running those same three commands on the wheel's good copy
with this machine's binutils 2.44 gives a file of exactly the zip's size
(446,243,584 bytes) that differs from the zip's in 18,022 bytes, none of
them loaded: the program header count and table (2.44 drops the emptied
segment: 12 headers against the zip's 13), the 4-byte debug-link CRC, and
one byte in each of about 18,000 entries of the unloaded symbol table. So
the loaded contents of the two packages are identical, and the defect is
that one leftover program header.

**A repair exists.** `objcopy <zip's libtorch_cpu.so> <out>` with binutils
2.44 rewrites the table without the emptied segment, and the result loads.

**For 2.12.1 the way round it was the wheel**
(`torch-2.12.1+rocm7.2-cp313-cp313-manylinux_2_28_x86_64.whl`, sha256
`2f427b68ca07991c7a323326eaeb12cf9843f657363c8e1a33ebf4c6008c99f6` as
published in PyTorch's index): the same library, undamaged. `vsg-gpu` was
built and tested against its `include`, `lib` and `share` folders (still at
`/opt/libtorch/2.12.1+rocm7.2/` on this machine) before the version moved;
see the decision below.

**Only 2.12.1 has it; the newer zips are fine** (downloaded and checked
2026-11-13):

| libtorch ROCm zip | `libtorch_cpu.so` | Loader | zip sha256 |
|---|---|---|---|
| 2.12.1 | 13 program headers, one empty misaligned load segment | refuses | `d8118791fbfbac516091c51101216068add80dfe4973122ee8a0f378b72b8ff1` |
| 2.13.0 | 12 program headers, none empty, none misaligned | accepts | `a7b5fb5f6c089934e79f29b40db2ee10794e57180bb90d5fe2108d30679103f4` |
| 2.14.0 | 12 program headers, none empty, none misaligned | accepts | `c36bdbf101dd7f5a84a5381c16efeb991add7a46a74b8c66af75e5788ae35724` |
| 2.14.1 | 12 program headers, none empty, none misaligned | accepts | `cde5cde36fd08548d143096c07385a3a5961de46d795aaeeb9a9d9d56a78a944` |

All three newer copies still carry the strip step's marker, so the step still
runs; their build no longer leaves the emptied segment behind. The 2.14.1 zip
was unpacked whole: none of its 52 libraries has a misaligned segment, the
GCC-PHAT test program builds against it and runs on the GPU, and its output
is byte-identical to Python 2.12.1's.

**Decision (2026-11-13): torch 2.14.1 from the official C++ zip.** The
maintainer chose to move off 2.12.1 now rather than hold the version until the
port matches. `mk/torch.mk` pins the 2.14.1 zip; `vsg-gpu` builds against it
and the tests pass (37 debug, 38 release).

**What that costs: the port no longer runs the Python app's torch.** The same
C++ OCR model, on the same 40 subtitles, against the Python 2.12.1 reference:

| torch under the C++ model | Result against Python on 2.12.1 |
|---|---|
| 2.12.1 (wheel's libraries), same tuning choices | every stage byte-identical, 40 of 40 token-identical |
| 2.14.1 (C++ zip) | resize, pixel values and vision embedding byte-identical; from the vision encoder on the numbers differ (about 1% at the projector, 0.2% at the first logits); 39 of 40 token-identical, all 40 texts identical, one box coordinate off by 1 of 1000 |

**What changed between the versions: one function, torch's fused attention.**
Each operation the model uses was run alone on the same real input under
both versions (`~/Desktop/Makemkv/Tests/native_port/torch_package/op_probe.cpp`):

| Operation (float16 and float32) | 2.12.1 against 2.14.1 |
|---|---|
| layer norm, linear, GELU, softmax, matmul | byte-identical |
| attention written out from matmul, softmax, matmul | byte-identical |
| `scaled_dot_product_attention` (the fused function) | differs in the last bit (float16: 75 of 2,036,736 values in one call) |

The fused function runs on AMD's attention kernel library, which torch
bundles: AOTriton 0.11.2 in 2.12.1, 0.13.0 in 2.14.1. The vision encoder
calls it 27 times in a row, so the last-bit differences grow to the 1% seen
at the projector.

Proof that nothing else is involved: with the model's attention computed from
the basic operations instead (`PADDLE_ATTENTION_BY_HAND` in `paddle_vl.cpp`),
torch 2.12.1 and 2.14.1 give byte-identical projector output, byte-identical
logits and the same tokens on 40 of 40 subtitles. That form costs speed
(0.38 s per subtitle against 0.34 s) and is an option for the OCR module if
results that do not depend on the torch version are wanted.

**Why a box moves by 1 and the text does not.** The model runs in 16-bit
floats, where a score near 16 can only change in steps of 0.0156. Where the
box differed (subtitle 4, the token for one edge), the model scored
`LOC_615` and `LOC_616` exactly the same, 16.4688: a dead tie that any
last-bit change upstream decides. Neighbouring position tokens are often
that close: of the 927 token choices in the 40 subtitles, 52 had the first
and second choice within 0.05. Text tokens are not close (the median gap is
6.2), so the text stays put. This is the same effect as the kernel
auto-tuning finding in the PaddleOCR-VL section.

So a difference between the port and the Python app can now come from the
torch version. To compare exactly again, either the Python reference in the
Tests venv (not the app) runs torch 2.14.1 too, or attention is computed from
basic operations on both sides. Neither is done or decided.

**Not checked:** which binutils version PyTorch's build image had for 2.12.1;
the 2.12.0 and older zips; what changed inside AOTriton between 0.11.2 and
0.13.0; correlation beyond the GCC-PHAT core (which was byte-identical on
2.14.1, and uses no attention). The zip defect is not reported upstream.

## Open items

(Gone through on 2026-12-05: 1 is done but for the question of item 7,
which is parked; 2 and 3 are parked with the other models and
backends; 4 fell away, VapourSynth is not used; 5 belongs to the visual
check, which is parked; 6 and 8 are done; 7 and 9 are decided for
now and parked.)

1. PaddleOCR-VL in C++: in the worker and matched for the native engine at
   every frame size (6f, first part). Left: the 2x engine, and whether the
   app runs the model with the fused attention kernel and kernel tuning
   (item 7).
2. Source separation: htdemucs is done; the other model families one at a
   time, later (see "Set aside for later"). The MDX models are ONNX files.
3. ISC: export to a file or write the model.
4. VapourSynth: confirm its current build can leave out the Python parts.
5. Pillow's 8-bit resize: confirm it is whole-number maths (expected) so the
   port can be exact.
6. Spell check: decided 2026-11-28, the host's enchant (see Decisions).
   On this machine every language the app asks for resolves to hunspell.
7. How the OCR model is run (maintainer to decide; measured in 6f, first
   part). Today: attention from plain matrix products and kernel tuning
   off, which gives the same answer on every torch build and is what the
   tests compare, at 0.45 s a DVD subtitle and 1.29 s a 1080p one. The
   Python app's way (fused kernel, tuning on, a tuning file kept
   somewhere fixed) is 0.33 s and 0.74 s, with the same words on the 60
   real subtitles tried and 2 of 77 boxes off by a pixel or two.
8. `CLAUDE.md` needs a C++ section (style, checks, layer rules), with the
   Python rules scoped to `python/`. Part of the skeleton step.
9. Float precision in the correlation, to test once the native correlation
   matches the Python app and can be run on real files (raised by the
   maintainer on 2026-11-14; not to be changed before then):
   - The correlation runs in 32-bit floats (about 7 digits), as the Python
     app's does; the averaging of the delays afterwards is in 64-bit floats.
     Neither is exact: each step rounds, and the far digits depend on the
     order of the steps (which is also why another torch version can change
     them). What comes out as a whole number, the peak's position in samples,
     only moves when two peaks are practically tied.
   - To measure on real files: the same runs in 64-bit floats on the GPU. How
     many windows give a different delay, how much the confidence moves, how
     much slower it is. If no delay changes, 64-bit buys nothing; if some do,
     decide on a setting with those numbers.
   - To measure alongside: torch 2.12.1 against 2.14.1 on the same files (the
     plan for piece 5d), with the same three numbers. **Measured for GCC-PHAT
     and SCC (2026-11-14): no difference at all** on 2,256 made-up and 1,408
     real windows; **and for the other four methods (2026-11-14): no
     difference either** (see "Piece 5d").
   - **The 64-bit comparison, measured 2026-11-14** (below).
   - The parts that must be exact stay whole numbers (samples, nanoseconds,
     frames) or exact fractions (frame rates), whatever this shows.

   **What 64-bit floats change (measured 2026-11-14).** The worker has a
   switch for measurements (`"float64": true` in a request; the app never
   asks for it) that runs every step in 64-bit floats. It was first checked
   against the Python app's own methods given 64-bit windows (its torch
   steps then run in 64 bits too): of 60,508 values, 32-bit and 64-bit runs
   together, 2 differ, both the SCC confidence of one window in the 64-bit
   run, in the last digit. That is Python's `** 0.5`, which is one digit off
   the true square root there (checked: with `math.sqrt` Python gives the
   worker's value). Then 32 against 64 bits on three pairs of Princess
   Resurrection episode 1, whole episodes, 2,161 windows per method
   (`Tests/native_port/gpu_correlate/compare_precision.py`: Blu-ray against
   US DVD, Japanese; Blu-ray Japanese against its English dub; US DVD
   against an encode, unfiltered):

   | Method | Windows whose delay differs | Largest change of a delay | Largest change of the confidence (of 100) | Time for 720 windows, 32 → 64 bit |
   |---|---|---|---|---|
   | GCC-PHAT | 0 of 2,161 | none | 0.0009 | 1.0 s → 1.4 s |
   | GCC-SCOT | 0 | none | 0.0009 | 0.6 s → 1.1 s |
   | Whitened | 0 | none | 0.0009 | 0.7 s → 1.2 s |
   | SCC | 0 | none | 0.00003 | 0.4 s → 0.8 s |
   | SCC with the peak fit | all (the far digits) | 0.0000017 ms | 0.00003 | 0.7 s → 1.1 s |
   | Onset Detection | 0 | none | 1.4 | 0.6 s → 0.9 s |
   | Spectrogram Correlation | 1 | 3,790 ms | 2.2 | 0.6 s → 1.2 s |

   - No window's confidence crosses the 10 percent threshold either way, in
     any method.
   - The five methods that correlate the sound itself or its onsets find
     the same peak in every window: the delay is the same whole number of
     samples (of 512-sample slices for onset), so the delay chosen from
     them is the same number, not a close one. 64-bit floats change
     nothing there.
   - With the peak fit, SCC's delay moves in its far digits: at most
     0.0000017 ms, which is a twelve-thousandth of one sample.
   - The confidence of the two feature methods moves most (they divide
     the peak by the middle value of what is around it, which is small
     and noisy), and Spectrogram Correlation changed its mind about one
     window by 3.8 s: a window where two peaks were tied. That is the
     method of item 16 under "Python behaviour kept as it is".
   - 64-bit takes 1.4 to 1.9 times as long per method.
   - **Reading:** for the delay, which is what the app uses, 32-bit and
     64-bit give the same answer on these files; 64-bit would cost time
     and buy a more exact confidence figure only. Neither is exact, 64-bit
     has more digits.
   - **Decided (maintainer, 2026-11-14): the correlation stays on 32-bit
     floats for now; to be looked into more later.** The switch stays in
     the worker for measuring, and `compare_precision.py` repeats the
     measurement on other files.

## Order of work

Steps 1 to 5 are done (5 but for the separation models set aside). The
order from 6 on was agreed with the maintainer on 2026-11-14: his jobs are
video-verified subtitle sync with OCR, so those come before a whole job is
put together, and the first whole job the native app runs is then one of
his own. Each piece uses only pieces already checked.

1. Move the Python app and docs into `python/` (one commit). Done.
2. Build skeleton: `build.sh`, `libs/` with the first libraries, `base`
   (log, errors, settings, exact types), the engine's events, an empty GUI
   and command line, the layers test, the test bridge. Done.
3. `media` and `mux`: probing, tool runner, mkvmerge options. Done.
4. `audio`: edit plan, FLAC finisher, passthrough cuts. Done.
5. `analysis` with the `gpu` correlation kernels. Done; of source
   separation, HTDemucs.
6. Subtitles, in this order:

   | | Piece | Python (about, lines) | Libraries it brings |
   |---|---|---|---|
   | 6a | Subtitle data, the ASS and SRT parsers and writers | `subtitles/data.py`, `parsers/`, `writers/` (2,800) | none |
   | 6b | Frame timing: the real frame table, exact rounding, video properties | `frame_utils/frame_table.py`, `frame_clock.py`, `surgical_rounding.py`, `video_properties.py`, `frame_grids.py` (2,100) | ffms2 |
   | 6c | Time-based sync, the operations (style, rescale, duration checks), the edit plan, the track processor | `sync_mode_plugins/time_based.py`, `sync_dispatcher.py`, `operations/`, `edit_plan.py`, `track_processor.py`, `style_engine.py` (5,800) | none |
   | 6d | Video-verified sync: frame reading, pHash, SSCD mixup in the GPU worker, the sliding matcher, the frame audit | `sync_mode_plugins/video_verified/`, `frame_utils/frame_hashing.py`, `frame_audit.py`, `visual_verify.py` (5,900) | zimg. Not OpenCV, not VapourSynth: ffms2 and zimg give the Python app's pixels byte for byte |
   | 6e | Image subtitles: the VobSub and PGS parsers and their timing | `ocr/parsers/`, `operations/vobsub_timing.py`, `pgs_timing.py`, `bitmap_audit.py` (3,800) | none |
   | 6f | OCR: PaddleOCR-VL 1.5 in the GPU worker, clean-up, dictionaries, the ASS output (done 2026-12-01, in seven parts) | the rest of `ocr/` (10,500) | the host's enchant; PCRE2, expat and OpenCV in `libs/` |

   The other video-verified backends (SSCD large, ISC) come after 6d's
   two (SSCD mixup and pHash are the ones in use).
   (7, 8 and 9 below are done, 2026-12-05; 9 without the reports, which
   the maintainer left out.)
7. The job: chapters, the steps (analysis, extract, audio processing,
   subtitles, attachments, chapters, mux), the orchestrator, `vsg merge`
   on a job description; then the final audit's checks, which are how a
   merged file is verified. libass and its font libraries are in `libs/` and
   in FFmpeg since 2026-12-01 (the final audit's check of rescaled
   subtitles against black bars draws with it). See "Direction": no full
   job yet; pieces as commands, and the GUI brought forward.
8. Stepping correction.
9. GUI dialogs, with the reports shown in them.

Set aside until the rest works: see "Set aside for later".

## PaddleOCR-VL in C++: status

**Proven on 2026-11-13 for the `paddleocr-vl-native` engine on DVD-size
frames.** The model was written directly on torch's C++ API (about 650 lines,
one file) and compared with the app's own Python backend.

| Check | Result |
|---|---|
| Lupin / Fuma track 6, all 736 VobSub subtitles: generated token ids | 736 of 736 identical |
| Decoded text (with position tokens) | 736 of 736 identical |
| Stage by stage on the first subtitle: resized image, pixel values, vision embedding, vision encoder output, projector, first logits | every stage byte-identical |
| Speed | C++ 0.29 s per subtitle, Python 0.31 s |

What the C++ covers: image resize (torch's own bicubic antialias on 8-bit),
normalise, patches, the vision encoder, the projector, the language model with
its key/value cache, greedy decoding, decoding ids to text, and reading the
`.safetensors` file directly (bfloat16 to float16 on the CPU, as the app does).

What it does not cover yet:

- **The VobSub parser.** Frames came from the Python parser.
- **The tokenizer's encode side.** The fixed prompt ids were taken from Python;
  only id-to-text is done in C++. The tokenizer is BPE (`tokenizer.json`).
- **The 2x engine** (`paddleocr-vl-2x`: Pillow LANCZOS upscale first).
- **Other frame sizes.** All 736 frames were 720x480 (grid 34x52). PGS frames
  take the downscale branch of the resize and a different grid.

### Findings that affect the design

1. **The app turns on torch's GEMM auto-tuning, and it changes results.**
   `vlm_backends/__init__.py` sets `PYTORCH_TUNABLEOP_ENABLED=1`. Torch then
   times several matrix-multiply kernels per shape, keeps the fastest, and
   writes the choices to `tunableop_results0.csv` **in the current directory**.
   A different kernel can differ in the last bit. Without the same choices the
   C++ run matched Python on 108 of 120 subtitles; the other 12 had the same
   text and box positions off by 1 to 3 units (out of 1000). With the same
   setting and the same choices file it matched on all 736.
   - Two tuning sessions on the same day picked different kernels for some
     shapes, so the Python app's own output is not guaranteed identical between
     machines or after the file is re-tuned.
   - The native app has to decide this on purpose: tuning off, or tuning on
     with the choices file in a fixed place. The settings are read by torch's
     C++ library, so they work the same without Python
     (`PYTORCH_TUNABLEOP_ENABLED`, `PYTORCH_TUNABLEOP_TUNING`,
     `PYTORCH_TUNABLEOP_FILENAME`).
2. **Setup that lives in an import is easy to lose.** The setting above, the
   allocator setting (`PYTORCH_HIP_ALLOC_CONF`) and the GPU pin are set as a
   side effect of importing the OCR backends. In the native app these belong
   in one place in `gpu`, applied before torch is first used.
3. **The image resize is torch, not Pillow**, for this engine: transformers'
   image processor uses torchvision, which calls torch's bicubic antialias
   kernel on 8-bit data. The same call from C++ gave identical bytes. Pillow's
   resize is only needed for the 2x engine's upscale.
4. **The GPU memory cap from C++** needs the ROCm HIP headers
   (`/opt/rocm/include`, from the system `hip-dev` package) at build time, and
   the GPU must be used once before the cap is set. Everything else built
   against torch's own headers alone.

Files (outside the repo): `~/Desktop/Makemkv/Tests/native_port/paddle_vl/`
(`paddle_vl.cpp`, `ref_dump.py`, the tuning choices file) and results in
`~/Desktop/Makemkv/Tests/Scratch/paddle_cpp/`.

Run it again on a small set with:

```
cd ~/Desktop/Makemkv/Tests/native_port/paddle_vl
python ref_dump.py <repo> <models dir> <idx file> <out dir> 40
PYTORCH_TUNABLEOP_ENABLED=1 PYTORCH_TUNABLEOP_TUNING=0 \
  PYTORCH_TUNABLEOP_FILENAME=$PWD/tunableop_results.csv \
  ../../Scratch/paddle_cpp/paddle_vl <model.safetensors> <out dir> <cpp out dir> 40
```
