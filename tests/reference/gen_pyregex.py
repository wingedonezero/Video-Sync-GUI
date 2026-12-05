"""Reference for src/ocr/pyregex (regular expressions written for Python, run
natively) and for the letters, capitals and spaces of src/base/pytext:
Python's own "re", the package "regex" and str give the answers.

    cd tests/reference && <python with the regex package> gen_pyregex.py

Writes tests/data/pyregex.json:

  match     patterns on texts, for "re" and for "regex": whether the module
            takes the pattern, and for each text every match's place
            (finditer), whether there is one (search), where a match at the
            start ends (match), and the text with a replacement put in (sub,
            and how many were replaced). Every construct the native reader
            knows is here, each with texts on both sides of what it decides;
            so are the patterns it has to refuse.
  members   for a pattern of one character's width, every character there
            is that it matches (as a count and a digest of the ranges):
            \\w, \\d, \\s and their opposites, lists holding them, the dot,
            ignored case over ranges, and for "regex" every general
            category by \\p and \\P.
  fold      for every character that has to do with case, which of the
            others it matches when written in a pattern with case ignored
            (as a digest; the characters asked about are listed).
  pytext    str.isalpha(), str.isupper() and str.isspace() of every
            character.

`vsg-unit pyregex` must give the same. A native refusal of a pattern Python
takes ("not carried over") is the expected answer only for the cases marked
so here; a pattern Python refuses must be refused natively too, as invalid
or as not carried over.
"""

import hashlib
import json
import re
import sys
import warnings
from pathlib import Path

import regex

sys.path.insert(0, str(Path(__file__).resolve().parent))
from gen_pyregex_tables import EVERY, case_candidates_re, case_candidates_regex, ranges  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent.parent
MODULES = {"re": re, "regex": regex}

TEXTS = ["", "a", "ab", "AB ab", "aa", "abc", "aaa", "a b", "a\n", "a\nb\n\n", "a\n\nb", "]a[", "]ab", "[a]", "a]", "x{", "x{a}", "x{1,2", "xxx x{,2}", "xx x{ 1,2 }",
         "\r\x85\u2028\n", "a \x1c\x1f\x85b", "ad bcd", "aad", "x", "ẞßSS", "kK\u212a", "iI\u0130\u0131", "sS\u017f", "aZ\u212a\u017f", "σςΣ", "a-1", "a-", "ba",
         "abxd", "A\0", "A\b", "é -_", "ABC", "aA", "a&b", "a[:]", "•", "Hello, World! 123", "foo.bar  baz\tqux", "don't stop", "l'm sure l am", "1,234,567 and 12,34",
         "wait.. what... no....", "Çà et là", "日本語 text", "x²", "٣٤ ٥", "a_b c-d", "tHe ThE THE the", "word\u00a0word", "line1\nline2\r\nline3", "𐐀𐐨 Ǆǅǆ",
         "I-I-I can't", "He said: \"l'll go\"", "end.", "..", "...", "a..b...c....d", "The the THE", " lead and trail ", "MR. SMITH", "ab12cd", "0O0 1l1", "ſtraße STRASSE",
         "Ω ω µ μ", "é É e\u0301", "ǅ ǆ Ǆ", "\u1e9e \u00df", "K k \u212a", "Å å \u212b", "ς σ Σ", "ı I i İ"]

