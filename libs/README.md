# libs: our libraries

These are **our copies** of the libraries the native app is built on. Each is
pinned to one release and built by `./build.sh` (rules in `mk/`); nothing here
is taken from the host. Where a library needs different behaviour it is edited
directly, not kept as a patch series. The first commit of each library is the
unmodified upstream release, so `git log -- libs/<name>` shows every change we
made.

Three things the app uses are **not** here, on purpose:

- **Qt 6**: the host's (the GUI only).
- **enchant** (`libenchant-2` and its development files): the host's. It is
  the spell checker the Python app uses, and what it is for is finding the
  checkers and dictionaries the machine has (hunspell, aspell and others, in
  any language installed); the Python app loads this same system library.
  Built against with `pkg-config enchant-2` (maintainer, 2026-11-28).
- **torch**: a pinned prebuilt package in a shared folder outside the repo,
  built against, never compiled by us (see `mk/torch.mk`).

MKVToolNix (`mkvmerge`, `mkvextract`, `mkvpropedit`) is run as installed
programs: the maintainer's MKVToolNix-Mod, installed system-wide.

## What is changed today

| Library | Changed from upstream | What our changes are |
|---|---|---|
| `ffmpeg/` | **yes**: it is the maintainer's fork, taken whole | the fork's changes (strict decoding errors for TrueHD / DTS-HD, and the rest of its commits); none of ours on top |
| `zlib/`, `tomlc17/`, `json/`, `core-math/`, `uchardet/`, `encoding/`, `ffms2/`, `zimg/`, `pcre2/`, `expat/`, `opencv/`, `libass/`, `freetype/`, `fribidi/`, `fontconfig/`, `soxr/`, `rubberband/`, `curl/`, `openssl/` | no | none |
| `harfbuzz/` | two files left out | the release's `CLAUDE.md` and `AGENTS.md` (its project's notes to AI coding tools) are not in the repository: a tool working here reads files of those names as instructions |
| `soxr/` | SoXR 0.1.3 (2018-02-24) | https://sourceforge.net/projects/soxr/files/soxr-0.1.3-Source.tar.xz | tarball sha256 `b111c15fdc8c029989330ff559184198c161100a59312f5dc19ddeb9b5a15889`, 94,384 bytes (= the SHA-1 `32ea46b1a8c0c15f835422892d02fce8286aec3c` and MD5 SourceForge shows for the file, and the hash Homebrew's formula records) |
| `rubberband/` | Rubberband 4.0.0 (2024-10-25) | https://breakfastquay.com/files/releases/rubberband-4.0.0.tar.bz2 | tarball sha256 `af050313ee63bc18b35b2e064e5dce05b276aaf6d1aa2b8a82ced1fe2f8028e9`, 236,705 bytes (= the hash Homebrew's formula records; none is published beside the file). Checked file by file against the tag `v4.0.0` on github.com/breakfastquay/rubberband: 166 of its 167 files are the tag's byte for byte; the other is Mercurial's own (`.hg_archival.txt`) |

## The releases

