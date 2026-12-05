"""Reference for src/ocr/postprocess and se_corrector (the fix-ups: what is
done to a line after the OCR model has read it): the Python app's own
OCRPostProcessor gives the answers.

    cd tests/reference && <python with the app's packages> gen_ocr_fixups.py

Writes OCR folders to tests/data/ocr_fixups/ and tests/data/ocr_fixups.json:
lines of text, and what the Python code makes of each (the text, the fixes
counted by name, the unknown words, whether it changed, or that it raised)
with the files of each folder under several settings.

  rules     the user's rules of every kind (literal, word, word start, word
            end, word middle, regular expression; confidence-gated ones; a
            pattern twice; ones that cannot be used) and Subtitle Edit's
            lists with every kind of rule, among them ones that are never
            applied and ones whose regular expression or replacement is
            refused
  no_se     no Subtitle Edit folder (it is made), and a rule whose
            replacement Python refuses when the rule matches
  empty_se  a Subtitle Edit folder with no list in it
  odd       a literal rule with an empty pattern

Each is run without a spell checker ("plain": the same on every machine) and
the first also with this machine's enchant ("machine": compared only where
the dictionaries are the ones the reference was made with, as in
gen_ocr_tools.py). Only with a spell checker does Subtitle Edit's word by
word fixing run.

The folders are copied before they are read, since reading one makes its
missing files. `vsg-unit ocr-fixups` must give the same; the unknown words
are compared as sets (Python's order is that of a set).
"""

import json
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import enchant  # noqa: E402

from gen_ocr_tools import machine  # noqa: E402
from vsg_core.subtitles.ocr import dictionaries, postprocess  # noqa: E402

FOLDERS = ROOT / "tests" / "data" / "ocr_fixups"
WORK = ROOT / "build" / "reference-work" / "ocr_fixups"
XML = '<?xml version="1.0" encoding="utf-8"?>\n'


def write(folder: Path, name: str, text: str) -> None:
    path = folder / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def rule(pattern: str, replacement: str, kind: str, gated: bool = False, enabled: bool = True) -> dict:
    return {"pattern": pattern, "replacement": replacement, "type": kind, "confidence_gated": gated, "enabled": enabled, "description": ""}


def rules_file(rules: list[dict]) -> str:
    return json.dumps({"version": 1, "rules": rules}, indent=2, ensure_ascii=False)


