"""Reference for the fonts library (src/subtitles/font_library.h, and
read_font_details of font_file.h): the fonts folder kept as a folder for
each family, each file named after its font, a font's versions told apart.

    cd tests/reference && <python with fontTools> gen_font_library.py

This is not a port (the Python app has no such thing), so there is no
Python app to ask. Two things stand in for it:

  * What a font file says of itself (its names, version text, date, glyph
    count) is read here with the fontTools package, and the native reader
    must read the same.
  * The library's rules are written a second time here, in Python, from
    their description in font_library.h, and the native plan must be the
    same for every font below. tests/test_font_library.py also states the
    places of the telling cases outright.

Writes small font files (a few glyphs, no outlines) to
tests/data/font_library/in/, under names as untidy as a real fonts folder's,
and tests/data/font_library.json.
"""

import calendar
import datetime
import hashlib
import json
import re
import shutil
import struct
from pathlib import Path

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.t2CharStringPen import T2CharStringPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTCollection, TTFont

DATA = Path(__file__).resolve().parent.parent / "data"
ROOT = DATA / "font_library" / "in"
EPOCH_1904 = calendar.timegm((1904, 1, 1, 0, 0, 0))


def seconds(year: int, month: int, day: int, hour: int = 12) -> int:
    return calendar.timegm((year, month, day, hour, 0, 0)) - EPOCH_1904


def make(name: str, family: str, style: str = "Regular", *, ps: str | None = "", version: str | None = "Version 1.000", modified: int = seconds(2010, 1, 2),
         glyphs: int = 5, wide: tuple[str, str] | None = None, ttf: bool = True, records=None, mac: bool = True, windows: bool = True) -> TTFont:
    """A small font saved as `name`. `ps`: "" for the usual PostScript name, None for none. `records`: name
    records set afterwards, (text, id, platform, encoding, language)."""
    order = [".notdef"] + [f"g{i}" for i in range(glyphs - 1)]
    fb = FontBuilder(1000, isTTF=ttf)
    fb.setupGlyphOrder(order)
    fb.setupCharacterMap({0x41 + i: g for i, g in enumerate(order[1:])})
    if ttf:
        fb.setupGlyf({g: TTGlyphPen(None).glyph() for g in order})
    else:
        pen = T2CharStringPen(600, None)
        fb.setupCFF("Made", {}, {g: pen.getCharString() for g in order}, {})
    fb.setupHorizontalMetrics({g: (500, 0) for g in order})
    fb.setupHorizontalHeader(ascent=800, descent=-200)
    names = {"familyName": family, "styleName": style, "fullName": f"{family} {style}"}
    if ps is not None:
        names["psName"] = ps or family.replace(" ", "") + "-" + style.replace(" ", "")
    if version is not None:
        names["version"] = version
    if wide:
        names["typographicFamily"], names["typographicSubfamily"] = wide
    fb.setupNameTable(names, windows=windows, mac=mac)
    for text, name_id, platform, encoding, language in records or ():
        fb.font["name"].setName(text, name_id, platform, encoding, language)
    fb.setupOS2(usWinAscent=950, usWinDescent=250)
    fb.setupPost()
    font = fb.font
    font.recalcTimestamp = False
    font["head"].created = seconds(2000, 1, 1)
    font["head"].modified = 0  # (put in afterwards, as bytes: fontTools will not write every value)
    path = ROOT / name
    path.parent.mkdir(parents=True, exist_ok=True)
    font.save(str(path))
    set_modified(path, modified)
    return font


def set_modified(path: Path, modified: int) -> None:
    """The font's "last changed" written into the file as it is (8 bytes at 28 of the head table)."""
    data = bytearray(path.read_bytes())
    count = struct.unpack(">H", data[4:6])[0]
    for i in range(count):
        tag, _, offset, _ = struct.unpack(">4sIII", data[12 + 16 * i: 28 + 16 * i])
        if tag == b"head":
            data[offset + 28: offset + 36] = struct.pack(">q", modified)
    path.write_bytes(bytes(data))


