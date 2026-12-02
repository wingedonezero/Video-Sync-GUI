"""Reference for py::lower (src/base/pytext.h): Python's own str.lower().

    cd tests/reference && <python> gen_pytext_lower.py

Writes tests/data/pytext_lower.json: every character lowered on its own (as
one SHA-256), and texts where the result depends on what stands around a
capital sigma, with other scripts and with the one character that becomes
two; and Python's str.casefold() of every character and of texts.
`vsg-unit pytext` must give the same.
"""

import hashlib
import json
import random
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
RNG = random.Random(20261201)


def main() -> None:
    each = "".join(chr(c).lower() + "\n" for c in range(0x110000) if not 0xD800 <= c <= 0xDFFF)
    texts = ["", "Hello World", "STRASSE", "İstanbul", "İ", "ΟΔΟΣ", "ΟΔΟΣ ΜΕ", "Σ", "ΣΣ",
             "AΣ", "AΣB", "A.Σ", "A'Σ'B", "ÁΣ", "Σ́", "AΣ́", "AΣ́B", "1Σ", "ʰΣ", "AʰΣ",
             "Ångström K Ω", "ǅ ǈ", "ẞ", "\U00010400\U00010428", "Ɬ", "CafÉ DÉJÀ VU", "ЖИЗНЬ",
             "ＡＢＣ", "ⅠⅡ", "Ⓐ", "Naïve Œuvre", "MiXeD 123 _-!"]
    pool = [0x3A3, 0x3A3, 0x41, 0x61, 0x20, 0x27, 0x2E, 0x301, 0xAD, 0x2B0, 0x130, 0x31, 0x394, 0x5D0, 0x3C3, 0x3C2, 0x1F600, 0xB7, 0x2019, 0x3A, 0x1C5]
    for _ in range(600):
        texts.append("".join(chr(RNG.choice(pool)) for _ in range(RNG.randrange(1, 9))))
    cases = [{"op": "lower_each", "out": hashlib.sha256(each.encode("utf-8")).hexdigest()}]
    cases += [{"op": "lower", "in": t.encode("utf-8").hex(), "out": t.lower().encode("utf-8").hex()} for t in texts]
    # str.casefold(): every character on its own, and texts
    each_folded = "".join(chr(c).casefold() + "\n" for c in range(0x110000) if not 0xD800 <= c <= 0xDFFF)
    cases += [{"op": "casefold_each", "out": hashlib.sha256(each_folded.encode("utf-8")).hexdigest()}]
    cases += [{"op": "casefold", "in": t.encode("utf-8").hex(), "out": t.casefold().encode("utf-8").hex()}
              for t in [*texts[:32], "Straße STRASSE", "ǆ ǅ Ǆ", "ﬁ ﬃ", "ΐ", "Signs & Songs [SubsPlease]", "ŉ ǰ"]]
    target = ROOT / "tests" / "data" / "pytext_lower.json"
    target.write_text(json.dumps({"cases": cases}) + "\n", encoding="utf-8")
    finals = sum("ς" in t.lower() for t in texts)
    print(f"{len(cases)} cases ({finals} with a final sigma) -> {target}")


if __name__ == "__main__":
    main()