def make_folders() -> None:
    if FOLDERS.exists():
        shutil.rmtree(FOLDERS)
    folder = FOLDERS / "rules"
    write(folder, "replacements.json", rules_file([
        rule("|'ve", "I've", "literal"),
        rule("''", '"', "literal"),
        rule("<br>", "\\N", "literal"),                     # a literal's replacement is taken as written
        rule("vou", "you", "word"),
        rule("a.b", "a,b", "word"),                         # the dot is a dot
        rule("teh", "the", "word"),
        rule("gr8", "\\g<0>!", "word"),                     # the other kinds' replacements are templates
        rule("teh", "THE", "word"),                         # the same pattern again: this one counts, in the first one's place
        rule("lf", "If", "word_start"),
        rule("inq", "ing", "word_end"),
        rule("in'", "ing", "word_end"),                     # ends on what is no word's character: only before a letter is there a word's end
        rule("0", "o", "word_middle"),                      # never applied unless confidence-gated
        rule("(?<!\\.)\\.\\.(?!\\.)", "...", "regex"),
        rule("(\\d),(\\d{3})", "$1$2", "regex"),
        rule("(?i)\\bmr\\b\\.?", "Mr.", "regex"),
        rule("(", "x", "regex"),                            # no regular expression
        rule("\\p{L}+qzqz", "x", "regex"),                  # not one for Python's re
        rule("(?a)qzqz\\w", "x", "regex"),                  # one the native reader does not carry over (no line here has it)
        rule("rn", "m", "literal", gated=True),
        rule("l", "I", "word", gated=True),
        rule("1", "l", "word_middle", gated=True),
        rule("x", "y", "word_start", gated=True),           # these two kinds are passed over when gated
        rule("z+", "z", "regex", gated=True),
        rule("the", "XXX", "literal", enabled=False),
    ]))
    write(folder, "user_dictionary.txt", "# User Dictionary\nSenpai\nZzyzx\nkawaii\n")
    write(folder, "names.txt", "# Names\nTanaka\nHinata\n")
    write(folder, "romaji_dictionary.txt", "arigatou\nsugoi\n")
    se = "subtitleedit/"
    write(folder, se + "eng_OCRFixReplaceList.xml", XML + """<OCRFixReplaceList>
	<WholeWords>
		<Word from="tbe" to="the" />
		<Word from="Tbe" to="The" />
		<Word from="/'m" to="I'm" />
		<Word from="tbis" to="this" />
		<Word from="zzq" to="qqz" />
		<Word from="hou" to="you" />
		<Word from="tbe" to="thee" />
		<Word from="sugoy" to="sugoi" />
	</WholeWords>
	<PartialWordsAlways><WordPart from="¸" to="," /><WordPart from="ﬁ" to="fi" /></PartialWordsAlways>
	<PartialWords><WordPart from="IVI" to="M" /><WordPart from="rn" to="m" /><WordPart from="vv" to="w" /></PartialWords>
	<PartialLines><LinePart from=" l " to=" I " /></PartialLines>
	<PartialLinesAlways><LinePart from=",," to="," /><LinePart from=" .." to=".." /></PartialLinesAlways>
	<BeginLines><Beginning from="lt " to="It " /><Beginning from="l " to="I " /></BeginLines>
	<EndLines><Ending from=" lt" to=" It" /><Ending from=".," to="." /></EndLines>
	<WholeLines><Line from="H ey." to="Hey." /><Line from="l" to="I" /><Line from="H ey." to="second rule for the same line" /></WholeLines>
	<RegularExpressions>
		<RegEx find="(\\p{Ll})\\s+,\\s*" replaceWith="$1, " />
		<RegEx find="([a-z])\\.([A-Z])" replaceWith="$1. $2" />
		<RegEx find="(?&lt;=\\p{Ll})I(?=\\p{Ll})" replaceWith="l" />
		<RegEx find="\\b(\\p{Lu})\\1{2,}\\b" replaceWith="$1" />
		<RegEx find="(" replaceWith="x" />
		<RegEx find="\\p{Latin}qzqz" replaceWith="x" />
		<RegEx find="xqx" replaceWith="\\q" />
		<RegEx find="(\\d) (?=%)" replaceWith="$1" />
	</RegularExpressions>
</OCRFixReplaceList>""")
    write(folder, se + "en_names.xml", XML + "<names><name>Hinata</name><name>Kageyama</name><blacklist><name>Bill</name></blacklist></names>")
    write(folder, se + "en_US_se.xml", XML + "<words><word>okay</word><word>gonna</word></words>")
    write(folder, se + "en_interjections_se.xml", XML + "<interjections><word>Ugh</word></interjections>")
    write(folder, se + "eng_WordSplitList.txt", "this\nis\n")

    folder = FOLDERS / "no_se"
    write(folder, "replacements.json", rules_file([
        rule("bad", "\\q", "word"),             # a replacement Python refuses: the line it matches fails
        rule("grp", "\\2", "word"),             # a group that is not there
        rule("ok", "OK", "word"),
        rule("(a)(b)?c", "[$2|$1]", "regex"),   # a group that took nothing
        rule("fine", "fine\\", "literal", gated=True),
        rule("gated", "\\q", "word", gated=True),
    ]))

    folder = FOLDERS / "empty_se"
    write(folder, "replacements.json", rules_file([rule("vou", "you", "word")]))
    write(folder, "subtitleedit/README.md", "no list here\n")

    folder = FOLDERS / "odd"
    write(folder, "replacements.json", rules_file([rule("", "·", "literal"), rule("", "+", "literal", gated=True), rule("", "x", "word", gated=True)]))