# pattern, replacement (or None). Each is run in both modules on every text.
BOTH = [
    # plain text, repeats, alternatives
    (r"a", r"<\g<0>>"), (r"ab|a", "X"), (r"a|ab", "X"), (r"a*", "-"), (r"a+", "-"), (r"a?", "-"), (r"a*?", "-"), (r"a+?", "-"), (r"a??", "-"), (r"a{2}", "-"),
    (r"a{1,2}", "-"), (r"a{,2}", "-"), (r"a{1,}", "-"), (r"a{,}", "-"), (r"a{2,3}?", "-"), (r"a*+a", "-"), (r"a++", "-"), (r"a?+a", "-"), (r"(?>a+)a", "-"),
    (r"x*", "-"), (r"x*|b", "-"), (r"a|", "-"), (r"()", "-"), (r"(?:)", "-"), (r"(a*)*", r"[\1]"), (r"(a*)+", r"[\1]"), (r"(a|b)*", r"[\1]"), (r"(a?)*?b", r"[\1]"),
    (r"(?:a|b)*?c", "-"), (r"(a)|b", r"[\1]"), (r"(a)|(b)", r"[\1\2]"), (r"(a)(b)?", r"[\2\1]"), (r"((a)|(b))+", r"[\1\2\3]"), (r"(?:(a)|b)*", r"[\1]"),
    # braces that are no repeat count
    (r"x{", "-"), (r"x{a}", "-"), (r"x{1,2", "-"), (r"x{}", "-"), (r"x{ 1,2 }", "-"), (r"{", "-"), (r"}", "-"), (r"x{1}{", "-"),
    # the dot and the positions
    (r".", "-"), (r"(?s).", "-"), (r"^", "-"), (r"$", "-"), (r"(?m)^", "-"), (r"(?m)$", "-"), (r"\A", "-"), (r"\Z", "-"), (r"a$", "-"), (r"^a", "-"), (r"(?m)^a$", "-"),
    (r"(?m)^.+$", "<\\g<0>>"), (r"(?s)^.+$", "<\\g<0>>"), (r"(?ms)^.+?$", "<\\g<0>>"), (r"\b", "|"), (r"\B", "|"), (r"\ba", "-"), (r"a\b", "-"), (r"\Ba\B", "-"),
    (r"\b\w+\b", r"<\g<0>>"), (r"\b[A-Z]{1,2}\b", "-"), (r"(?:\b[A-Z]{1,2}\b\s*){3,}", "-"),
    # kinds of character
    (r"\w+", "-"), (r"\W+", "-"), (r"\d+", "-"), (r"\D+", "-"), (r"\s+", "-"), (r"\S+", "-"), (r"\S+|\s+", r"[\g<0>]"), (r"[\w]+", "-"), (r"[^\w]+", "-"), (r"[\W\d]+", "-"),
    (r"[^\W\d]+", "-"), (r"[\s\d]+", "-"), (r"[^\s\d]+", "-"), (r"[a\d]+", "-"), (r"[^a\d]+", "-"), (r"[\w.-]+", "-"), (r"[^\w\s]", "-"), (r"[\S\s]", "-"), (r"[^\S\s]", "-"),
    (r"\w\b", "-"), (r"(?<=\w)\W", "-"), (r"(?<!\w)\w", "-"), (r"(?<=\d),(?=\d{3})", ""), (r"(?<=\s)\S", "-"),
    # lists
    (r"[]a]", "-"), (r"[^]a]", "-"), (r"[[a]", "-"), (r"[a\]]", "-"), (r"[a-]", "-"), (r"[-a]", "-"), (r"[a-c]", "-"), (r"[^a-c]", "-"), (r"[a\-c]", "-"), (r"[\]]", "-"),
    (r"[a&&b]", "-"), (r"[a||b]", "-"), (r"[a~~b]", "-"), (r"[.]", "-"), (r"[$^]", "-"), (r"[\\]", "-"), (r"[\x41-\x43]", "-"), (r"[\u0041\U00000042]", "-"),
    (r"[\101\b]", "-"), (r"[\0]", "-"), (r"[\n\t ]", "-"), (r"[^\n]", "-"), (r"[a-a]", "-"), (r"[*+?{}()|]", "-"), (r"[A-Za-z][A-Za-z']*[A-Za-z]|[A-Za-z]", r"<\g<0>>"),
    # backslashes
    (r"\x41B\U00000043", "-"), (r"\101\0", "-"), (r"\é\ \-\_", "-"), (r"\.", "-"), (r"\.\.", "-"), (r"\\", "-"), (r"\/", "-"), (r"\n", "-"), (r"\t|\r", "-"),
    (r"\a\f\v", "-"), (r"\$\^\*\+\?\{\}\[\]\(\)\|", "-"), (r"\u00e9", "-"), (r"\U0001F600", "-"), (r"\0", "-"), (r"\07", "-"), (r"\377", "-"),
    # groups and what refers to them
    (r"(a)\1", "-"), (r"(a)(b)\2\1", "-"), (r"(?P<n>a)(?P=n)", r"\g<n>!"), (r"(?P<first>\w)(?P<second>\w)", r"\g<second>\g<first>"), (r"(\w)\1", r"\1"),
    (r"(a)|\1", "-"), (r"(?:(a)|b)\1", "-"), (r"(a)(?:x|(b))\2", "-"), (r"(.)(.)(.)(.)(.)(.)(.)(.)(.)(.)\10", "-"),
    # looking around
    (r"(?=a)", "|"), (r"(?!a)", "|"), (r"(?<=a)", "|"), (r"(?<!a)", "|"), (r"a(?=b)", "-"), (r"a(?!b)", "-"), (r"(?<=a)b", "-"), (r"(?<!a)b", "-"), (r"(?<=ab)c", "-"),
    (r"(?<!\.)\.\.(?!\.)", "..."), (r"(?<=[a-z])I(?=[a-z])", "l"), (r"(?<=a|b)c", "-"), (r"(?<=\b)a", "-"), (r"(?<=^)a", "-"), (r"(?<=a$)", "-"), (r"(?=a)*", "|"),
    (r"(?!a)+b", "-"), (r"(?<=(a))b", r"[\1]"), (r"(?=(a))a", r"[\1]"), (r"(?!)", "-"), (r"(?<=\n)a", "-"), (r"(?<=.)a", "-"), (r"(?<=a.)c", "-"),
    # flags
    (r"(?i)a", "-"), (r"(?i)ab|c", "-"), (r"(?i:a)b", "-"), (r"a(?i:b)", "-"), (r"(?i)a(?-i:b)", "-"), (r"(?s:.)\n?.", "-"), (r"(?m:^a)", "-"), (r"(?ims)^A.B$", "-"),
    (r"(?i)[a-z]+", "-"), (r"(?i)[^a-z]+", "-"), (r"(?i)the", "<\\g<0>>"), (r"(?i)\bthe\b", "X"), (r"(?i)ß", "-"), (r"(?i)k", "-"), (r"(?i)i", "-"), (r"(?i)s", "-"),
    (r"(?i)\u03c3", "-"), (r"(?i)[k-s]", "-"), (r"(?i)é", "-"), (r"(?i)Ǆ", "-"), (r"(?i)[ǅ]", "-"), (r"(?i)\u212b", "-"), (r"(?i)µ", "-"), (r"(?i)ı", "-"), (r"(?i)İ", "-"),
    (r"(?i)straße", "-"), (r"(?i)𐐀", "-"), (r"(?i)[𐐀-𐐧]", "-"), (r"(?i)[\x00-\x7f]+", "-"), (r"(?i)[^\W\d_]+", "-"), (r"(?i)a\b", "-"), (r"(?i)\w+", "-"),
    (r"(?u)a", "-"), (r"(?i)(?:a)", "-"), (r"(?#a comment)a", "-"), (r"a(?#c)*", "-"), (r"(?#x)(?i)a", "-"),
    # a replacement's own escapes
    (r"(a)", r"\g<1>\g<0>"), (r"(a)", r"\\1"), (r"(a)", r"\n\t\\"), (r"(a)", r"\."), (r"(a)", r"\0"), (r"(a)", r"\01x"), (r"(a)", r"\101"), (r"(a)", r"\1\g<1>1"),
    (r"(a)", r"\2"), (r"(a)", r"\g<2>"), (r"(a)", r"\g<x>"), (r"(a)", r"\q"), (r"(a)", "\\"), (r"(a)", r"\g<"), (r"(a)", r"\g<>"), (r"(a)", r"\g1"), (r"(a)", r"\400"),
    (r"(a)", r"\08"), (r"(a)", r"\18"), (r"(a)", r"\a\b\f\v\r"), (r"(a)", r"$1"), (r"(a)", r"\é"), (r"(a)", r"\ "), (r"(a)(b)?", r"[\2]"), (r"(?P<n>a)", r"\g<n>\g<1>"),
    (r"(a)", r"\x41"), (r"(a)", r"\u0041"), (r"(a)", r"\N{BULLET}"), (r"(a)", r"\g<01>"), (r"(a)", r"\g<-1>"), (r"(a)", r"\g<1 >"),
    # patterns both modules refuse
    (r"*", None), (r"a**", None), (r"(", None), (r")", None), (r"[a", None), (r"a{2,1}", None), (r"(?z)", None), (r"\8", None), (r"(?i", None), (r"[b-a]", None),
    (r"\q", None), (r"\e", None), (r"\10", None), (r"(a)\2", None), (r"(a\1)", None), (r"(?P<n>a)(?P<n>b)", None), (r"(?P<1a>a)", None), (r"(?P=n)", None),
    (r"\x4", None), (r"\u004", None), (r"\U0011FFFF", None), ("\\", None), (r"[\q]", None), (r"a{99999999999}", None), (r"(?P<n>", None), (r"(?#", None),
    (r"[\8]", None), (r"[a--b]", None), (r"+a", None), (r"|*", None), (r"a|*", None), (r"(*)", None), (r"(?:*)", None), (r"a{1}{2}", None), (r"a*{2}", None),
]

