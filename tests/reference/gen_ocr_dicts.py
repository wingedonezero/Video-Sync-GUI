"""Reference for src/ocr/word_lists, dictionaries and subtitle_edit (the OCR
folder's files read, and which words are known, protected, or good results
of a fix): the Python app's own code gives the answers.

    cd tests/reference && <python with the app's packages> gen_ocr_dicts.py

Writes OCR folders to tests/data/ocr_dicts/ (a usual one, one with its own
ocr_config.json, one whose every file is broken, one with odd JSON, an empty
one) and tests/data/ocr_dicts.json: for each folder what the Python code
reads out of it (the rules, the word lists, Subtitle Edit's lists, the files
it makes when they are missing) and what its ValidationManager answers for
a list of words, twice:

  plain     without a spell checker and with no other languages: the same
            on every machine
  machine   with this machine's enchant (English, and the other languages
            it has): compared only where the dictionaries are the ones the
            reference was made with (as in gen_ocr_tools.py)

The folders are copied before they are read, since reading one makes its
missing files. `vsg-unit ocr-dicts` must give the same.
"""

import hashlib
import json
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import enchant  # noqa: E402

from gen_ocr_tools import machine  # noqa: E402
from vsg_core.subtitles.ocr import word_lists  # noqa: E402
from vsg_core.subtitles.ocr.dictionaries import OCRDictionaries  # noqa: E402
from vsg_core.subtitles.ocr.subtitle_edit import SubtitleEditParser, load_se_config  # noqa: E402

FOLDERS = ROOT / "tests" / "data" / "ocr_dicts"
WORK = ROOT / "build" / "reference-work" / "ocr_dicts"
BOM = b"\xef\xbb\xbf"
XML = '<?xml version="1.0" encoding="utf-8"?>\n'

WORDS = ["Senpai", "senpai", "SENPAI", "Kohai", "kohai", "Zzyzx", "Éclair", "éclair", "ÉCLAIR", "Tanaka", "tanaka", "Satō", "Bill", "bill", "Black",
         "arigatou", "Arigatou", "sugoi", "onee", "chan", "Onee-chan", "onee-chan", "Onee-Senpai", "Nee-san", "well-known", "a-", "-a", "a--b", "sugoi-zzz", "hello",
         "Hello", "helo", "teh", "okay", "Okay", "nested", "direct", "ugh", "Ugh", "Dr.", "splitword", "Extra", "extra", "customword", "deepword", "ciao", "bonjour",
         "Straße", "hola", "unknownzz", "word with space", "#hidden", "AT&T", "at&t", "O'Brien", "notes", "missing", "x", "İ", "﻿bomword", "bomword",
         "ΣΟΦΟΣ", "σοφος"]


def write(folder: Path, name: str, data) -> None:
    path = folder / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data if isinstance(data, bytes) else data.encode("utf-8"))