def make_fonts() -> None:
    shutil.rmtree(ROOT.parent, ignore_errors=True)
    medium = ("Roboto", "Medium")
    # one font in two versions, the newer under the plainer name; its family folder is the wider family's
    make("Roboto-Medium.ttf", "Roboto Medium", version="Version 2.138", modified=seconds(2020, 10, 18), glyphs=9, wide=medium)
    make("roboto/Roboto-Medium.ttf", "Roboto Medium", version="Version 1.100141; 2013", modified=seconds(2013, 7, 24), glyphs=6, wide=medium)
    # a font there once: no version in its name
    make("roboto/Roboto-Regular.ttf", "Roboto", version="Version 1.100141; 2013", modified=seconds(2013, 7, 24))
    # the same bytes three times, one of them in another folder
    shutil.copyfile(ROOT / "roboto/Roboto-Regular.ttf", ROOT / "ROBOTO_0.TTF")
    shutil.copyfile(ROOT / "roboto/Roboto-Regular.ttf", ROOT / "roboto/copy of Roboto-Regular.ttf")
    # three versions, in an order their file names do not give
    for name, version, when, glyphs in (("arialbd_1.ttf", "Version 2.82", seconds(2000, 5, 9), 5), ("ARIALBD_0.TTF", "Version 7.00", seconds(2018, 1, 17), 12),
                                        ("arialbd.ttf", "Version 6.89", seconds(2015, 12, 14), 10)):
        make(name, "Arial", "Bold", ps="Arial-BoldMT", version=version, modified=when, glyphs=glyphs)
    # a version text that names only the program the font was made with: the date tells the versions apart
    make("AdLibBT.ttf", "AdLib BT", version="mfgpctt-v1.57 Wednesday, February 24, 1993 9:50:08 am (EST)", modified=seconds(1992, 4, 30))
    make("AdLibRg.ttf", "AdLib BT", version="Version 2.001 mfgpctt 4.4", modified=seconds(2001, 10, 10), glyphs=6)
    # one version text, two dates: version and date
    make("same_version_a.ttf", "Twice Dated", version="Version 1.00", modified=seconds(2001, 2, 3))
    make("same_version_b.ttf", "Twice Dated", version="Version 1.00", modified=seconds(2004, 5, 6), glyphs=6)
    # one version text, one date, other bytes: the start of the bytes' sum as well
    make("same_all_a.ttf", "Same All", version="Version 3.1", modified=seconds(2011, 1, 1))
    make("same_all_b.ttf", "Same All", version="Version 3.1", modified=seconds(2011, 1, 1), glyphs=6)
    # neither a version nor a date, twice: only the bytes' sum; the one with more glyphs first
    make("bare_a.ttf", "Bare", version=None, modified=0)
    make("bare_b.ttf", "Bare", version=None, modified=0, glyphs=7)
    # dates no maker meant: before 1985, after 2099, below nothing
    make("old_date.ttf", "Old Date", modified=seconds(1984, 12, 31, 23))
    make("first_day.ttf", "First Day", modified=seconds(1985, 1, 1, 0))
    make("last_day.ttf", "Last Day", modified=seconds(2099, 12, 31, 23))
    make("late_date.ttf", "Late Date", modified=seconds(2100, 1, 1, 0))
    make("minus_date.ttf", "Minus Date", modified=-5)
    make("huge_date.ttf", "Huge Date", modified=2**62)
    make("unix_date.ttf", "Unix Date", modified=1_600_000_000)  # seconds since 1970 by mistake: 1954, no date
    # version texts
    for i, text in enumerate(("001.000", "Version 5.00.1", "version1.2", "Version 3", "Version 2.;x", "VERSION  4.5 beta", "Converted from d:\\x.TF1 by ALLTYPE",
                              "v1.5", "", "Version", "OTF 1.013;PS 001.013;Core 1.0.31", "Version 1..2", "1.000;hotconv 1.0")):
        make(f"version_{i}.ttf", f"Version Case {i}", version=text or None)
    # two versions whose numbers do not compare as text (10 is later than 9), on one day
    make("ten.ttf", "Numbered", version="Version 1.10", modified=seconds(2005, 5, 5))
    make("nine.ttf", "Numbered", version="Version 1.9", modified=seconds(2005, 5, 5), glyphs=6)
    # no PostScript name: family and style put together
    make("no_ps.ttf", "No Post Script", "Bold Italic", ps=None)
    # names a file system does not take
    make("unsafe.ttf", 'A/B: Font? <x>|"y"*', ps='A/B:Font?')
    make("dots.ttf", "Ends In Dots...", ps="EndsInDots. .")
    # folders that differ only in case become one
    make("case_a.ttf", "DejaVu Sans", "Bold")
    make("case_b.ttf", "Dejavu Sans", "Oblique")
    # two different fonts that would get one name
    make("clash_a.ttf", "Clash One", ps="Clash-Regular", wide=("Clash", "One"))
    make("clash_b.ttf", "Clash Two", ps="Clash-Regular", wide=("Clash", "Two"), glyphs=6)
    # endings in capitals, an OpenType font with PostScript outlines
    make("CAPITAL.TTF", "Capital Ending")
    make("cff.OTF", "Cff Font", ttf=False)
    # the English name among others: German first on Windows; only a Mac record; only another language
    make("german_first.ttf", "English Family", records=[("Deutsche Familie", 1, 3, 1, 0x407), ("Fett", 2, 3, 1, 0x407)])
    make("mac_only.ttf", "Mac Only", windows=False)
    make("windows_only.ttf", "Windows Only", mac=False)
    german = make("only_german.ttf", "Wird Ersetzt", mac=False)
    for record in list(german["name"].names):
        record.langID = 0x407
    german.save(str(ROOT / "only_german.ttf"))
    set_modified(ROOT / "only_german.ttf", seconds(2010, 1, 2))
    # a name with spaces around it, and one that is only spaces (as if not there)
    make("spaces.ttf", "  Spaced Out  ", ps="SpacedOut-Regular", records=[("   ", 16, 3, 1, 0x409), ("   ", 16, 1, 0, 0)])
    # at its place already
    make("Solo/Solo-Regular.ttf", "Solo")
    # a file under a tidy name that is another font's place: each moves to its own
    make("Swap/SwapA-Regular.ttf", "Swap", ps="SwapB-Regular", wide=("Swap", "B"))
    make("Swap/SwapB-Regular.ttf", "Swap", "Other", ps="SwapA-Regular", wide=("Swap", "A"))
    # a collection: its first font speaks for the file
    first, second = make("part_one.ttf", "Collected", "One"), make("part_two.ttf", "Collected", "Two")
    collection = TTCollection()
    collection.fonts = [TTFont(ROOT / "part_one.ttf"), TTFont(ROOT / "part_two.ttf")]
    for member in collection.fonts:
        member.recalcTimestamp = False  # (the date the two were given, not the day this is run)
    collection.save(str(ROOT / "collection.ttc"))
    (ROOT / "part_one.ttf").unlink(), (ROOT / "part_two.ttf").unlink()
    del first, second
    # not read: no font inside, a font cut off in its table list, a web font
    (ROOT / "garbage.ttf").write_bytes(b"this is no font file at all, only text\n" * 4)
    (ROOT / "cut.otf").write_bytes((ROOT / "CAPITAL.TTF").read_bytes()[:40])
    web = TTFont(ROOT / "CAPITAL.TTF")
    web.flavor = "woff"
    web.recalcTimestamp = False
    web.save(str(ROOT / "web.woff"))
    # no font files at all: left alone, named nowhere
    (ROOT / "info.txt").write_text("fonts collected over the years\n", encoding="utf-8")
    (ROOT / "ENIGRG_.FON").write_bytes(b"MZ" + bytes(60))