# What only one of the two modules takes (the other refuses it).
ONLY_RE = [(r"(a)(?(1)b|c)", "-"), (r"(a)?(?(1)b|c)", "-"), (r"(?P<n>a)?(?(n)b|c)", "-"), (r"(a)?(?(1)b)", "-"), (r"(?(1)a|b)(c)", "-"),
           (r"(?x) a b # c", "-"), (r"(?x)a\ b [ ] c", "-"), (r"(?x: a b ) c", "-"), (r"(?x) a {2}", "-"), (r"(?P<n>a)(?(n)b|c|d)", None),
           (r"(?(0)a)", None), (r"(?(2)a)(b)", None), (r"(?x)a|b c", "-"), (r"(?x)(a b)|c d", "-")]
ONLY_REGEX = [(r"\p{Lu}\P{Lu}", "-"), (r"\p{^Lu}", "-"), (r"\pL+", "-"), (r"\PL+", "-"), (r"[\p{L}\d]+", "-"), (r"[^\p{L}\s]+", "-"), (r"[\P{L}]+", "-"),
              (r"(?<n>a)\g<n>", r"\g<n>"), (r"(?<n>a)(?P=n)", "-"), (r"a(?i)b", "-"), (r"(?i)a(?-i)b", "-"), (r"(a(?i)b)c", "-"), (r"a(?i)b|c", "-"), (r"(?:a(?i))b", "-"),
              (r"(?<=a|bc)d", "-"), (r"(?<=a{1,2})d", "-"), (r"[a-\d]", "-"), (r"[\d-a]", "-"), (r"(a)\g<1>", "-"), (r"\b\p{Lu}\p{Ll}+\b", "<\\g<0>>"),
              (r"(?<=\p{Ll})I(?=\p{Ll})", "l"), (r"\b(\p{L}+)-\1\b", r"\1"), (r"(?i)\b(l)(\p{L})", r"I\2"), (r"\p{N}+", "-"), (r"\p{P}", "-"), (r"\p{Zs}+", " "),
              (r"(?#a \) comment)a", "-"), (r"(a)", r"\777"), (r"(a)", r"\g<0>x\0y"), (r"a(?-i)b", "-"), (r"(?s-i:.)", "-"), (r"(?i)a(?-i)", "-")]
