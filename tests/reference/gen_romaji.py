"""Reference for src/ocr/romaji (the dictionary editor's Romaji tab: kana
written in Latin letters, the JMdict file read, the romaji list made of it,
the tab's status lines): the Python app's own code gives the answers.

    cd tests/reference && QT_QPA_PLATFORM=offscreen <python with the app's packages> gen_romaji.py

Writes two files:

  src/ocr/romaji_tables.inc   the kana table and the words added to every
                              list, taken out of the Python module itself
                              (KanaToRomaji's three tables put together as
                              it puts them, RomajiDictionary's particles)
  tests/data/romaji.json      what the Python code makes of the cases below

The cases:

  convert   texts through KanaToRomaji.convert, and the word the JMdict
            reader makes of each (lower case; none when it is no word:
            not all letters, or shorter than three)
  builds    OCR folders with a JMdict_e.gz in them (or none) through
            RomajiDictionary.build_dictionary: its answer, the progress it
            reports, the list file it writes. The download is made to fail:
            nothing is fetched by this script.
  status    OCR folders as the Python window's Romaji tab shows them (the
            tab itself, built off screen)

No real JMdict is in the cases; a made one of 20,500 entries stands for a
long file (romaji_samples.py writes it from two numbers).
"""

import base64
import hashlib
import json
import os
import random
import shutil
import sys
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "python"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

from PySide6.QtWidgets import QApplication  # noqa: E402

from romaji_samples import cache_bytes  # noqa: E402
from vsg_core.subtitles.ocr import romaji_dictionary  # noqa: E402
from vsg_core.subtitles.ocr.dictionaries import OCRDictionaries  # noqa: E402
from vsg_core.subtitles.ocr.romaji_dictionary import JMdictParser, KanaToRomaji, RomajiDictionary  # noqa: E402
from vsg_qt.ocr_dictionary_dialog import ui  # noqa: E402

OUT = ROOT / "tests" / "data" / "romaji.json"
TABLES = ROOT / "src" / "ocr" / "romaji_tables.inc"
WORK = ROOT / "build" / "reference-work" / "romaji"
XML = '<?xml version="1.0" encoding="UTF-8"?>\n'

# nothing is fetched: the download answers that it failed
RomajiDictionary.download_jmdict = lambda self, progress_callback=None: False


def c_text(text: str) -> str:
    return '"' + "".join(f"\\x{b:02x}" if b >= 0x80 else chr(b) for b in text.encode("utf-8")).replace('""', '" "') + '"'


def write_tables(converter: KanaToRomaji, extra: set) -> None:
    lines = ["// Made by tests/reference/gen_romaji.py from python/vsg_core/subtitles/ocr/romaji_dictionary.py: do not edit.", "",
             "// KanaToRomaji's table (its digraphs, hiragana and katakana put together): a kana, or two that are read",
             "// as one, and how it is written in Latin letters. The small tsu and the long vowel mark have no letters",
             "// of their own: the reader gives them theirs.",
             f"const KanaRow kKana[{len(converter.kana_map)}] = {{"]
    for kana, romaji in converter.kana_map.items():
        lines.append(f"    {{{c_text(kana)}, \"{romaji}\"}}, // {kana}")
    lines += ["};", "", "// RomajiDictionary._get_common_particles: the words every list gets beside JMdict's (particles, name",
              "// endings, words often heard in anime).", f"const char *const kRomajiExtra[{len(extra)}] = {{"]
    row = "   "
    for word in sorted(extra):
        if len(row) + len(word) + 4 > 116:
            lines.append(row)
            row = "   "
        row += f' "{word}",'
    lines += [row, "};", ""]
    TABLES.write_text("\n".join(lines), encoding="utf-8")