# ---- what a font file says of itself, read with fontTools ----

def english(font: TTFont, name_id: int) -> str:
    best, best_rank = "", 3
    for record in font["name"].names:
        if record.nameID != name_id:
            continue
        rank = 0 if record.platformID == 3 and record.langID == 0x409 else 1 if record.platformID == 1 and record.langID == 0 else 2
        if rank >= best_rank:
            continue
        try:
            text = record.toUnicode().strip()
        except UnicodeDecodeError:
            continue
        if text:
            best, best_rank = text, rank
    return best


def details(path: Path) -> dict:
    blank = {"family": "", "subfamily": "", "typographic_family": "", "typographic_subfamily": "", "postscript_name": "", "version_text": "", "date": "",
             "glyphs": 0, "valid": False}
    try:
        font = TTFont(path, fontNumber=0, lazy=True)
        if font.flavor:  # a web font: not read natively
            return blank
        modified = struct.unpack(">q", font.reader["head"][28:36])[0]
        glyphs = font["maxp"].numGlyphs
    except Exception:  # noqa: BLE001 - whatever fontTools makes of a damaged file
        return blank
    date = ""
    if 0 <= modified < 2**40:
        day = datetime.datetime(1904, 1, 1) + datetime.timedelta(seconds=modified)
        if 1985 <= day.year <= 2099:
            date = day.strftime("%Y-%m-%d")
    out = {"family": english(font, 1), "subfamily": english(font, 2), "typographic_family": english(font, 16), "typographic_subfamily": english(font, 17),
           "postscript_name": english(font, 6), "version_text": english(font, 5), "date": date, "glyphs": glyphs}
    return out | {"valid": bool(out["family"])}


# ---- the library's rules, written a second time ----

def version_of(text: str) -> str:
    found = re.search(r"version *(\d+(?:\.\d+)*)", text, re.IGNORECASE) if re.search("version", text, re.IGNORECASE) else re.match(r"(\d+(?:\.\d+)*)", text)
    return found.group(1) if found else ""