# What the regex package takes and the native reader, on purpose, does not.
NOT_CARRIED_REGEX = [r"a{e<=1}", r"x{a}", r"x{", r"x{1,2", r"x{}", r"[[:alpha:]]", r"\K", r"\G", r"\X", r"\R", r"\h", r"\m", r"\N{BULLET}", r"(?|(a)|(b))", r"(a)(?(1)b|c)",
                     r"(?x) a b", r"(?a)\w", r"(?w)\b", r"(?V1)[a--b]", r"\p{Latin}", r"\p{Letter}", r"\p{IsAlphabetic}", r"\p{ll}", r"(?i)\p{Lu}", r"^*", r"\b{2}",
                     r"$+", r"(\2)(a)", r"(?i)(a)\1", r"\p{L&}", r"(?r)a", r"(?R)?", r"(?&n)(?<n>a)", r"(?<名>a)", r"\ud800", r"[\ud800]", r"(?<=a+)d", r"a{70000}",
                     r"(?b)a", r"x{ 1,2 }", r"{", r"x{1}{", r"(?u)a", r"(a)?(?(1)b|c)", r"(?P<n>a)?(?(n)b|c)", r"(a)?(?(1)b)",
                     r"(?P<n>a)(?P<n>b)", r"(?(1)a|b)(c)", r"[^\S\s]", r"[^\W\w\d]", r"[^\P{L}\p{L}]"]