def usual_files(folder: Path) -> None:
    write(folder, "user_dictionary.txt", "# User Dictionary\nSenpai\n  Kohai  \n\nsenpai\nZzyzx\r\nÉclair\nonee\rchan\n#hidden\nword with space\nΣΟΦΟΣ")
    write(folder, "names.txt", BOM + "bomword\n# names\nTanaka\nSatō\nBill\nİ\n".encode())
    write(folder, "romaji_dictionary.txt", "arigatou\nsugoi\nbaka\nonee\n")
    write(folder, "replacements.json", json.dumps({"version": 1, "rules": [
        {"pattern": "|'ve", "replacement": "I've", "type": "literal", "confidence_gated": False, "enabled": True, "description": ""},
        {"pattern": "(?<!\\.)\\.\\.(?!\\.)", "replacement": "...", "type": "regex", "confidence_gated": False, "enabled": True, "description": "two dots"},
        {"pattern": "vou", "replacement": "you", "type": "word"},
        {"pattern": "l", "replacement": "I", "type": "word_start", "enabled": False},
        {"pattern": "rn", "replacement": "m", "type": "word_middle", "confidence_gated": True},
        {"pattern": "é", "replacement": "e", "type": "word_end", "enabled": 1, "confidence_gated": 0, "unknown_key": [1, 2]},
        {},
        {"pattern": "x", "enabled": "", "confidence_gated": "yes", "description": "enabled and gated written as texts"},
        {"pattern": "y", "enabled": None, "confidence_gated": [0]},
    ]}, indent=2, ensure_ascii=False))
    write(folder, "subtitle_edit_config.json", json.dumps({"ocr_fix_enabled": True, "names_enabled": True, "no_break_enabled": True, "spell_words_enabled": True,
                                                           "word_split_enabled": True, "interjections_enabled": True}, indent=2))
    se = "subtitleedit/"
    write(folder, se + "eng_OCRFixReplaceList.xml", BOM + (XML + """<OCRFixReplaceList>
	<WholeWords>
		<Word from="tñere" to="there" />
		<Word from="&quot;l" to="&quot;I" />
		<Word to="no from" />
		<Word from="" to="empty from" />
		<Word from="only from" />
		<Other from="not a Word" to="x" />
	</WholeWords>
	<PartialWordsAlways><WordPart from="¸" to="," /></PartialWordsAlways>
	<PartialWords><WordPart from="IVI" to="M" /><Word from="ignored" to="x" /></PartialWords>
	<PartialLines><LinePart from=" l " to=" I " /><WordPart from="wp" to="WP" /></PartialLines>
	<PartialLinesAlways><WordPart from="first word part" to="1" /><LinePart from="then line part" to="2" /></PartialLinesAlways>
	<BeginLines><Beginning from="lt " to="It " /><Line from="l " to="I " /></BeginLines>
	<EndLines><Ending from=" lt" to=" It" /><Line from="," to="." /></EndLines>
	<WholeLines><Line from="H ey." to="Hey." /></WholeLines>
	<RegularExpressions>
		<RegEx find="(\\p{Ll})\\s+,\\s*" replaceWith="$1, " />
		<Regex find="\\bI\\b" replaceWith="l" />
		<Regex replaceWith="no find" />
	</RegularExpressions>
	<WholeWords><Word from="second section" to="not read" /></WholeWords>
</OCRFixReplaceList>""").encode())
    write(folder, se + "xyz_OCRFixReplaceList.xml", XML + '<OCRFixReplaceList><WholeWords><Word from="zwei" to="two" /></WholeWords>'
          '<RegularExpressions><Regex find="a+" replaceWith="a" /></RegularExpressions></OCRFixReplaceList>')
    write(folder, se + "en_names.xml", BOM + (XML + "<!-- names -->\n<names>\n\t<blacklist>\n\t\t<name>Bill</name>\n\t\t<name> Black </name>\n\t</blacklist>\n\t<name>AT&amp;T</name>\n"
                                              "\t<name>Tanaka</name>\n\t<name>Bill</name>\n\t<name>black</name>\n\t<name>Black</name>\n\t<name>\n  O'Brien\n</name>\n\t<name> </name>\n"
                                              "\t<group><name>Deepname</name></group>\n</names>\n").encode())
    write(folder, se + "names.xml", XML + "<names><name>Kohai</name><blacklist><name>Late</name></blacklist><blacklist><name>Second</name></blacklist></names>")
    write(folder, se + "en_US_se.xml", XML + "<words>\n  <word>okay</word>\n  <word>Direct</word>\n  <group><word>Nested</word></group>\n  <word> </word>\n  <word></word>\n"
                                             "  <word>two<b>bold</b>after</word>\n</words>")
    write(folder, se + "en_interjections_se.xml", XML + "<interjections><word>Ugh</word><word>Hmm</word></interjections>")
    write(folder, se + "En_Interjections_Extra.XML", XML + "<interjections><word>Whoa</word></interjections>")
    write(folder, se + "en_NoBreakAfterList.xml", XML + "<NoBreakAfterList><Item>Dr.</Item><Item> Mr. </Item><Item></Item><item>lower case tag</item></NoBreakAfterList>")
    write(folder, se + "eng_WordSplitList.txt", "# split words\r\nsplitword\r\n  another  \r\n\r\nSplitWord\n")
    write(folder, se + "README.md", "not one of the lists\n")