def convert_cases(converter: KanaToRomaji) -> list:
    keys = list(converter.kana_map)
    texts = list(keys)
    texts += [s + k for s in "っッ" for k in keys] + [k + "ー" for k in keys] + ["ー" + k for k in keys[:40]]
    texts += ["", "っ", "ッ", "ー", "ーー", "あっ", "あッ", "ッー", "ーあ", "あーー", "あー・ー", "っa", "かっ漢", "っっか", "あっー", "んー", "きゃっきゃ",
              "がっこう", "コーヒー", "ラーメン", "ヴァイオリン", "てぃー", "ゐゑ", "ゔぁ", "ヶ月", "々", "abc", "ABC", "Ａｂｃ", "a b", "あ い", "あ・い", "あ-い", "あ1い",
              "すごい", "かわいい", "ありがとう", "アニメ", "あい", "あ", "ん", "んん", "んんん", "っか", "かっ", "か漢字", "ｱｲｳ", "ゟ", "ー漢", "漢ー", "aー", "eー", "bー", "Aー",
              "あ\nい", " あい ", "あ　い", "ぢゃ", "ヂュ", "しぇ", "ティ", "ファン", "ウィ", "クヮ", "ゎ", "ぁぃぅぇぉ", "ァィゥェォ", "ゃゅょ", "ャュョ", "𛀀", "😀あい",
              "İい", "ÉCLAIR", "ǅあ", "ﬁあ", "ßあ"]
    rng = random.Random(20261204)
    pool = keys * 3 + list("っッーー・") * 12 + list("aeiouKZ3- 漢字々") + ["ゐ", "ヶ", "ゔ", "Ａ"]
    for _ in range(3000):
        texts.append("".join(rng.choice(pool) for _ in range(rng.randint(1, 9))))
    out = []
    for text in texts:
        romaji = converter.convert(text)
        # (JMdictParser.parse_file's test of a reading)
        word = romaji.lower() if romaji and romaji.isalpha() and len(romaji) >= 3 else None
        out.append([text, romaji, word])
    return out


USUAL = XML + """<!DOCTYPE JMdict [
<!ELEMENT JMdict (entry*)>
<!ENTITY n "noun (common) (futsuumeishi)">
<!ENTITY uk "word usually written using kana alone">
<!ENTITY kana "えんてぃてぃ">
]>
<!-- a made JMdict -->
<JMdict>
<entry>
<ent_seq>1000000</ent_seq>
<k_ele><keb>学校</keb></k_ele>
<r_ele><reb>がっこう</reb></r_ele>
<sense><pos>&n;</pos><gloss>school</gloss></sense>
</entry>
<entry>
<ent_seq>1000010</ent_seq>
<r_ele><reb>コーヒー</reb><re_pri>ichi1</re_pri></r_ele>
<r_ele><reb>  こーひー
</reb></r_ele>
<r_ele><reb>かひ</reb></r_ele>
<sense><misc>&uk;</misc><gloss>coffee</gloss></sense>
</entry>
<entry><r_ele><reb>あ</reb></r_ele><r_ele><reb>ああ</reb></r_ele><r_ele><reb>い・ろ・は</reb></r_ele><r_ele><reb>いろは</reb><reb>にほへ</reb></r_ele></entry>
<entry><r_ele></r_ele><r_ele><reb></reb></r_ele><r_ele><reb>   </reb></r_ele><r_ele><reb><b>ふとじ</b>あと</reb></r_ele><r_ele><reb>まえ<b>なか</b>うしろ</reb></r_ele></entry>
<entry><sense><r_ele><reb>ふかい</reb></r_ele></sense><r_ele><other><reb>まご</reb></other></r_ele><reb>そと</reb></entry>
<entry><r_ele><reb>&kana;</reb></r_ele><r_ele><reb>ゐど</reb></r_ele><r_ele><reb>ヴァイオリン</reb></r_ele><r_ele><reb>ヶ月</reb></r_ele></entry>
<entry><r_ele><reb>ABC</reb></r_ele><r_ele><reb>Ｆａｎ</reb></r_ele><r_ele><reb>あ1い</reb></r_ele><r_ele><reb>ひと つ</reb></r_ele><r_ele><reb><![CDATA[しーでーた]]></reb></r_ele></entry>
<entry><r_ele><reb>そとがわ</reb></r_ele><entry><r_ele><reb>うちがわ</reb></r_ele></entry><r_ele><reb>あとから</reb></r_ele></entry>
<r_ele><reb>だれのでもない</reb></r_ele>
<other><entry><r_ele><reb>ふかいところ</reb></r_ele></entry></other>
<entry xmlns:x="urn:x"><x:r_ele><reb>なまえくうかん</reb></x:r_ele><r_ele><x:reb>なまえ</x:reb><reb>ふつう</reb></r_ele></entry>
<entry><r_ele><reb>すごい</reb></r_ele><r_ele><reb>スゴイ</reb></r_ele></entry>
</JMdict>
"""


