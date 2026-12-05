"""Reference for two tools of src/ocr: the XML reader (xml.h, on expat) and
the spell checker (spell.h, on the host's enchant). Python's own give the
answers: xml.etree.ElementTree and pyenchant, which the Python app uses.

    cd tests/reference && <python with the app's packages> gen_ocr_tools.py

Writes tests/data/ocr_tools.json:
  * XML documents written here (Subtitle Edit's kinds of list, and everything
    an XML file can do that would change what is read: entities, CDATA,
    comments, namespaces, encodings, faults), each with the tree ElementTree
    makes of it, or the words of its ParseError;
  * what this machine's enchant answers for words in English and German:
    known or not, what it suggests, words added for a session. Those answers
    are the machine's (its checkers and dictionaries); the file records which
    it was made with, and the test is skipped on a machine with others.
"""

import hashlib
import json
import subprocess
import xml.etree.ElementTree as ET
from pathlib import Path

import enchant

ROOT = Path(__file__).resolve().parent.parent.parent
BOM = b"\xef\xbb\xbf"


def tree(element) -> list:
    return [element.tag, [[k, v] for k, v in element.attrib.items()], element.text or "", [tree(child) for child in element]]


def xml_cases() -> tuple[list, list]:
    head = '<?xml version="1.0" encoding="utf-8"?>\n'
    documents = {
        "names_list": BOM + (head + "<!-- names with their casing -->\n<names>\n\t<blacklist>\n\t\t<name>Bill</name>\n\t\t<name> Black </name>\n\t</blacklist>\n"
                             "\t<name>AT&amp;T</name>\n\t<name>Aarav</name>\n\t<name></name>\n\t<name>\n  O'Brien\n</name>\n</names>\n").encode(),
        "replace_list": BOM + (head + '<OCRFixReplaceList>\n\t<WholeWords>\n\t\t<Word from="tñere" to="there" />\n\t\t<Word from="&quot;l" to="&quot;I" />\n'
                               '\t\t<Word from="a&lt;b" to="a&gt;b" extra="x" />\n\t\t<Word to="only to" />\n\t</WholeWords>\n\t<RegularExpressions>\n'
                               '\t\t<RegEx find="(\\p{Ll})\\s+,\\s*" replaceWith="$1, " />\n\t\t<Regex find="&#x41;&#66;" replaceWith="" />\n\t</RegularExpressions>\n'
                               "</OCRFixReplaceList>").encode(),
        "spell_words": (head + "<words>\n  <word>okay</word>\n  <word>Senpai</word>\n  <group><word>nested</word></group>\n  <word>two<b>bold</b>after</word>\n</words>").encode(),
        "no_declaration": b"<a><b>one</b><b>two</b></a>",
        "empty_elements": b"<a><b/><c></c><d> </d><e>\n</e></a>",
        "text_and_tails": b"<a>before<b>inside</b>tail of b<c/>tail of c</a>",
        "comment_inside_text": b"<a>one<!-- gone -->two<b/>three<!-- x --></a>",
        "cdata": b"<a><![CDATA[1 < 2 & <b>not a tag</b>]]> and more</a>",
        "entities": b"<a x=\"&amp;&lt;&gt;&apos;&quot;\">&#65;&#x42;&#x1F600;&amp;amp;</a>",
        "own_entity": b"<!DOCTYPE a [<!ENTITY who \"World\"><!ENTITY twice \"&who;&who;\">]><a greet=\"Hello &who;\">&twice;</a>",
        "processing_instruction": b"<?xml version=\"1.0\"?><?style sheet?><a>x<?mid in?>y</a>",
        "attribute_order_and_space": b"<a  z='1'\n   y = \"2\"  x='a  b\tc\nd'/>",
        "default_namespace": b"<a xmlns=\"urn:one\"><b attr=\"v\">x</b></a>",
        "prefixed_namespace": b"<p:a xmlns:p=\"urn:one\" xmlns:q=\"urn:two\"><q:b p:attr=\"v\" plain=\"w\">x</q:b><c/></p:a>",
        "utf16_with_mark": "﻿<?xml version=\"1.0\" encoding=\"utf-16\"?><a n=\"é\">日本 \U0001f600</a>".encode("utf-16-le"),
        "utf16_big_end": "﻿<a>café</a>".encode("utf-16-be"),
        "latin1_declared": "<?xml version=\"1.0\" encoding=\"iso-8859-1\"?><a>café ÿ</a>".encode("latin-1"),
        "ascii_declared": b"<?xml version=\"1.0\" encoding=\"us-ascii\"?><a>plain</a>",
        "deep": b"<a>" + b"<b>" * 40 + b"x" + b"</b>" * 40 + b"</a>",
        "whitespace_around": b"\n\n  <a>x</a>\n\n",
        "newlines_made_one": b"<a>one\r\ntwo\rthree\nfour</a>",
        "same_names_nested": b"<word><word>inner</word><x><word>deep</word></x></word>",
        # faults
        "mismatched_tag": b"<a><b>x</a></b>",
        "never_closed": b"<a><b>x</b>",
        "empty_file": b"",
        "only_space": b"  \n ",
        "only_declaration": b"<?xml version=\"1.0\"?>",
        "text_after_root": b"<a/>junk",
        "two_roots": b"<a/><b/>",
        "undefined_entity": b"<a>&nope;</a>",
        "bare_ampersand": b"<a>AT&T</a>",
        "bare_less_than": b"<a>1 < 2</a>",
        "attribute_twice": b"<a x=\"1\" x=\"2\"/>",
        "attribute_without_quotes": b"<a x=1/>",
        "not_xml": b"just some text\n",
        "cut_in_a_tag": b"<a><b attr=\"v",
        "bad_utf8": b"<a>caf\xe9</a>",
        "control_character": b"<a>x\x01y</a>",
        "unbound_prefix": b"<p:a/>",
        "declaration_not_first": b"\n<?xml version=\"1.0\"?><a/>",
    }
    apart = {"windows_1252_declared": ("<?xml version=\"1.0\" encoding=\"windows-1252\"?><a>café €</a>".encode("cp1252"),
                                       "an encoding expat does not know itself: Python hands it one of its own codecs, the native reader refuses the file")}
    cases = []
    for name, data in documents.items():
        try:
            expected = {"tree": tree(ET.fromstring(data))}
        except ET.ParseError as e:
            expected = {"error": str(e)}
        cases.append({"name": name, "hex": data.hex(), "expected": expected})
    known = [{"name": name, "hex": data.hex(), "why": why, "python": {"tree": tree(ET.fromstring(data))}} for name, (data, why) in apart.items()]
    return cases, known