def make_folders() -> list[str]:
    if FOLDERS.exists():
        shutil.rmtree(FOLDERS)
    usual = FOLDERS / "usual"
    usual_files(usual)

    configured = FOLDERS / "configured"
    usual_files(configured)
    write(configured, "extra_words.txt", "Extra\ncustomword\n")
    write(configured, "custom.xml", XML + "<any><word>Deepword</word><x><y><word>Customword</word></y></x></any>")
    write(configured, "notes.md", "notes\n")
    lists = [
        {"name": "System Dictionary", "source": "system", "enabled": False, "order": 0},
        {"name": "Names", "source": "user", "order": 5, "file_path": "names.txt"},
        {"name": "User Dictionary", "source": "user", "order": 10, "file_path": "user_dictionary.txt", "validates_known": False, "protects_from_fix": True,
         "accepts_as_fix_result": True},
        {"name": "Extra", "source": "user", "order": 15, "file_path": "extra_words.txt", "accepts_as_fix_result": False},
        {"name": "SE Names", "source": "se", "order": 40, "file_path": "subtitleedit/en_names.xml"},
        {"name": "Other Names", "source": "se", "order": 41, "file_path": "subtitleedit/NAMES.XML"},
        {"name": "Custom XML", "source": "se", "order": 42, "file_path": "custom.xml", "protects_from_fix": False},
        {"name": "Notes", "source": "user", "order": 43, "file_path": "notes.md"},
        {"name": "Missing", "source": "user", "order": 44, "file_path": "missing.txt"},
        {"name": "No File", "source": "built", "order": 45, "file_path": None},
        {"name": "Romaji", "source": "built", "order": 60, "file_path": "romaji_dictionary.txt", "enabled": False},
        {"name": "Romaji", "source": "built", "order": -3, "file_path": "romaji_dictionary.txt", "validates_known": 1, "protects_from_fix": 0, "accepts_as_fix_result": ""},
        {"source": "user", "file_path": "extra_words.txt", "enabled": [], "unknown_key": True},
        {"name": "Late Split", "order": 1234567, "file_path": "subtitleedit/eng_WordSplitList.txt"},
    ]
    write(configured, "ocr_config.json", json.dumps({"word_lists": lists}, indent=2))
    write(configured, "subtitle_edit_config.json", json.dumps({"ocr_fix_enabled": True, "names_enabled": False, "word_split_enabled": 0, "spell_words_enabled": "",
                                                               "interjections_enabled": 1}))

    broken = FOLDERS / "broken"
    write(broken, "replacements.json", '{"version": 1, "rules": [')
    write(broken, "ocr_config.json", "{")
    write(broken, "subtitle_edit_config.json", "[true, false]")
    write(broken, "names.txt", b"Tanaka\nSat\xf4\nBill\n")
    # a list that ends inside a character: every whole line before it is read by the line-by-line reader
    write(broken, "user_dictionary.txt", b"Senpai\nKohai\r\nlast line \xe2\x82")
    # 30,000 bytes of words with one bad byte at 20,000: the line-by-line reader keeps what stands before byte 16,384
    words = b"".join(b"word%05d\n" % i for i in range(3334))
    write(broken, "romaji_dictionary.txt", words[:20000] + b"\xff" + words[20001:30000])
    se = "subtitleedit/"
    write(broken, se + "en_names.xml", XML + "<names><name>Unclosed</names>")
    write(broken, se + "en_US_se.xml", "not xml at all")
    write(broken, se + "eng_OCRFixReplaceList.xml", XML + '<OCRFixReplaceList><WholeWords><Word from="a" to="b"></WholeWords></OCRFixReplaceList>')
    write(broken, se + "en_interjections_se.xml", b"")
    write(broken, se + "en_NoBreakAfterList.xml", XML + "<NoBreakAfterList><Item>AT&T</Item></NoBreakAfterList>")
    write(broken, se + "eng_WordSplitList.txt", b"split\xc3\x28word\n")

    odd = FOLDERS / "odd_json"
    write(odd, "replacements.json", BOM + json.dumps({"rules": [{"pattern": "a", "replacement": "b"}]}).encode())
    write(odd, "ocr_config.json", json.dumps({"other": 1}))
    write(odd, "subtitle_edit_config.json", json.dumps({"ocr_fix_enabled": None, "names_enabled": [], "no_break_enabled": {"a": 1}, "extra": 5}))
    write(odd, "user_dictionary.txt", "one\ntwo\x0bthree\x0cfour\x1cfive\x85six seven\n")
    write(odd, "subtitleedit/eng_WordSplitList.txt", "one\x0btwo three\n")

    rules_text = FOLDERS / "rules_not_a_list"
    write(rules_text, "replacements.json", json.dumps({"rules": "abc"}))
    write(rules_text, "ocr_config.json", json.dumps({"word_lists": {"name": "x"}}))

    (FOLDERS / "empty").mkdir(parents=True)
    (FOLDERS / "empty" / ".keep").write_text("")
    return ["usual", "configured", "broken", "odd_json", "rules_not_a_list", "empty"]


class InNameOrder(SubtitleEditParser):
    """The files of each kind in the order of their names, as the native reader takes them (the Python one goes by the file system's)."""

    def get_available_files(self):
        return {kind: sorted(paths) for kind, paths in super().get_available_files().items()}