def build_cases() -> list:
    out = []

    def case(name, cache=None, files=None):
        out.append({"name": name, "cache": cache, "files": files or {}})

    case("no JMdict in the folder: the download is asked for, and fails here")
    case("a made JMdict: entities, readings in odd places, nested entries, names with a namespace", {"xml": USUAL})
    case("the same with Windows line ends", {"xml": USUAL.replace("\n", "\r\n")})
    case("a list that is there is written over; the other files stay", {"xml": USUAL},
         {"romaji_dictionary.txt": "# old\nfurui\n", "names.txt": "Tanaka\n"})
    case("no entries: the list is the added words alone", {"xml": XML + "<JMdict></JMdict>"})
    case("an entry element is the document itself", {"xml": XML + "<entry><r_ele><reb>ひとつだけ</reb></r_ele></entry>"})
    case("20,500 entries: progress every 10,000", {"recipe": {"entries": 20500, "seed": 7}})
    case("exactly 10,000 entries", {"recipe": {"entries": 10000, "seed": 8}})
    case("not well-formed: a tag that does not close", {"xml": XML + "<JMdict>\n<entry><r_ele><reb>がっこう</reb></r_ele></entry>\n<entry><r_ele><reb>だめ</r_ele></entry>\n</JMdict>"},
         {"romaji_dictionary.txt": "# old\nfurui\n"})
    case("not well-formed: cut off in the middle", {"xml": XML + "<JMdict>\n<entry><r_ele><reb>がっこう</reb></r_ele></entry>\n<entry><r_ele>"})
    case("an entity that is not declared", {"xml": XML + "<JMdict><entry><r_ele><reb>&nothere;</reb></r_ele></entry></JMdict>"})
    case("no document at all", {"xml": ""})
    case("not a gzip file", {"bytes": base64.b64encode((XML + "<JMdict></JMdict>").encode()).decode()})
    whole = cache_bytes({"xml": USUAL})
    case("a gzip file cut short", {"bytes": base64.b64encode(whole[:len(whole) // 2]).decode()})
    case("a gzip file with a wrong checksum", {"bytes": base64.b64encode(whole[:-8] + bytes(4) + whole[-4:]).decode()})
    from romaji_samples import gzipped
    case("text that is not UTF-8 inside", {"bytes": base64.b64encode(gzipped((XML + "<JMdict><entry><r_ele><reb>").encode() + b"\xe3\x81" +
                                                                         "</reb></r_ele></entry></JMdict>".encode())).decode()})
    case("two gzip members one after the other", {"bytes": base64.b64encode(
        gzipped((XML + "<JMdict><entry><r_ele><reb>はじめ</reb></r_ele></entry>").encode()) +
        gzipped("<entry><r_ele><reb>おわり</reb></r_ele></entry></JMdict>".encode())).decode()})
    case("a byte order mark before the document", {"bytes": base64.b64encode(gzipped(b"\xef\xbb\xbf" + (XML + "<JMdict><entry><r_ele><reb>ぼむつき</reb></r_ele></entry></JMdict>").encode())).decode()})
    return out


LISTS = {"word_lists": [
    {"name": "User Dictionary", "source": "user", "order": 10, "file_path": "user_dictionary.txt"},
    {"name": "Romaji", "source": "built", "enabled": True, "validates_known": False, "protects_from_fix": False,
     "accepts_as_fix_result": False, "order": 60, "file_path": "romaji_dictionary.txt"}]}


def romaji_flags(validates, protects, accepts):
    lists = json.loads(json.dumps(LISTS))
    lists["word_lists"][1].update(validates_known=validates, protects_from_fix=protects, accepts_as_fix_result=accepts)
    return json.dumps(lists)


def status_cases() -> list:
    out = []

    def case(name, files):
        out.append({"name": name, "files": files})

    case("a new folder: nothing built", {})
    case("a list and the JMdict file", {"romaji_dictionary.txt": "# Romaji Dictionary\n\narigatou\nsugoi\nkawaii\n", "JMdict_e.gz": b"anything"})
    case("a list, no JMdict file", {"romaji_dictionary.txt": "arigatou\nsugoi\n"})
    case("a list with no words: comments and empty lines", {"romaji_dictionary.txt": "# only this\n\n   \n#word\n"})
    case("an empty list file", {"romaji_dictionary.txt": ""})
    case("the JMdict file alone", {"JMdict_e.gz": b""})
    case("a list that is not UTF-8", {"romaji_dictionary.txt": b"sugoi\ncaf\xe9\nkawaii\n"})
    case("words in both cases, twice, with spaces and other line ends",
         {"romaji_dictionary.txt": "Sugoi\r\nsugoi\rSUGOI\n  kawaii  \nkawaii\n#no\nİzmir\nizmir\n"})
    case("1,234 words", {"romaji_dictionary.txt": "".join(f"word{i}\n" for i in range(1234))})
    case("the Romaji list with every tick off", {"ocr_config.json": romaji_flags(False, False, False)})
    case("the Romaji list with every tick on", {"ocr_config.json": romaji_flags(True, True, True)})
    case("the Romaji list protecting only", {"ocr_config.json": romaji_flags(False, True, False)})
    case("the Romaji list validating and accepted", {"ocr_config.json": romaji_flags(True, False, True)})
    case("no Romaji list in the settings", {"ocr_config.json": json.dumps({"word_lists": LISTS["word_lists"][:1]})})
    case("a settings file that is no JSON", {"ocr_config.json": "{ nope"})
    return out


def short(value):
    """A long list of words, or a large file (base64), as its size and its SHA-256: the test takes the same of the native one."""
    if isinstance(value, list) and len(value) > 200:
        return {"count": len(value), "sha256": hashlib.sha256("\n".join(value).encode("utf-8")).hexdigest()}
    if isinstance(value, str) and len(value) > 20000:
        data = base64.b64decode(value)
        return {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
    return value


def files_of(folder: Path) -> dict:
    return {p.relative_to(folder).as_posix(): base64.b64encode(p.read_bytes()).decode() for p in sorted(folder.rglob("*")) if p.is_file()}


def tab_labels(folder: Path) -> dict:
    tab = ui.RomajiTab(OCRDictionaries(folder))
    return {"status": tab.status_label.text(), "button": tab.build_btn.text(), "words": tab.word_count_label.text(),
            "path": tab.dict_path_label.text().replace(str(folder), "<ocr>"), "cache": tab.jmdict_status_label.text(),
            "config": tab.config_status_label.text()}


def main() -> None:
    QApplication.instance() or QApplication([])
    if WORK.exists():
        shutil.rmtree(WORK)
    converter = KanaToRomaji()
    extra = RomajiDictionary(WORK / "probe")._get_common_particles()
    write_tables(converter, extra)

    builds = []
    for number, case in enumerate(build_cases()):
        folder = WORK / "build" / str(number)
        folder.mkdir(parents=True)
        for name, data in case["files"].items():
            (folder / name).write_bytes(data.encode("utf-8"))
        if case["cache"] is not None:
            (folder / "JMdict_e.gz").write_bytes(cache_bytes(case["cache"]))
        before = files_of(folder)
        progress = []
        ok, message = RomajiDictionary(folder).build_dictionary(lambda status, current, total: progress.append([status, current, total]))
        after = files_of(folder)
        words = None
        if ok:
            # what the reader alone gives of the file (the list has the added words too)
            words = sorted(JMdictParser(converter).parse_file(folder / "JMdict_e.gz"))
        builds.append({"name": case["name"], "cache": case["cache"], "files": {n: base64.b64encode(d.encode()).decode() for n, d in case["files"].items()},
                       "ok": ok, "message": message.replace(str(folder), "<ocr>"), "progress": progress, "read": short(words),
                       "changed": {n: short(after.get(n)) for n in sorted(set(before) | set(after)) if before.get(n) != after.get(n)},
                       "labels": tab_labels(folder)})

    status = []
    for number, case in enumerate(status_cases()):
        folder = WORK / "status" / str(number)
        folder.mkdir(parents=True)
        for name, data in case["files"].items():
            (folder / name).write_bytes(data if isinstance(data, bytes) else data.encode("utf-8"))
        before = files_of(folder)
        labels = tab_labels(folder)
        after = files_of(folder)
        status.append({"name": case["name"], "files": before, "labels": labels, "made": sorted(set(after) - set(before))})

    data = {"python": sys.version.split()[0], "extra_words": len(extra), "kana": len(converter.kana_map),
            "convert": convert_cases(converter), "builds": builds, "status": status}
    OUT.write_text(json.dumps(data, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    print(f"{len(data['convert'])} texts, {len(builds)} builds, {len(status)} folders shown -> {OUT}")
    print(f"{len(converter.kana_map)} kana and {len(extra)} added words -> {TABLES}")


if __name__ == "__main__":
    main()
