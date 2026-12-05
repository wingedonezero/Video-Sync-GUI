"""Writes src/ocr/pyregex_tables.inc: what Python's two regular expression
modules take each character for, from the modules themselves, for
src/ocr/pyregex.cpp.

    cd tests/reference && <python> gen_pyregex_tables.py

Two modules, because the Python app uses two: its own rules
(replacements.json) go through Python's "re", Subtitle Edit's through the
package "regex". They do not agree on which characters are a word's, a
digit or a space (each carries its own Unicode tables), nor on which
characters are one letter in two cases.

  * for "regex": the characters \\w, \\d and \\s match ("re" goes by
    str.isalnum(), the decimal digits and str.isspace(), which
    src/base/pytext.h has already);
  * for both: with case ignored, which other characters a character written
    in a pattern matches. Found by matching, not from a rule: every
    character that has anything to do with case is tried against every
    other one.

The tables are those of the Python and of the "regex" package that run this
script (the file records which). tests/test_pyregex.py compares the native
code built on them with the two modules again.
"""

import re
import sys
import unicodedata
from pathlib import Path

import regex

ROOT = Path(__file__).resolve().parent.parent.parent
OUT = ROOT / "src" / "ocr" / "pyregex_tables.inc"

EVERY = [c for c in range(0x110000) if not 0xD800 <= c <= 0xDFFF]


def ranges(members: set[int]) -> list[tuple[int, int]]:
    out: list[tuple[int, int]] = []
    for c in sorted(members):
        if out and out[-1][1] == c - 1:
            out[-1] = (out[-1][0], c)
        else:
            out.append((c, c))
    return out


def members(module, pattern: str) -> set[int]:
    compiled = module.compile(pattern)
    return {c for c in EVERY if compiled.fullmatch(chr(c))}


def case_candidates_re() -> list[int]:
    """Every character Python's own tables tie to another by case."""
    from re import _casefix  # the characters "re" pairs beyond lower case

    out: set[int] = set()
    for c in EVERY:
        ch = chr(c)
        forms = {ch.lower(), ch.upper(), ch.title(), ch.casefold()}
        if forms != {ch}:
            out.add(c)
            out.update(ord(f) for f in forms if len(f) == 1)
    for key, others in _casefix._EXTRA_CASES.items():
        out.add(key)
        out.update(others)
    return sorted(out)


def case_candidates_regex() -> list[int]:
    """Every character the regex package's tables tie to another by case."""
    return sorted(members(regex, r"[\p{Cased}\p{Changes_When_Casefolded}\p{Changes_When_Casemapped}\p{Lt}]") | set(case_candidates_re()))


def fold_pairs(module, candidates: list[int]) -> list[tuple[int, int]]:
    """(c, d): with case ignored, the pattern character c matches the text character d as well as itself."""
    text = [chr(d) for d in candidates]
    pairs: list[tuple[int, int]] = []
    for c in candidates:
        compiled = module.compile("(?i)" + re.escape(chr(c)))
        assert compiled.fullmatch(chr(c))
        pairs.extend((c, ord(d)) for d in text if ord(d) != c and compiled.fullmatch(d))
    # and nothing outside the candidates is tied to anything: one class of
    # all the candidates matches no other character, and one class of a
    # sample of the others matches no candidate (a class of every other
    # character is more than the modules compile in reasonable time)
    inside = set(candidates)
    all_candidates = module.compile("(?i)[" + "".join(re.escape(chr(c)) for c in candidates) + "]")
    assert not [c for c in EVERY if c not in inside and all_candidates.fullmatch(chr(c))]
    others = [c for c in EVERY if c not in inside]
    for start in range(0, len(others), 20000):
        piece = module.compile("(?i)[" + "".join(re.escape(chr(c)) for c in others[start:start + 20000]) + "]")
        assert not [c for c in candidates if piece.fullmatch(chr(c))]
    return sorted(pairs)


def table(name: str, kind: str, values: list[tuple[int, int]]) -> str:
    cells = [f"{{0x{a:X}, 0x{b:X}}}" for a, b in values]
    body = "\n".join("    " + ", ".join(cells[i:i + 6]) + "," for i in range(0, len(cells), 6))
    return f"// {kind}\nconst char32_t {name}[{len(values)}][2] = {{\n{body}\n}};\n"


def main() -> None:
    word, digit, space = members(regex, r"\w"), members(regex, r"\d"), members(regex, r"\s")
    re_pairs = fold_pairs(re, case_candidates_re())
    regex_pairs = fold_pairs(regex, case_candidates_regex())
    text = (
        "// Made by tests/reference/gen_pyregex_tables.py: do not edit.\n"
        f"// Python {sys.version.split()[0]} (Unicode {unicodedata.unidata_version}), regex {regex.__version__}.\n\n"
        + table("kRegexWordRanges", "the package regex: the characters \\w matches, first and last of each run", ranges(word)) + "\n"
        + table("kRegexDigitRanges", "the package regex: the characters \\d matches", ranges(digit)) + "\n"
        + table("kRegexSpaceRanges", "the package regex: the characters \\s matches", ranges(space)) + "\n"
        + table("kReFoldPairs", "Python's re, case ignored: the first character, written in a pattern, also matches the second", re_pairs) + "\n"
        + table("kRegexFoldPairs", "the package regex, case ignored: the same", regex_pairs)
    )
    OUT.write_text(text, encoding="utf-8")
    print(f"regex: \\w {len(ranges(word))} runs, \\d {len(ranges(digit))}, \\s {len(ranges(space))}; "
          f"case pairs: re {len(re_pairs)}, regex {len(regex_pairs)} -> {OUT}")


if __name__ == "__main__":
    main()