NOT_CARRIED_RE = [r"\N{BULLET}", r"(?a)\w", r"(?i)(a)\1", r"(?P<名>a)", r"\ud800", r"a{70000}", r"[\N{BULLET}]"]

MEMBERS_BOTH = [r"\w", r"\W", r"\d", r"\D", r"\s", r"\S", r"[\w]", r"[^\w]", r"[\W\d]", r"[^\W\d_]", r"[\s\d]", r"[^\s\w]", r".", r"(?s).", r"[^\n]", r"(?i)[a-z]",
                r"(?i)[^a-z]", r"(?i)[\u0100-\u024f]", r"(?i)[\U00010400-\U0001044f]", r"(?i)[A-Z\u0391-\u03a9]", r"(?i)[\u0000-\U0010ffff]", r"(?i)[k\u017f]",
                r"(?i)[^k\u017f\d]", r"(?i)\w", r"(?i)[\W]", r"[\x00-\x1f\x7f-\x9f]", r"\b.", r".\b", r"\B.", r"(?<=\w).", r"(?i)[\u1e00-\u1fff]", r"(?i)[\u2100-\u24ff]"]
CATEGORIES = ["L", "Lu", "Ll", "Lt", "Lm", "Lo", "M", "Mn", "Mc", "Me", "N", "Nd", "Nl", "No", "P", "Pc", "Pd", "Ps", "Pe", "Pi", "Pf", "Po", "S", "Sm", "Sc", "Sk", "So",
              "Z", "Zs", "Zl", "Zp", "C", "Cc", "Cf", "Co", "Cn"]


def digest(pairs) -> list:
    text = ";".join(f"{a:x}-{b:x}" for a, b in pairs)
    return [len(pairs), hashlib.sha256(text.encode()).hexdigest(), [list(p) for p in pairs[:4]]]


def short_digest(value) -> str:
    """Of one text's results: the test makes the same of the native answer."""
    return hashlib.sha256(json.dumps(value, ensure_ascii=False, sort_keys=True).encode("utf-8")).hexdigest()[:8]


def results(dialect: str, pattern: str, replacement: str | None) -> dict:
    """What the module makes of the pattern on every text, in full."""
    module = MODULES[dialect]
    try:
        compiled = module.compile(pattern)
    except (re.error, regex.error, OverflowError):
        return {"status": "invalid"}
    texts = []
    for text in TEXTS:
        one = {"spans": [list(m.span()) for m in compiled.finditer(text)], "search": compiled.search(text) is not None}
        start = compiled.match(text)
        one["match"] = start.end() if start else None
        if replacement is not None:
            try:
                one["sub"] = list(compiled.subn(replacement, text))
            except (re.error, regex.error, IndexError, ValueError, OverflowError):
                one["sub"] = "bad_replacement"
            if dialect == "regex" and "\\N{" in replacement and text:
                # a character by its name in a replacement: the package takes it, the native reader does not
                # (an empty text is given back before the replacement is looked at, by both)
                one["sub"] = "not_carried"
        texts.append(one)
    return {"status": "ok", "groups": compiled.groups, "texts": texts}


def match_case(dialect: str, pattern: str, replacement: str | None) -> dict:
    if pattern in (NOT_CARRIED_REGEX if dialect == "regex" else NOT_CARRIED_RE):
        MODULES[dialect].compile(pattern)  # the module itself takes it
        expected = {"status": "not_carried"}
    else:
        expected = results(dialect, pattern, replacement)
        if expected["status"] == "ok":
            expected["texts"] = [short_digest(one) for one in expected["texts"]]
    return {"kind": "match", "dialect": dialect, "pattern": pattern, "replacement": replacement, "expected": expected}


