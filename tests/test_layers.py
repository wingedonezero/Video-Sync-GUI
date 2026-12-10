"""The layer rules' guard (docs/plans/native-rewrite.md, "Rules").

The build gives each module only the include paths it may use, but a compiler
also finds headers installed on the host (a system FFmpeg, Qt), and nothing in
the build stops one of our modules including another's header. So the sources
themselves are checked: every #include of every file under src/.

  - a module includes our headers only from itself and from the modules it
    may depend on (dependencies point down only);
  - a module below the engine cannot see the engine: it knows nothing about
    jobs, steps or front ends;
  - torch only in src/gpu, Qt only in src/gui, FFmpeg only in src/media;
  - the front ends (cli, gui) use the engine, never the modules under it
    directly (base excepted: the engine's own headers are written with it).
"""

import re

import pytest

from helpers import ROOT

SRC = ROOT / "src"

# module -> the modules whose headers it may include (itself is always allowed)
MAY_INCLUDE = {
    "base": set(),
    "media": {"base"},
    "net": {"base"},
    "analysis": {"base", "media"},
    "audio": {"base", "media"},
    "mux": {"base", "media"},
    "jobs": {"base", "media"},
    "subtitles": {"base", "media"},
    "ocr": {"base", "media", "subtitles"},
    "stepping": {"base", "media", "analysis", "audio"},
    "audit": {"base", "media", "mux", "audio", "analysis", "subtitles"},
    "engine": {"base", "media", "net", "mux", "jobs", "audio", "analysis", "subtitles", "ocr", "audit", "stepping"},
    "cli": {"engine", "base"},
    "gui": {"engine", "base"},
    "gpu": {"base"},
}

# library -> (pattern over the include's path, the modules that may include it)
LIBRARIES = {
    "torch": (re.compile(r"^(torch|ATen|c10|caffe2)/"), {"gpu"}),
    "Qt": (re.compile(r"^(Q[A-Z]\w*$|Qt\w*/)"), {"gui"}),
    "FFmpeg": (re.compile(r"^(libav[a-z]*|libsw[a-z]*|libpostproc)/"), {"media"}),
    "ffms2": (re.compile(r"^ffms(compat)?\.h$"), {"media"}),
    "zimg": (re.compile(r"^zimg(\+\+)?\.h(pp)?$"), {"media"}),
    # subtitles drawn on a picture (the font libraries under it are named by no source of ours)
    "libass": (re.compile(r"^ass/"), {"media"}),
    "uchardet": (re.compile(r"^uchardet\.h$"), {"subtitles"}),
    "expat": (re.compile(r"^expat\.h$"), {"base"}),
    "enchant": (re.compile(r"^enchant(\+\+)?\.h$"), {"ocr"}),
    "PCRE2": (re.compile(r"^pcre2\.h$"), {"ocr"}),
    # the OCR debug pictures; how one release's picture lies on another's (analysis/picture_lay)
    "OpenCV": (re.compile(r"^opencv2/"), {"ocr", "analysis"}),
    "zlib": (re.compile(r"^zlib\.h$"), {"ocr", "base"}),
    # downloads; OpenSSL is under libcurl and is named by no source of ours
    "libcurl": (re.compile(r"^curl/"), {"net"}),
    "OpenSSL": (re.compile(r"^openssl/"), set()),
    # the Encoding Standard's tables, generated at build time from libs/encoding
    "encoding tables": (re.compile(r"^encoding_tables\.inc$"), {"base"}),
}

INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*([<"])([^>"]+)[>"]', re.M)


def sources() -> list:
    return sorted(p for p in SRC.rglob("*") if p.suffix in (".cpp", ".h"))


def includes(path) -> list[tuple[str, str]]:
    return INCLUDE.findall(path.read_text(errors="replace"))


def test_every_module_is_listed():
    found = {p.name for p in SRC.iterdir() if p.is_dir()}
    assert found == set(MAY_INCLUDE), "a module was added or removed: decide its place in MAY_INCLUDE"


def test_modules_include_only_what_is_below_them():
    wrong = []
    for path in sources():
        module = path.relative_to(SRC).parts[0]
        for _, target in includes(path):
            first = target.split("/")[0]
            if "/" in target and first in MAY_INCLUDE and first != module and first not in MAY_INCLUDE[module]:
                wrong.append(f"{path.relative_to(SRC)} includes {target}")
    assert not wrong, wrong


@pytest.mark.parametrize("library", sorted(LIBRARIES))
def test_library_headers_stay_in_their_module(library):
    pattern, allowed = LIBRARIES[library]
    wrong = []
    used_by = set()
    for path in sources():
        module = path.relative_to(SRC).parts[0]
        for _, target in includes(path):
            if pattern.search(target):
                used_by.add(module)
                if module not in allowed:
                    wrong.append(f"{path.relative_to(SRC)} includes {target}")
    assert not wrong, wrong
    # the guard sees them: the module that may include the library does
    assert used_by == allowed, f"{library}: expected includes in {allowed}, found in {used_by}"


def test_the_gpu_worker_uses_only_header_files_of_base():
    """vsg-gpu is built apart from the other programs and links none of their
    object code, so a base header it includes must not need a .cpp."""
    wrong = []
    for path in (SRC / "gpu").rglob("*"):
        if path.suffix not in (".cpp", ".h"):
            continue
        for _, target in includes(path):
            if target.startswith("base/") and (SRC / target).with_suffix(".cpp").exists():
                wrong.append(f"{path.relative_to(SRC)} includes {target}, which has a .cpp")
    assert not wrong, wrong