# text, the confidence it was read with
LINES = [
    ["", 90.0], ["   ", 90.0], ["Hello there.", 90.0], ["|'ve got it", 90.0], ["He said ''no'' and ''yes''", 90.0], ["one<br>two", 90.0],
    ["vou and vou, bayou vouch", 90.0], ["a.b axb a.b.", 90.0], ["teh end of teh world", 90.0], ["gr8 stuff, gr8", 90.0], ["lf only, elf, lfoo", 90.0],
    ["runninq and jumpinq! inquire", 90.0], ["runnin' and jumpin'! doin'it", 90.0], ["c0de and l0ng 0", 90.0], ["Wait.. what... no.... yes..", 90.0], ["It cost 1,234,567 and 12,34", 90.0],
    ["mr Smith and MR. Jones and mrs", 90.0], ["corn and burnt", 90.0], ["corn and burnt", 50.0], ["corn and burnt", 60.0], ["corn and burnt", 59.999], ["l am here, l think", 50.0], ["l am here, l think", 90.0],
    ["a1b 1 x1", 50.0], ["xray zzz", 50.0], ["the the", 90.0],
    # garbage
    ["U B D N TR S A", 90.0], ["A B C", 90.0], ["A B C D", 90.0], ["I A M", 90.0], ["OK GO NO", 90.0], ["U B D N TR S A All units, report", 90.0],
    ["A B C\\NHello there", 90.0], ["U B D N TR S A All units, report\\Nfine", 90.0], ["U B\\NC D", 90.0], ["Hello\\N\\Nthere", 90.0],
    ["X Y Z\\NA B C", 90.0], ["THIS IS A TITLE", 90.0], ["W H A T ?", 90.0], ["a b c d e f", 20.0], ["É Ö Ü Ä", 90.0], ["Ǆ Ǉ Ǌ ǅ", 90.0], ["AB", 90.0],
    ["I I I  I", 90.0], ["  A B C  \\N  ", 90.0], ["Ａ Ｂ Ｃ", 90.0],
    ["A B C this is a perfectly normal sentence here\\Nsecond line", 90.0], ["A B C this is a perfectly normal sentence here", 90.0],
    ["AB CD EF real words follow here now, ok yes\\NU B D\\Nlast", 90.0],
    ["A B C def ghi jkl", 90.0], ["A B C def ghi jkl\\Nx", 90.0], ["A B C def ghi", 90.0],          # capitals exactly half the words, and just over
    ["AAAA B bbb cc ddd", 90.0], ["AAAAAAAA B C bb", 90.0], ["AAAA  B  CC  d", 90.0],                 # the share of capitals and of spaces at their limits
    # Subtitle Edit's lists
    ["H ey.", 90.0], [" H ey. ", 90.0], ["l", 90.0], ["lt is late", 90.0], ["l am lt", 90.0], ["so it is lt", 90.0], ["Really.,", 90.0], ["a,, b ,, c", 90.0],
    ["Wait ..", 90.0], ["of¸ course ﬁne", 90.0], ["word , next ,and", 90.0], ["end.Start and e.g.This", 90.0], ["aIb and bIg AIM", 90.0], ["AAA and BBBB but AA", 90.0],
    ["an xqx line with tbe", 90.0], ["50 % and 7 %", 90.0], ["I see l am", 90.0],
    # word by word (only with a spell checker)
    ["tbe cat and Tbe dog", 90.0], ["(tbe) \"tbe\" tbe.", 90.0], ["/'m here", 90.0], ["tbis zzq hou", 90.0], ["IVIan and cornputer and burnt", 90.0],
    ["vvhat a savvy vvord", 90.0], ["sugoy desu", 90.0], ["two  spaces\tand tabs ", 90.0], [" lead", 90.0], ["line one\nline  two", 90.0],
    # unknown words
    ["Senpai Zzyzx kawaii Tanaka Hinata Kageyama", 90.0], ["arigatou sugoi okay gonna Ugh", 90.0], ["Qwzx blorft don't o'clock isn't", 90.0],
    ["ab Abc ABC abcx's 'quoted' rock'n'roll", 90.0], ["Qwzx Qwzx qwzx", 90.0], ["naïve café Straße ΣΟΦΟΣ", 90.0], ["it's a well-known thing", 90.0],
    ["Bill said hello", 90.0], ["x y zz qqq", 90.0],
]
OTHER_LINES = {
    "no_se": [["this is bad", 90.0], ["a grp here", 90.0], ["ok then", 90.0], ["ac abc xabcx c", 90.0], ["fine", 50.0], ["fine", 90.0], ["gated", 50.0], ["gated", 90.0],
              ["nothing", 90.0], ["bad", 20.0]],
    "empty_se": [["vou there", 90.0], ["tbe cat", 90.0]],
    "odd": [["ab", 90.0], ["", 90.0], ["é", 50.0], ["a b", 50.0]],
}

