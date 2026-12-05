"""Reference for src/subtitles/font_file (a font file's widths and names, the
file of a font by its name): the Python app's own readers, which use the
fontTools package, give the answers.

    cd tests/reference && <python with the app's packages> gen_font_files.py

Writes small font files to tests/data/fonts/ (made here with fontTools, a
few glyphs each and no outlines, then damaged on purpose where a rule is
about a damaged file) and tests/data/font_files.json: for each file what
line_fit.load_font_widths and font_manager.FontInfo make of it, and for the
folder tests/data/fonts/find what line_fit.find_font_file answers.
`vsg-unit font-files` must give the same.

Three files are read by fontTools in ways the native reader leaves out on
purpose (see font_file.h); they are listed apart with both answers.
"""

import json
import shutil
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))

from fontTools.fontBuilder import FontBuilder  # noqa: E402
from fontTools.pens.t2CharStringPen import T2CharStringPen  # noqa: E402
from fontTools.pens.ttGlyphPen import TTGlyphPen  # noqa: E402
from fontTools.ttLib import TTCollection, TTFont  # noqa: E402
from fontTools.ttLib.tables._c_m_a_p import CmapSubtable  # noqa: E402
from fontTools.ttLib.tables._n_a_m_e import makeName  # noqa: E402

from vsg_core.font_manager import FontInfo  # noqa: E402
from vsg_core.subtitles.ocr.line_fit import find_font_file, load_font_widths  # noqa: E402

FONTS = ROOT / "tests" / "data" / "fonts"

# characters and the glyphs they get; the glyphs are numbered in another order than the characters,
# so that the 16-bit map cannot say "character plus a number" and has to list glyphs
CHARS = list(range(0x20, 0x7F)) + [0xE9, 0x266A, 0x2014]


def glyph_name(code: int) -> str:
    return f"u{code:04X}"


def builder(chars=CHARS, family="Test Sans", style="Regular", full=None, ttf=True, extra_glyphs=("tail1", "tail2", "tail3"), windows=True, mac=True, os2=None,
            hhea=(800, -200)) -> FontBuilder:
    order = [".notdef"] + [glyph_name(c) for c in sorted(chars, key=lambda c: (c * 7919) % 104729)] + list(extra_glyphs)
    fb = FontBuilder(1000, isTTF=ttf)
    fb.setupGlyphOrder(order)
    # the last three glyphs have characters of their own too (U+2026, U+2030, U+20AC)
    fb.setupCharacterMap({c: glyph_name(c) for c in chars} | dict(zip((0x2026, 0x2030, 0x20AC), extra_glyphs)))
    # every glyph its own width; the last three share one (the table then stores it once)
    advances = {name: 300 + (i * 53) % 700 for i, name in enumerate(order)}
    for name in extra_glyphs:
        advances[name] = 555
    if ttf:
        fb.setupGlyf({name: TTGlyphPen(None).glyph() for name in order})
    else:
        pen = T2CharStringPen(600, None)
        fb.setupCFF(family.replace(" ", "") + "-" + style, {}, {name: pen.getCharString() for name in order}, {})
    fb.setupHorizontalMetrics({name: (advances[name], 0) for name in order})
    fb.setupHorizontalHeader(ascent=hhea[0], descent=hhea[1])
    fb.setupNameTable({"familyName": family, "styleName": style, "fullName": full or f"{family} {style}".replace(" Regular", ""),
                       "psName": family.replace(" ", "") + "-" + style}, windows=windows, mac=mac)
    fb.setupOS2(**({"usWinAscent": 950, "usWinDescent": 250, "version": 4} | (os2 or {})))
    fb.setupPost()
    return fb


def save(fb_or_font, name: str) -> Path:
    path = FONTS / name
    path.parent.mkdir(parents=True, exist_ok=True)
    (fb_or_font.font if isinstance(fb_or_font, FontBuilder) else fb_or_font).save(str(path))
    return path


def write(data: bytes, name: str) -> Path:
    path = FONTS / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def tables(data: bytes) -> dict:
    """tag -> (where its directory entry is, the table's offset, its length)."""
    count = struct.unpack(">H", data[4:6])[0]
    out = {}
    for i in range(count):
        at = 12 + 16 * i
        tag, _, offset, length = struct.unpack(">4sLLL", data[at:at + 16])
        out[tag.decode("latin-1")] = (at, offset, length)
    return out


def with_length(data: bytes, tag: str, length: int) -> bytes:
    at = tables(data)[tag][0]
    return data[:at + 12] + struct.pack(">L", length) + data[at + 16:]


def patched(data: bytes, tag: str, offset: int, new: bytes) -> bytes:
    at = tables(data)[tag][1] + offset
    return data[:at] + new + data[at + len(new):]