def safe(name: str) -> str:
    return re.sub(r'[\x00-\x1f\x7f/\\:*?"<>|]', "_", name).rstrip(" .").lstrip(" ") or "Unnamed"


def plan(fonts: list[dict]) -> dict:
    """`fonts`: {"rel": path below the root, "sha256", + details}. The plan as the native one is compared."""
    good = [f for f in fonts if f["valid"] and f["sha256"]]
    by_sum: dict[str, list[dict]] = {}
    for f in good:
        by_sum.setdefault(f["sha256"], []).append(f)
    once = [files[0] for files in by_sum.values()]

    def folder(f):
        return safe(f["typographic_family"] or f["family"])
    spelling: dict[str, str] = {}
    for f in once:
        key = folder(f).lower()
        spelling[key] = min(spelling.get(key, folder(f)), folder(f))

    def font_key(f):
        return (f["family"].lower(), f["subfamily"].lower(), f["postscript_name"].lower())

    def numbers(f):
        return [int(p) for p in (version_of(f["version_text"]) or "0").split(".")]
    groups: dict[tuple, list[dict]] = {}
    for f in once:
        groups.setdefault(font_key(f), []).append(f)
    entries = []
    for key in sorted(groups):
        # newest first: the date (none last), the version by its numbers, the glyphs; then the bytes' sum
        group = sorted(groups[key], key=lambda f: f["sha256"])
        group.sort(key=lambda f: (f["date"], numbers(f), f["glyphs"]), reverse=True)
        labels = ["" if len(group) < 2 else "v" + version_of(f["version_text"]) if version_of(f["version_text"]) else f["date"] for f in group]
        if len(group) > 1:
            shared = [not label or labels.count(label) > 1 for label in labels]
            labels = [(f["date"] if not label else f"{label}, {f['date']}") if s and f["date"] and label != f["date"] else label
                      for f, label, s in zip(group, labels, shared)]
            shared = [not label or labels.count(label) > 1 for label in labels]
            labels = [(f"{label}, " if label else "") + f["sha256"][:6] if s else label for f, label, s in zip(group, labels, shared)]
        for f, label in zip(group, labels):
            base = safe(f["postscript_name"] or f["family"].replace(" ", "") + ("-" + f["subfamily"].replace(" ", "") if f["subfamily"] else ""))
            ending = Path(f["rel"]).suffix.lower()
            entries.append({"font": f, "folder": spelling[folder(f).lower()], "name": f"{base} ({label}){ending}" if label else base + ending,
                            "style": f["typographic_subfamily"] or f["subfamily"], "version": version_of(f["version_text"]), "versions": len(group),
                            "key": key})
    places = [(e["folder"] + "/" + e["name"]).lower() for e in entries]
    for e, place in zip(entries, places):
        if places.count(place) > 1:
            stem, ending = e["name"].rsplit(".", 1)
            e["name"] = f"{stem} ({e['font']['sha256'][:6]}).{ending}"
    entries.sort(key=lambda e: (e["folder"].lower(), e["style"].lower(), e["key"]))  # (stable: a font's versions stay newest first)
    out, duplicates = [], []
    for e in entries:
        place = e["folder"] + "/" + e["name"]
        files = sorted(by_sum[e["font"]["sha256"]], key=lambda f: f["rel"])
        kept = next((f for f in files if f["rel"] == place), files[0])
        duplicates += [{"path": f["rel"], "same_as": kept["rel"]} for f in files if f is not kept]
        out.append({"path": kept["rel"], "place": place, "style": e["style"], "version": e["version"], "versions": e["versions"], "in_place": kept["rel"] == place})
    return {"fonts": out, "duplicates": sorted(duplicates, key=lambda d: d["path"]), "unread": sorted(f["rel"] for f in fonts if not (f["valid"] and f["sha256"]))}


def read_folder(root: Path) -> list[dict]:
    fonts = []
    for path in sorted(root.rglob("*")):
        if path.is_file() and path.suffix.lower() in (".ttf", ".otf", ".ttc", ".woff", ".woff2"):
            fonts.append({"rel": path.relative_to(root).as_posix(), "sha256": hashlib.sha256(path.read_bytes()).hexdigest()} | details(path))
    return fonts


def main() -> None:
    make_fonts()
    fonts = read_folder(ROOT)
    out = {"fonts": fonts, "plan": plan(fonts)}
    (DATA / "font_library.json").write_text(json.dumps(out, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(fonts)} font files, {len(out['plan']['fonts'])} fonts kept, {len(out['plan']['duplicates'])} there twice, {len(out['plan']['unread'])} not read")
    for entry in out["plan"]["fonts"]:
        print(f"  {entry['place']:<58} <- {entry['path']}")


if __name__ == "__main__":
    main()