DEFAULT = {}
RUNS = [
    ("rules", DEFAULT, False), ("rules", DEFAULT, True),
    ("rules", {"cleanup_enabled": False}, False), ("rules", {"cleanup_enabled": False}, True),
    ("rules", {"enable_garbage_detection": False}, False),
    ("rules", {"enable_subtitle_edit": False}, False), ("rules", {"enable_subtitle_edit": False}, True),
    ("rules", {"enable_unambiguous_fixes": False}, False),
    ("rules", {"enable_dictionary_validation": False}, False), ("rules", {"enable_dictionary_validation": False}, True),
    ("rules", {"low_confidence_threshold": 95.0}, False), ("rules", {"low_confidence_threshold": 95.0}, True),
    ("rules", {"low_confidence_threshold": 95.0, "enable_confidence_fixes": False}, False),
    ("rules", {"cleanup_enabled": False, "enable_dictionary_validation": False}, False),
    ("no_se", DEFAULT, False), ("empty_se", DEFAULT, False), ("empty_se", DEFAULT, True), ("odd", DEFAULT, False),
]


def run(name: str, settings: dict, with_machine: bool) -> dict:
    work = WORK / name
    if work.exists():
        shutil.rmtree(work)
    shutil.copytree(FOLDERS / name, work)
    lines = LINES if name == "rules" else OTHER_LINES[name]
    real_exists, real_available = enchant.dict_exists, postprocess.ENCHANT_AVAILABLE
    if not with_machine:
        enchant.dict_exists = lambda tag: False
        postprocess.ENCHANT_AVAILABLE = False
    try:
        dictionaries.get_dictionaries(work)
        processor = postprocess.OCRPostProcessor(postprocess.PostProcessConfig(**settings))
    finally:
        enchant.dict_exists, postprocess.ENCHANT_AVAILABLE = real_exists, real_available
    out = []
    for text, confidence in lines:
        try:
            result = processor.process(text, confidence=confidence, timestamp="0:00:01.00")
        except Exception as error:  # noqa: BLE001 - the pipeline catches everything and keeps the line as read
            out.append({"error": type(error).__name__})
            continue
        out.append({"text": result.text, "fixes": [[k, v] for k, v in result.fixes_applied.items()], "unknown": sorted(result.unknown_words),
                    "modified": result.was_modified})
    stats = processor.validation_manager.get_stats()
    expected = {"lines": out, "spell_checker": processor.dictionary is not None, "se_corrector": processor.se_corrector is not None,
                "unknown_seen": sorted(stats.unknown_words), "validated": stats.total_validated,
                "made": sorted(p.name for p in work.iterdir() if not (FOLDERS / name / p.name).exists())}
    return {"folder": name, "config": settings, "machine": with_machine, "lines": lines, "expected": expected}


def main() -> None:
    make_folders()
    runs = [run(*r) for r in RUNS]
    target = ROOT / "tests" / "data" / "ocr_fixups.json"
    target.write_text(json.dumps({"machine": machine(), "runs": runs}, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"{len(runs)} runs over {len({r['folder'] for r in runs})} folders -> {target} ({target.stat().st_size // 1024} KiB)")
    for r in runs:
        lines = r["expected"]["lines"]
        fixes: dict[str, int] = {}
        for line in lines:
            for name, count in line.get("fixes", []):
                kind = name.split(":")[0] + (":" + name.split(":")[1].split(" ")[0] if name.startswith("SE:") else "") if name.startswith(("SE:", "regex:")) else (
                    "garbage" if name.startswith("garbage") else "low conf" if name.endswith("(low conf)") else "rule")
                fixes[kind] = fixes.get(kind, 0) + count
        print(f"  {r['folder']:9s} {'machine' if r['machine'] else 'plain  '} {json.dumps(r['config']):75s} lines {len(lines)}, changed {sum(l.get('modified', False) for l in lines)}, "
              f"raised {sum('error' in l for l in lines)}, with unknown words {sum(bool(l.get('unknown')) for l in lines)}; fixes {fixes}")


if __name__ == "__main__":
    main()