def members_case(dialect: str, pattern: str) -> dict:
    compiled = MODULES[dialect].compile(pattern)
    # one character at a time, with a neighbour on each side for the patterns that look around
    found = {c for c in EVERY if compiled.fullmatch(chr(c))} if not re.search(r"\\[bB]|\(\?<", pattern) else None
    if found is None:
        text = "".join(chr(c) for c in EVERY)
        found = {ord(m.group()) for m in compiled.finditer(text)}
        assert all(len(m.group()) == 1 for m in compiled.finditer(text[:5000]))
    return {"kind": "members", "dialect": dialect, "pattern": pattern, "expected": digest(ranges(found))}


def fold_case(dialect: str) -> dict:
    module = MODULES[dialect]
    candidates = case_candidates_re() if dialect == "re" else case_candidates_regex()
    text = [chr(d) for d in candidates]
    pairs = []
    for c in candidates:
        compiled = module.compile("(?i)" + re.escape(chr(c)))
        pairs.extend((c, ord(d)) for d in text if ord(d) != c and compiled.fullmatch(d))
    return {"kind": "fold", "dialect": dialect, "candidates": candidates, "expected": digest(pairs)}


def pytext_case() -> dict:
    return {"kind": "pytext", "expected": {
        "alpha": digest(ranges({c for c in EVERY if chr(c).isalpha()})), "upper": digest(ranges({c for c in EVERY if chr(c).isupper()})),
        "not_upper_after_capital": digest(ranges({c for c in EVERY if not ("A" + chr(c)).isupper()})),
        "space": digest(ranges({c for c in EVERY if chr(c).isspace()})),
        "texts": ["".isupper(), "AB".isupper(), "A1 B".isupper(), "Ab".isupper(), "12".isupper(), "".isspace(), " \t\x1c".isspace(), " a".isspace()]}}


def main() -> None:
    warnings.simplefilter("ignore")
    cases = []
    for pattern, replacement in BOTH:
        cases += [match_case("re", pattern, replacement), match_case("regex", pattern, replacement)]
    cases += [match_case("re", p, r) for p, r in ONLY_RE] + [match_case("regex", p, r) for p, r in ONLY_REGEX]
    # the other module's answer to each of those, as it is (mostly a refusal)
    cases += [match_case("regex", p, r) for p, r in ONLY_RE if not p.startswith("(?x")] + [match_case("re", p, r) for p, r in ONLY_REGEX]
    asked = {(c["dialect"], c["pattern"]) for c in cases}
    cases += [match_case("regex", p, None) for p in NOT_CARRIED_REGEX if ("regex", p) not in asked]
    cases += [match_case("re", p, None) for p in NOT_CARRIED_RE if ("re", p) not in asked]
    for pattern in MEMBERS_BOTH:
        cases += [members_case("re", pattern), members_case("regex", pattern)]
    for name in CATEGORIES:
        cases += [members_case("regex", rf"\p{{{name}}}"), members_case("regex", rf"\P{{{name}}}"), members_case("regex", rf"[^\p{{{name}}}a]")]
    cases += [members_case("regex", r"\pL"), members_case("regex", r"\PN"), members_case("regex", r"[\p{Lu}\p{Nd}_]"), members_case("regex", r"(?i)[\p{Nd}a-f]")]
    cases += [fold_case("re"), fold_case("regex"), pytext_case()]
    target = ROOT / "tests" / "data" / "pyregex.json"
    made = {"python": sys.version.split()[0], "regex": regex.__version__}
    target.write_text(json.dumps({"made_with": made, "texts": TEXTS, "cases": cases}, ensure_ascii=False) + "\n", encoding="utf-8")
    kinds = {k: sum(c["kind"] == k for c in cases) for k in ("match", "members", "fold", "pytext")}
    status = {s: sum(c["kind"] == "match" and c["expected"]["status"] == s for c in cases) for s in ("ok", "invalid", "not_carried")}
    print(f"{len(cases)} cases {kinds}; patterns {status}, each on {len(TEXTS)} texts -> {target} ({target.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