def record(text, name_id, platform, encoding, language):
    """A name record; bytes are stored as they are."""
    r = makeName("x", name_id, platform, encoding, language)
    r.string = text
    return r


def with_names(records, family_fallback=True, **more) -> FontBuilder:
    fb = builder(**more)
    fb.font["name"].names = list(records)
    return fb


def make_fonts() -> list[str]:
    for old in FONTS.glob("**/*"):
        if old.is_file():
            old.unlink()
    made = []

    def good(fb, name):
        made.append(save(fb, name).name)

    basic = builder()
    good(basic, "basic.ttf")
    good(builder(style="Medium"), "medium.ttf")
    good(builder(chars=CHARS + [0x1F600, 0x20000, 0x10FFFF], family="Test Astral"), "astral.ttf")
    good(builder(ttf=False, family="Test Outline"), "cff.otf")
    good(builder(family="Test Sans", full="Test Sans"), "full_is_family.ttf")

    # collections
    collection = TTCollection()
    collection.fonts = [TTFont(str(FONTS / "medium.ttf")), TTFont(str(FONTS / "astral.ttf"))]
    collection.save(str(FONTS / "collection.ttc"))
    made.append("collection.ttc")
    made.append(write((FONTS / "collection.ttc").read_bytes(), "collection_named.ttf").name)
    made.append(write((FONTS / "basic.ttf").read_bytes(), "single_named.ttc").name)
    ttc = (FONTS / "collection.ttc").read_bytes()
    second = struct.unpack(">L", ttc[16:20])[0]
    made.append(write(ttc[:second] + b"abcd" + ttc[second + 4:], "collection_second_font_broken.ttc").name)
    made.append(write(ttc[:8] + struct.pack(">L", 0) + ttc[12:], "collection_of_none.ttc").name)
    made.append(write(ttc[:4] + struct.pack(">L", 0x00030000) + ttc[8:], "collection_unknown_version.ttc").name)

    # the font's height
    good(builder(os2={"usWinAscent": 0, "usWinDescent": 0}), "os2_zero_height.ttf")
    good(builder(os2={"usWinAscent": 1000, "usWinDescent": 0xFF38}), "os2_negative_descent.ttf")       # -200 as libass reads it
    good(builder(os2={"usWinAscent": 200, "usWinDescent": 0xFF38}, hhea=(700, -300)), "os2_cancels_out.ttf")
    good(builder(os2={"usWinAscent": 0, "usWinDescent": 0}, hhea=(100, 200)), "height_below_zero.ttf")
    good(builder(os2={"usWinAscent": 0, "usWinDescent": 0}, hhea=(300, 300)), "height_zero.ttf")
    for version in (0, 1, 2, 3, 5):
        good(builder(os2={"version": version}), f"os2_version_{version}.ttf")
    fb = builder()
    del fb.font["OS/2"]
    good(fb, "no_os2.ttf")

    # character maps
    def only_maps(subtables, **more):
        fb = builder(**more)
        fb.font["cmap"].tables = subtables
        return fb

    def sub(fmt, platform, encoding, mapping, language=0):
        t = CmapSubtable.newSubtable(fmt)
        t.platformID, t.platEncID, t.language, t.cmap = platform, encoding, language, mapping
        return t

    some = {c: glyph_name(c) for c in range(0x41, 0x5B)}
    other = {c: glyph_name(c + 0x20) for c in range(0x41, 0x5B)}   # capitals shown with the small letters' glyphs
    good(only_maps([sub(0, 1, 0, {c: glyph_name(c) for c in range(0x20, 0x7F)})]), "map_for_mac_only.ttf")
    good(only_maps([sub(6, 0, 3, some)]), "map_format_6.ttf")
    good(only_maps([sub(4, 3, 1, some), sub(12, 0, 4, other)]), "map_unicode_full_before_windows_16.ttf")
    good(only_maps([sub(12, 0, 4, some), sub(12, 3, 10, other)]), "map_windows_full_first.ttf")
    good(only_maps([sub(13, 0, 6, {c: "u0041" for c in range(0x100, 0x180)}), sub(4, 3, 1, some)]), "map_format_13.ttf")
    good(only_maps([sub(4, 0, 0, some), sub(4, 0, 1, other)]), "map_unicode_1_1_before_1_0.ttf")
    good(only_maps([sub(4, 3, 1, some | {0x30: ".notdef", 0x31: "u0031"})]), "map_to_no_glyph.ttf")
    good(only_maps([sub(4, 3, 1, some), sub(4, 3, 1, other, language=1)]), "map_listed_twice.ttf")
    good(only_maps([sub(2, 3, 1, some)]), "map_format_2.ttf")

    # names
    def names(recs, name):
        good(with_names(recs), name)

    win = lambda text, i: record(text.encode("utf-16-be"), i, 3, 1, 0x409)  # noqa: E731
    mac = lambda data, i, lang=0: record(data, i, 1, 0, lang)  # noqa: E731
    full_win = [win("Win Family", 1), win("Bold", 2), win("Win Family Bold", 4), win("WinFamily-Bold", 6)]
    names([mac(b"Mac Family", 1), mac(b"Italic", 2), mac(b"Mac Family Italic", 4), mac(b"MacFamily-Italic", 6)], "names_mac_only.ttf")
    names(full_win, "names_windows_only.ttf")
    names([record("Uni Family".encode("utf-16-be"), 1, 0, 3, 0), record("Uni Family Light".encode("utf-16-be"), 4, 0, 3, 0)], "names_unicode_platform.ttf")
    names([mac(b"Caf\x8e \xa5 \xdb \xf0", 1)] + full_win, "names_mac_accents.ttf")
    names([mac(bytes(range(256)), 1)], "names_mac_every_byte.ttf")
    names([win("Smile \U0001f600 Family", 1), win("Smile \U0001f600 Family Thin", 4)], "names_past_16_bits.ttf")
    names([record("Odd Zero".encode("utf-16-be") + b"\0", 1, 3, 1, 0x409)], "names_odd_stray_zero.ttf")
    names([record("Odd Lead".encode("utf-16-be")[1:], 1, 3, 1, 0x409)], "names_odd_lead_missing.ttf")
    names([record(b"\0Plain", 1, 3, 1, 0x409)], "names_odd_one_zero.ttf")
    names([record(b"\x30\x42\x30", 1, 3, 1, 0x409), win("After Odd", 1)], "names_odd_unreadable.ttf")
    names([record(b"Caf\xe9", 1, 2, 0, 0), win("After Ascii", 1)], "names_iso_ascii_high_byte.ttf")
    names([record(b"Caf\xe9 Latin", 1, 2, 2, 0)], "names_iso_latin1.ttf")
    names([record("Iso Uni".encode("utf-16-be"), 1, 2, 1, 0)], "names_iso_utf16.ttf")
    names([mac("Doubled".encode("utf-16-be"), 1), mac(b"Plain Mac Full", 4)], "names_stored_twice_encoded.ttf")
    names([record(b"\xd8\x00\x00\x41", 1, 3, 1, 0x409), record(b"\x00\x41\xdc\x00", 1, 3, 1, 0x40A), record(b"\x00\x41\xd8\x00", 1, 3, 1, 0x40B),
           win("After Surrogates", 4)], "names_half_surrogates.ttf")
    names([mac(b"", 1), win("Not Empty", 1), win("", 4), mac(b"Second Full", 4, 1)], "names_empty_ones_first.ttf")
    names([record(b"Unknown Platform", 1, 7, 0, 0), record(b"Unknown \xff", 4, 7, 0, 0), record(b"Odd Encoding", 2, 0, 9, 0),
           record(b"Win Odd Encoding", 6, 3, 7, 0)], "names_unknown_platforms.ttf")
    names([win("Only A Style", 2)], "names_no_family.ttf")
    names([], "names_none.ttf")
    fb = builder()
    del fb.font["name"]
    good(fb, "no_name_table.ttf")

    # damaged files
    base = (FONTS / "basic.ttf").read_bytes()
    t = tables(base)

    def bad(data, name):
        made.append(write(data, name).name)

    bad(b"", "empty.ttf")
    bad(b"This is not a font file at all, only text.\n" * 20, "text.ttf")
    bad(base[:9], "cut_in_the_header.ttf")
    bad(base[:12 + 16 * 3 + 5], "cut_in_the_directory.ttf")
    bad(base[:max(o for _, o, _ in t.values()) + 2], "cut_in_the_last_table.ttf")
    bad(base[:t["cmap"][1] + 3], "cut_in_cmap.ttf") if t["cmap"][1] > t["name"][1] else bad(base[:t["name"][1] + 3], "cut_in_name.ttf")
    bad(b"abcd" + base[4:], "unknown_kind.ttf")
    bad(b"true" + base[4:], "kind_true.ttf")
    bad(with_length(base, "maxp", 30), "maxp_wrong_size.ttf")
    bad(with_length(base, "hhea", 34), "hhea_wrong_size.ttf")
    bad(with_length(base, "hmtx", t["hmtx"][2] - 2), "hmtx_too_short.ttf")
    bad(patched(base, "hhea", 34, struct.pack(">H", 0xFFFF)), "more_widths_than_glyphs.ttf")
    bad(patched(base, "hhea", 34, struct.pack(">H", 0)), "no_widths.ttf")
    bad(patched(base, "maxp", 4, struct.pack(">H", 40)), "fewer_glyphs_than_mapped.ttf")
    bad(with_length(base, "OS/2", 60), "os2_too_short.ttf")
    bad(patched(base, "OS/2", 0, struct.pack(">H", 9)), "os2_unknown_version.ttf")
    bad(patched(base, "OS/2", 0, struct.pack(">H", 5)), "os2_shorter_than_its_version.ttf")
    bad(with_length(base, "name", 4), "name_table_too_short.ttf")
    count = struct.unpack(">H", base[t["name"][1] + 2:t["name"][1] + 4])[0]
    bad(patched(base, "name", 2, struct.pack(">H", count + 400)), "name_more_records_than_there_are.ttf")
    bad(patched(base, "name", 6 + 10, struct.pack(">H", 0xFFF0)), "name_first_record_points_outside.ttf")
    # the character map: the first subtable's own length field off by two, and the table cut short
    first_sub = struct.unpack(">L", base[t["cmap"][1] + 8:t["cmap"][1] + 12])[0]
    length = struct.unpack(">H", base[t["cmap"][1] + first_sub + 2:t["cmap"][1] + first_sub + 4])[0]
    bad(patched(base, "cmap", first_sub + 2, struct.pack(">H", length + 2)), "cmap_subtable_length_wrong.ttf")
    bad(with_length(base, "cmap", 10), "cmap_cut_in_its_records.ttf")
    bad(patched(base, "cmap", 8, struct.pack(">l", -4)), "cmap_points_before_itself.ttf")
    bad(patched(base, "cmap", first_sub + 6, struct.pack(">H", 2 * 200)), "cmap_more_runs_than_there_are.ttf")

    # read by fontTools, left out by the native reader on purpose
    fb = builder()
    fb.font.flavor = "woff"
    made.append(save(fb, "basic.woff").name)
    names([record("日本語".encode("shift_jis"), 1, 1, 1, 11), win("Windows Name", 1)], "names_mac_japanese_first.ttf")

    # the folder a font is looked for in
    find = FONTS / "find"
    save(builder(family="Find Alpha"), "find/alpha.ttf")
    save(builder(family="Find Beta", style="Medium"), "find/sub/beta.TTF")
    save(builder(family="Find Gamma", ttf=False), "find/sub/deeper/gamma.otf")
    save(builder(family="Find Twin"), "find/twin_a.ttf")
    save(builder(family="Find Twin"), "find/sub/twin_b.ttf")
    (find / "notes.txt").write_text("not a font\n")
    shutil.copy(FONTS / "text.ttf", find / "broken.ttf")
    shutil.copy(find / "alpha.ttf", find / "alpha.fon")
    return made


