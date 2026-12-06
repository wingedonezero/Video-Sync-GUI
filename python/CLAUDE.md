# CLAUDE.md for `python/`

This folder is the old PySide6 Python app. **It is frozen: no feature work,
no fixes.** The app is the native one at the repo's root (see the root
`CLAUDE.md`); this tree is kept so that native behaviour can be compared
with it, and because its code is the reference the port was matched against.

Work here only when the maintainer asks for it, when a piece is being
ported, or when native behaviour is being compared with the Python app's (a
reference script, a suspected difference, a "kept as it is" item). When a
Python rule looks wrong, it is not fixed here: see "Porting a piece of the
Python app" in the root `CLAUDE.md`.

Everything below describes this tree. Paths are relative to `python/`; its
documents are in `python/docs/`.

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