def machine() -> dict:
    """What this machine's enchant has: its dictionaries as it lists them, and the hunspell files the answers below come from."""
    listed = subprocess.run(["enchant-lsmod-2", "-list-dicts"], capture_output=True, text=True).stdout
    files = {}
    for name in ("en_US.aff", "en_US.dic", "de_DE.aff", "de_DE.dic"):
        path = Path("/usr/share/hunspell") / name
        files[name] = hashlib.sha256(path.read_bytes()).hexdigest() if path.exists() else None
    return {"dictionaries_sha256": hashlib.sha256(listed.encode()).hexdigest(), "hunspell_files": files, "enchant": enchant.get_enchant_version()}


def spell_case(language: str, session: list, words: list, suggest: list) -> dict:
    expected = {"opened": enchant.dict_exists(language)}
    if expected["opened"]:
        d = enchant.Dict(language)
        expected["provider"] = d.provider.name
        expected["before"] = [d.check(w) for w in words]
        for w in session:
            d.add_to_session(w)
        expected["after"] = [d.check(w) for w in words]
        expected["suggest"] = [d.suggest(w) for w in suggest]
    return {"language": language, "session": session, "words": words, "suggest": suggest, "expected": expected}


def main() -> None:
    cases, known = xml_cases()
    english = ["hello", "Hello", "HELLO", "hEllo", "helo", "teh", "the", "I'm", "don't", "dont", "well-known", "Onee-chan", "senpai", "Senpai", "Zzyzx", "zzyzx",
               "café", "cafe", "naïve", "colour", "color", "42", "3rd", "a", "I", "i", "Tokyo", "tokyo", "U.S.", "e.g.", "okay", "OK", "ok", "日本",
               "mis spelled", " hello", "hello ", "hello.", "…", "-", "'", "x" * 80]
    spell = [
        spell_case("en_US", ["Zzyzx", "senpai", "Onee-chan", "dont"], english, ["helo", "teh", "recieve", "definately", "Zzyzx", "qqqqzzzz", "hello", "wierd", "café"]),
        spell_case("de_DE", ["Quatschwort"], ["Hallo", "hallo", "Straße", "Strasse", "hello", "Quatschwort", "quatschwort", "Übung", "Ubung"], ["Halo", "Strase"]),
        spell_case("xx_XX", [], ["hello"], ["helo"]),
    ]
    languages = ["en_US", "en_GB", "en", "it_IT", "fr_FR", "de_DE", "es_ES", "pt_BR", "nl_NL", "xx_XX", "de", "EN_us"]
    exists = [[tag, enchant.dict_exists(tag)] for tag in languages]
    target = ROOT / "tests" / "data" / "ocr_tools.json"
    target.write_text(json.dumps({"xml": cases, "xml_known_differences": known, "machine": machine(), "spell": spell, "exists": exists}, ensure_ascii=False) + "\n",
                      encoding="utf-8")
    print(f"{len(cases)} XML documents ({sum('error' in c['expected'] for c in cases)} with faults), {len(known)} read differently on purpose; "
          f"{sum(len(s['words']) for s in spell)} words checked, {sum(len(s['suggest']) for s in spell)} with suggestions; "
          f"dictionaries here: {[t for t, e in exists if e]} -> {target}")


if __name__ == "__main__":
    main()