def read(path: Path) -> dict:
    info = FontInfo(path)
    widths = load_font_widths(path)
    return {"names": [info.family_name, info.subfamily, info.full_name, info.postscript_name, info.is_valid],
            "widths": None if widths is None else {"height_units": widths.height_units, "advances": [[c, a] for c, a in sorted(widths.advances.items())]}}


def main() -> None:
    FONTS.mkdir(parents=True, exist_ok=True)
    files = make_fonts()
    apart = {"basic.woff": "a WOFF file: fontTools unpacks it, the native reader does not",
             "names_mac_japanese_first.ttf": "a name stored in the old Mac Japanese encoding: fontTools reads it, the native reader passes the record over",
             "map_format_2.ttf": "a character map of format 2: fontTools reads it, the native reader does not"}
    cases = [{"file": f, "expected": read(FONTS / f)} for f in files if f not in apart]
    known = [{"file": f, "why": why, "python": read(FONTS / f)} for f, why in apart.items()]
    find = FONTS / "find"
    asked = ["Find Alpha", "Find Beta Medium", "Find Beta", "Find Gamma", "Find Twin", "broken", "Nobody", "", "find alpha"]
    found = []
    for name in asked:
        answer = find_font_file(name, find)
        found.append([name, None if answer is None else str(Path(answer).relative_to(find))])
    target = ROOT / "tests" / "data" / "font_files.json"
    target.write_text(json.dumps({"cases": cases, "known_differences": known, "find": found}, ensure_ascii=False) + "\n", encoding="utf-8")
    usable = sum(c["expected"]["widths"] is not None for c in cases)
    size = sum(p.stat().st_size for p in FONTS.glob("**/*") if p.is_file())
    print(f"{len(cases)} font files ({usable} usable for measuring, {sum(not c['expected']['names'][4] for c in cases)} whose names cannot be read), "
          f"{len(known)} read differently on purpose, {len(found)} names looked for -> {target}; fonts folder {size // 1024} KiB")


if __name__ == "__main__":
    main()