| Folder | Release | Source | Check |
|---|---|---|---|
| `ffmpeg/` | the fork https://github.com/wingedonezero/FFmpeg at `cfc00ad114d` (`n9.0.2-9-gcfc00ad114d`: FFmpeg 9.0.2 + 9 commits) | copied from Disc-Remuxer's `libs/ffmpeg` (`git archive`), which is that commit without its `.gitignore` / `.gitattributes` | `VERSION` reads `n9.0.2-9-gcfc00ad114d`; the built `ffmpeg -version` prints the same |
| `zlib/` | zlib 1.4 (2026-11-05) | https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.xz | tarball sha256 `4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c` (= the hash published on https://zlib.net/) |
| `tomlc17/` | tomlc17 R261109 (2026-11-10; tag commit `aa4ca1bc5fe6382ac631a8d1428077a9a084a64d`) | `src/tomlc17.c`, `src/tomlc17.h`, `LICENSE` from https://github.com/cktan/tomlc17 at that tag | `tomlc17.c` sha256 `7476923b6c9b8f0858b82b63ed6107f57448882983390e70c31327f7d3e2a362`, `tomlc17.h` sha256 `29c0909092f4b23c7edce705167064f4a90548db5334b4aa2cd95d7ad801adb9` |
| `json/` | nlohmann/json 3.12.0 (2025-04-11), the single header | https://github.com/nlohmann/json/releases/download/v3.12.0/json.hpp | `json.hpp` sha256 `aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63` (= the hash in the release notes) |
| `core-math/` | CORE-MATH at commit `018fa97cbdacf59924b899a9dfa422d532cb2bb7` (2026-11-10; the project has no numbered releases) | https://gitlab.inria.fr/core-math/core-math: `src/binary64/<function>/<function>.c` for sin, cos, tan, exp, log, log10, atan, hypot, pow (log and log10 with their `dint.h`; pow with `pow.h`, `dint.h`, `qint.h`), and `LICENSE` | taken with git from that commit (git checks every file against the commit); sha256 of each file in the commit messages of `9d8dae92` and `b13c3d46` (pow); every function checked against the true value worked out to 400 bits on 14,606 values (`tests/test_exact_math.py`) |
| `uchardet/` | uchardet 0.0.8 (2022-12-08) | https://www.freedesktop.org/software/uchardet/releases/uchardet-0.0.8.tar.xz | tarball sha256 `e97a60cfc00a1c147a674b097bb1422abd9fa78a2d9ce3f3fdcc2e78a34ac5f0` (= the hash published beside it) |
| `ffms2/` | ffms2 at commit `3af2ef2ae47bc30b64597c9e419e5b19c4bda7d8` (2026-04-27; the source calls itself 5.1.2; the last numbered release is 5.0 of 2024-05-28, and the plugin the Python app runs is from 24 commits after that) | https://github.com/FFMS/ffms2/archive/3af2ef2ae47bc30b64597c9e419e5b19c4bda7d8.tar.gz | tarball sha256 `fb7ae3d336d1f49e2a7fade721833778fc312d31fb9f3c811eaf81cc4a170517`; built against our FFmpeg, it gives the same frame times as the Python app's plugin on every real file tried, and every frame it hands out is the picture a straight decode by `ffmpeg` gives (docs/plans/native-rewrite.md, "Piece 6b") |
| `zimg/` | zimg 3.0.6 (2025-08-15) | https://github.com/sekrit-twc/zimg/archive/refs/tags/release-3.0.6.tar.gz (the tag's source as GitHub packs it; the project publishes no other archive). Its `test/extra/googletest` is an empty folder: a submodule only its own tests use | tarball sha256 `be89390f13a5c9b2388ce0f44a5e89364a20c1c57ce46d382b1fcc3967057577` (computed here; upstream publishes none). Checked by what it does: built from this source it gives the same RGB frames as the system's zimg 3.0.5 under the Python app's VapourSynth on six real videos (852 frames) |
| `encoding/` | the Encoding Standard's index files (each dated 2024-09-18 in its own header) and `encodings.json`, as published on 2026-11-14. These are data, not code: which bytes are which character in each encoding, and the names each encoding goes by | https://encoding.spec.whatwg.org/ (`index-<name>.txt`, `encodings.json`) | `sha256sum * \| sha256sum` in the folder gives `3ca9d4e74ff475c733d86dee4274bfbf44d3658f7a210df048f079519a3bcc23`; each index file carries its own identifier and date in its header; the decoders built from them give the same text as Chrome's on every sweep of `tests/test_encoding.py` |
| `pcre2/` | PCRE2 10.49 (2026-09-28) | https://github.com/PCRE2Project/pcre2/releases/download/pcre2-10.49/pcre2-10.49.tar.bz2 | tarball sha256 `53c156e1ba416a20da8e65395daa132da0d80e76910424caca3fcdae7831d384` (= the hash GitHub lists for the release file) |
| `expat/` | expat 2.11.0 (2026-11-23) | https://github.com/libexpat/libexpat/releases/download/R_2_11_0/expat-2.11.0.tar.xz | tarball sha256 `61e7614b602201c28a189dafee78f5bceaee192bbde46a930752ff09cf5542fa` (= the hash GitHub lists for the release file) |
| `opencv/` | OpenCV 5.1.0 (2026-11-06; tag commit `e4f78fbcf1a773fbed69e14500e8b734963eb585`), the whole source release | https://github.com/opencv/opencv/archive/refs/tags/5.1.0.tar.gz | tarball sha256 `638c1dae7e37e45afea21aa217dc667ad7cf57acc66cdf652c074f1e0e5ad6d2` (83,196,865 bytes; GitHub publishes no hash for it). Checked file by file against the tag's tree as GitHub's API lists it: 7,311 of the 7,379 files are the tag's byte for byte, the other 68 are Windows scripts and patches the archive gives CR LF line ends; the archive leaves out 27 housekeeping files (`.github/`, `.gitattributes`, `.gitignore`) |
| `libass/` | libass 0.17.5 (2026-06-24) | https://github.com/libass/libass/releases/download/0.17.5/libass-0.17.5.tar.xz | tarball sha256 `2dca25c0e0c837ddf00b52011b3f82cac1e4ddd3ad018227806b0c2288864acc` (= the hash GitHub shows for the release file) |
| `freetype/` | FreeType 2.15.0 (2026-10-11) | https://download.savannah.gnu.org/releases/freetype/freetype-2.15.0.tar.xz | tarball sha256 `93cd47eb719c325107f2d3cf087d06299e944c3b48a40b55537302304dea1dd5` (no hash is published, only a signature). Checked file by file against the tag `VER-2-15-0` on gitlab.freedesktop.org: 764 files the tag's byte for byte, none differing; 122 only in the release (the built reference pages, `configure`, the `dlg` sources) |
| `fribidi/` | FriBidi 1.0.18 (2026-10-29) | https://github.com/fribidi/fribidi/releases/download/v1.0.18/fribidi-1.0.18.tar.xz | tarball sha256 `1de5e8073d035388b71d0b2d452b1da1f8caeea8a7702997b401fe1b6250727f` (= the hash GitHub shows for the release file) |
| `fontconfig/` | fontconfig 2.18.4 (2026-11-18) | https://gitlab.freedesktop.org/api/v4/projects/890/packages/generic/fontconfig/2.18.4/fontconfig-2.18.4.tar.xz | tarball sha256 `95013637eff5f81d4871dd16cd098c273264c16d0f9f0b27cc43b81b2794bee3` (= the `.sha256sum` published beside it) |
| `harfbuzz/` | HarfBuzz 15.2.0 (2026-11-19), without its `CLAUDE.md` and `AGENTS.md` | https://github.com/harfbuzz/harfbuzz/releases/download/15.2.0/harfbuzz-15.2.0.tar.xz | tarball sha256 `e2ec49090744383cdbe7df808c1cedaafba06a97be8dc4211fe546ba585f12cb` (= the hash GitHub shows for the release file) |
| `curl/` | curl 8.23.0 (2026-10-14) | https://curl.se/download/curl-8.23.0.tar.xz | tarball sha256 `8dadd7d2536a314f982ad05a651b713f426bf7d02cc2c76cffb9796f2218e6c5` (= the hash GitHub lists for the same file of the project's release there: two places agree) |
| `openssl/` | OpenSSL 3.5.10 (2026-12-01; the 3.5 line is the project's long-term one) | https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz | tarball sha256 `809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03` (= the hash GitHub lists for the release file) |

zlib, tomlc17 and json were the newest release of each on 2026-11-13; CORE-MATH's commit, uchardet's release, the standard's files, ffms2's commit and zimg's release were the newest on 2026-11-14; PCRE2's and expat's on 2026-11-28. curl's and OpenSSL's (the newest of its long-term line; the 4.x line is newer) on 2026-12-04, chosen by the maintainer for the app's downloads: libcurl built in rather than the system's `curl` program run, and OpenSSL under it rather than Mbed TLS ("probably the safer route, pretty much everything uses it").

## How each is built and used

| Library | Built by | Used by |
|---|---|---|
| `zlib/` | `mk/zlib.mk`: its `.c` files compiled directly into `libz.a` | FFmpeg (compressed Matroska tracks, PNG); `src/ocr` (the debug folder's PNG files); `src/base/zip` (a batch's log archive) |
| `ffmpeg/` | `mk/ffmpeg.mk`: its own configure + make, static, autodetection off, zlib ours | `src/media` links its libraries; the `ffmpeg` and `ffprobe` programs are shipped next to the app |
| `tomlc17/` | `mk/modules.mk`: one `.c` file into `libvsg-base.a` | `src/base/settings.cpp` reads the settings file with it |
| `json/` | header only | `src/cli` (the `--json` rendering), `src/engine` and `src/gpu` (worker messages) |
| `ffms2/` | `mk/ffms2.mk`: the `.cpp` files of its `src/core` compiled directly into `libvsg-media.a`, against our FFmpeg and zlib (not its VapourSynth and AviSynth plugins, nor its `ffmsindex` program) | `src/media/frame_index.cpp`: the index of a video's frames (where each is, when it is shown); later the frames themselves, for the video matcher |
| `zimg/` | `mk/zimg.mk`: the `.cpp` files of its `src/zimg` compiled directly into `libvsg-media.a`, file by file with the flags its own `Makefile.am` gives on a 64-bit PC (each file named after an instruction set compiled for that set; zimg picks among them when it runs). Not its ARM files, test program or examples | `src/media/frames.cpp`: a decoded picture into 8-bit RGB, with the settings VapourSynth's resize hands it, so the frames the video matcher compares are the Python app's |
| `uchardet/` | `mk/uchardet.mk`: its `.cpp` files (the ones its own CMakeLists lists, without the command line tool) compiled directly into `libvsg-subtitles.a` | `src/subtitles/detect.cpp` asks it what encoding a subtitle file is in, when the file has no byte order mark and is not UTF-8 |
| `pcre2/` | `mk/pcre2.mk`: as its NON-AUTOTOOLS-BUILD file says, the release's generic `config.h` and `pcre2.h` and its ready-made character tables copied into the build folder, the 8-bit library's sources compiled directly into `libvsg-ocr.a`; Unicode on, no JIT compiler | `src/ocr`: the fix-up rules written as regular expressions (the user's and Subtitle Edit's) |
| `expat/` | `mk/expat.mk`: its four library sources and the two that fetch random bytes on Linux compiled directly into `libvsg-base.a`, with a configuration header written by the rule (entities, DTDs and namespaces on, as every packaged expat has them) | `src/base/xml`: Subtitle Edit's word and replacement lists (`.xml`) for `src/ocr`, chapter files for `src/mux`; the parser Python's own XML reading is built on |
| `opencv/` | `mk/opencv.mk`: its own CMake build, static, the same optimised build in debug and release. Only the core and image-processing modules, the video module (for one routine, `findTransformECC`), the two they need (geometry, flann) and HarfBuzz from its own `3rdparty/` (its text drawing is written on it); every other option off by name, so nothing of the host is looked for and nothing is downloaded; zlib is ours; no code paths chosen by the CPU at run time. Needs `cmake` and `python3` on the host to build (the GUI and the tests need them already). About 100 s the first time | `src/ocr`: the OCR debug pictures (boxes, labels), from 6f part 6 on. `src/analysis/picture_lay`: how another release's picture lies on Source 1's (phase correlation on stills, ECC for the first guess), for the picture map |
| `freetype/` | `mk/fontlibs.mk`: its CMake build, static; our zlib; without PNG, bzip2, Brotli and HarfBuzz | libass and fontconfig |
| `fribidi/` | `mk/fontlibs.mk`: its meson build, static, the library alone | libass |
| `harfbuzz/` | `mk/fontlibs.mk`: its meson build, static, the shaping library alone (no drawing, subsetting or tool parts, none of the libraries it can sit on) | libass. OpenCV does not use it: it has a cut-down copy of its own in its `3rdparty/` for its labels, and the two are never in one program |
| `fontconfig/` | `mk/fontlibs.mk`: the `configure` script the release ships (its meson build wants a newer meson than Debian 13 has), static, XML through our expat; built to read the machine's own `/etc/fonts` and installed into a folder of the build only. Needs the tool `gperf` | libass: which fonts the machine has |
| `libass/` | `mk/fontlibs.mk`: its meson build, static, with fontconfig, its assembly through nasm, without libunibreak | FFmpeg, configured `--enable-libass`: the `ffmpeg` program's `ass` and `subtitles` filters (a subtitle track drawn onto a picture: the final audit's check of rescaled subtitles). And our own programs: `src/media/subtitle_draw.cpp` calls it to draw the style editor's preview. For them the five libraries are joined into one object whose inner names are private (`FONT_BUNDLE` in `mk/fontlibs.mk`: `ld -r --force-group-allocation`, then `objcopy` keeping `ass_*`), because OpenCV has FreeType and HarfBuzz of its own under the same names and Qt loads the machine's |
| `soxr/` | `mk/soxr.mk`: its CMake build, static, the library alone: without OpenMP, its libsamplerate-like interface, its tests and examples; installed into our FFmpeg's prefix | FFmpeg, configured `--enable-libsoxr`: its resampling library's SoX resampler (`-resampler soxr`), which the analysis decodes with when `analysis.use_soxr` is on. A 44.1 kHz tone brought to 48 kHz through it is, to the bit, what the machine's own FFmpeg with libsoxr 0.1.3 gives |
| `rubberband/` | `mk/rubberband.mk`: its meson build, static, the library alone on its built-in FFT and built-in resampler (no JNI, plugins, command-line program or tests); installed into our FFmpeg's prefix | FFmpeg, configured `--enable-librubberband`: the `rubberband` filter (time stretching), which the Python app runs for the drift corrections and for stepping's resampling. Nothing native uses it yet. The machine's librubberband (the Python app's FFmpeg links it) is the release before, 3.3.0, on FFTW and libsamplerate |
| `encoding/` | `mk/modules.mk`: `mk/gen_encoding_tables.cpp` (a small program built and run by the build) turns the files into `build/<mode>/gen/encoding_tables.inc`, compiled into `libvsg-base.a`. No table is in the repo as C++ | `src/base/encoding.cpp`: the standard's decoders (38 encodings, 228 names) |
| `core-math/` | `mk/modules.mk`: one `.c` file per function into `libvsg-base.a` (GNU C, `-frounding-math`, no `-march`) | `src/base/crmath.h`: correctly rounded sin, cos, tan, exp, log, log10, atan, hypot, pow, for values whose last digit matters (filter design first) |
| `openssl/` | `mk/openssl.mk`: its own Configure (perl) + make, out of tree, static, the two libraries alone. Off: everything that loads code or settings at run time (modules, engines, the configuration file), the legacy provider, QUIC, SSL 3, compression | our libcurl, and nothing else |
| `curl/` | `mk/curl.mk`: its CMake build, out of tree, static, the library alone; HTTP and HTTPS only, TLS through our OpenSSL; no compression, HTTP/2, name libraries or other protocols, nothing of the host looked for, no certificate list fixed at build time. `mk/modules.mk` then joins the net module's code, libcurl and OpenSSL into one object whose only open names are `vsg::net`'s (the window's Qt may load the machine's own OpenSSL or libcurl; ours cannot meet them) | `src/net/fetch`: the app's downloads (the JMdict dictionary for the romaji list; the models to come). The certificate list is the machine's, named when a fetch runs |

## Tools of the host the build needs

Beyond the compilers and make: `nasm` (FFmpeg, libass), `pkg-config`,
`cmake` (OpenCV, FreeType, curl, the GUI), `meson` and `ninja` (FriBidi, HarfBuzz,
libass), `gperf` (fontconfig), `perl` (OpenSSL's Configure), `python3` (OpenCV's build, and the tests).
`./build.sh` says which is missing. The second batch of libraries is in:
nothing is left on the list. VapourSynth was never needed: the two things
the Python app uses it for (a video's frames, and turning them into RGB)
are ffms2's own interface and zimg here.

## Adding or updating a library

1. Check the newest release upstream.
2. Put the unmodified release in `libs/<name>/` and commit it alone.
3. Record it in the tables above: release, source, checksum, and how the
   checksum was verified.
4. Add or adjust its rule in `mk/`.
5. Any change we make to it is a commit of its own, described in "What is
   changed today".
