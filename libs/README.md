# libs: our libraries

These are **our copies** of the libraries the native app is built on. Each is
pinned to one release and built by `./build.sh` (rules in `mk/`); nothing here
is taken from the host. Where a library needs different behaviour it is edited
directly, not kept as a patch series. The first commit of each library is the
unmodified upstream release, so `git log -- libs/<name>` shows every change we
made.

Two things the app uses are **not** here, on purpose:

- **Qt 6**: the host's (the GUI only).
- **torch**: a pinned prebuilt package in a shared folder outside the repo,
  built against, never compiled by us (see `mk/torch.mk`).

MKVToolNix (`mkvmerge`, `mkvextract`, `mkvpropedit`) is run as installed
programs: the maintainer's MKVToolNix-Mod, installed system-wide.

## What is changed today

| Library | Changed from upstream | What our changes are |
|---|---|---|
| `ffmpeg/` | **yes**: it is the maintainer's fork, taken whole | the fork's changes (strict decoding errors for TrueHD / DTS-HD, and the rest of its commits); none of ours on top |
| `zlib/`, `tomlc17/`, `json/`, `core-math/` | no | none |

## The releases

| Folder | Release | Source | Check |
|---|---|---|---|
| `ffmpeg/` | the fork https://github.com/wingedonezero/FFmpeg at `cfc00ad114d` (`n9.0.2-9-gcfc00ad114d`: FFmpeg 9.0.2 + 9 commits) | copied from Disc-Remuxer's `libs/ffmpeg` (`git archive`), which is that commit without its `.gitignore` / `.gitattributes` | `VERSION` reads `n9.0.2-9-gcfc00ad114d`; the built `ffmpeg -version` prints the same |
| `zlib/` | zlib 1.4 (2026-11-05) | https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.xz | tarball sha256 `4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c` (= the hash published on https://zlib.net/) |
| `tomlc17/` | tomlc17 R261109 (2026-11-10; tag commit `aa4ca1bc5fe6382ac631a8d1428077a9a084a64d`) | `src/tomlc17.c`, `src/tomlc17.h`, `LICENSE` from https://github.com/cktan/tomlc17 at that tag | `tomlc17.c` sha256 `7476923b6c9b8f0858b82b63ed6107f57448882983390e70c31327f7d3e2a362`, `tomlc17.h` sha256 `29c0909092f4b23c7edce705167064f4a90548db5334b4aa2cd95d7ad801adb9` |
| `json/` | nlohmann/json 3.12.0 (2025-04-11), the single header | https://github.com/nlohmann/json/releases/download/v3.12.0/json.hpp | `json.hpp` sha256 `aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63` (= the hash in the release notes) |
| `core-math/` | CORE-MATH at commit `018fa97cbdacf59924b899a9dfa422d532cb2bb7` (2026-11-10; the project has no numbered releases) | https://gitlab.inria.fr/core-math/core-math: `src/binary64/<function>/<function>.c` for sin, cos, tan, exp, log, log10, atan, hypot, pow (log and log10 with their `dint.h`; pow with `pow.h`, `dint.h`, `qint.h`), and `LICENSE` | taken with git from that commit (git checks every file against the commit); sha256 of each file in the commit messages of `9d8dae92` and `b13c3d46` (pow); every function checked against the true value worked out to 400 bits on 14,606 values (`tests/test_exact_math.py`) |

All four were the newest release of each on 2026-11-13; CORE-MATH's commit was its newest on 2026-11-14.

## How each is built and used

| Library | Built by | Used by |
|---|---|---|
| `zlib/` | `mk/zlib.mk`: its `.c` files compiled directly into `libz.a` | FFmpeg (compressed Matroska tracks, PNG); our own gzip / zip reading later |
| `ffmpeg/` | `mk/ffmpeg.mk`: its own configure + make, static, autodetection off, zlib ours | `src/media` links its libraries; the `ffmpeg` and `ffprobe` programs are shipped next to the app |
| `tomlc17/` | `mk/modules.mk`: one `.c` file into `libvsg-base.a` | `src/base/settings.cpp` reads the settings file with it |
| `json/` | header only | `src/cli` (the `--json` rendering), `src/engine` and `src/gpu` (worker messages) |
| `core-math/` | `mk/modules.mk`: one `.c` file per function into `libvsg-base.a` (GNU C, `-frounding-math`, no `-march`) | `src/base/crmath.h`: correctly rounded sin, cos, tan, exp, log, log10, atan, hypot, pow, for values whose last digit matters (filter design first) |

## Still to come (the second batch)

Added when the first module that needs each one is ported: OpenCV (core and
image-processing modules), VapourSynth with its plugins (ffms2, vivtc, bwdif),
ffms2, libass with FreeType / HarfBuzz / FriBidi (then FFmpeg is rebuilt with
libass and the subtitle filter), hunspell and its dictionaries, PCRE2. See
`docs/plans/native-rewrite.md`.

## Adding or updating a library

1. Check the newest release upstream.
2. Put the unmodified release in `libs/<name>/` and commit it alone.
3. Record it in the tables above: release, source, checksum, and how the
   checksum was verified.
4. Add or adjust its rule in `mk/`.
5. Any change we make to it is a commit of its own, described in "What is
   changed today".