def digest(words) -> list:
    ordered = sorted(words)
    return [len(ordered), hashlib.sha256("\n".join(ordered).encode("utf-8")).hexdigest(), ordered if len(ordered) <= 80 else ordered[:5]]


def rule(r) -> list:
    return [r.from_text, r.to_text, r.rule_type]


def read(name: str, with_machine: bool) -> dict:
    work = WORK / name
    if work.exists():
        shutil.rmtree(work)
    shutil.copytree(FOLDERS / name, work)
    before = {p.name for p in work.iterdir()}
    d = OCRDictionaries(work)
    rules = [[r.pattern, r.replacement, r.rule_type, bool(r.confidence_gated), bool(r.enabled), r.description] for r in d.load_replacements()]
    made = {p.name: p.read_text(encoding="utf-8") for p in sorted(work.iterdir()) if p.name not in before}
    se_dir = work / "subtitleedit"
    parser = InNameOrder(se_dir)
    se = parser.load_all(load_se_config(work))
    out = {
        "rules": rules, "user_words": sorted(d.load_user_dictionary()), "names": sorted(d.load_names()), "made": made,
        "se_files": {kind: [p.name for p in paths] for kind, paths in parser.get_available_files().items()},
        "se": {"whole_lines": [rule(r) for r in se.whole_lines], "partial_lines_always": [rule(r) for r in se.partial_lines_always],
               "partial_lines": [rule(r) for r in se.partial_lines], "begin_lines": [rule(r) for r in se.begin_lines], "end_lines": [rule(r) for r in se.end_lines],
               "whole_words": [rule(r) for r in se.whole_words], "partial_words_always": [rule(r) for r in se.partial_words_always],
               "partial_words": [rule(r) for r in se.partial_words], "regex_rules": [rule(r) for r in se.regex_rules],
               "names": sorted(se.names), "names_blacklist": sorted(se.names_blacklist), "no_break_after": sorted(se.no_break_after),
               "spell_words": sorted(se.spell_words), "interjections": sorted(se.interjections), "word_split_list": sorted(se.word_split_list),
               "all_valid_words": sorted(se.get_all_valid_words()), "replacement_count": se.get_replacement_count()},
    }

    def answers(spell_checker) -> dict:
        manager = word_lists.initialize_validation_manager(work, spell_checker=spell_checker)
        lists = [[wl.config.name, wl.config.source, bool(wl.config.enabled), bool(wl.config.validates_known), bool(wl.config.protects_from_fix),
                  bool(wl.config.accepts_as_fix_result), wl.config.order, wl.config.file_path, digest(wl.words)] for wl in manager.get_word_lists()]
        asked = []
        for word in WORDS:
            known = manager.is_known_word(word, track_stats=True)
            asked.append([word, known.is_known, known.source_name, known.is_protected, manager.is_protected_word(word), manager.is_valid_fix_result(word)])
        stats = manager.get_stats()
        return {"lists": lists, "summary": manager.get_list_summary(), "asked": asked, "protection_languages": sorted(manager.protection_checkers),
                "stats": [stats.total_validated, sorted(stats.by_source.items()), stats.unknown_words, stats.get_summary()]}

    real_exists = enchant.dict_exists
    enchant.dict_exists = lambda tag: False
    try:
        out["plain"] = answers(None)
    finally:
        enchant.dict_exists = real_exists
    if with_machine:
        out["machine"] = answers(enchant.Dict("en_US"))
    return out


def main() -> None:
    names = make_folders()
    cases = [{"folder": name, "expected": read(name, name in ("usual", "configured"))} for name in names]
    target = ROOT / "tests" / "data" / "ocr_dicts.json"
    target.write_text(json.dumps({"words": WORDS, "machine": machine(), "cases": cases}, ensure_ascii=False) + "\n", encoding="utf-8")
    size = sum(p.stat().st_size for p in FOLDERS.glob("**/*") if p.is_file())
    known = sum(a[1] for c in cases for a in c["expected"]["plain"]["asked"])
    print(f"{len(cases)} folders ({size // 1024} KiB), {len(WORDS)} words asked of each; known without a spell checker: {known} of {len(cases) * len(WORDS)} "
          f"-> {target} ({target.stat().st_size // 1024} KiB)")
    for c in cases:
        e = c["expected"]
        print(f"  {c['folder']:18s} rules {len(e['rules'])}, user words {len(e['user_words'])}, names {len(e['names'])}, SE rules {e['se']['replacement_count']}, "
              f"lists {len(e['plain']['lists'])}, made {sorted(e['made'])}")


if __name__ == "__main__":
    main()
