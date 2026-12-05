"""The Encoding Standard's decoders and labels (src/base/encoding.h) against
a web browser's own decoder, and against the standard's text where that
browser leaves it.

tests/data/encoding.json holds what Chrome 156's TextDecoder gave for sweeps
of inputs (tests/reference/gen_encoding.js makes them: every single byte and
every pair of bytes in each of the 38 encodings, 20,000 random byte strings
in each, every four-byte sequence of gb18030, every three-byte sequence of
EUC-JP, every pair of bytes after each ISO-2022-JP escape). `vsg-unit
encoding` builds the same inputs and must reach the same digests.

The tables the decoders use are not in the repo as C++: the build turns the
standard's published files (libs/encoding) into them, so agreement with the
browser here also shows that step is right.

Chrome 156 does not follow the standard's text in four places. The reference
follows the text, quoted here from https://encoding.spec.whatwg.org/ :

  * Big5 decoder: "If there is a row in the table below whose first column
    is pointer, then return the two code points listed in its second column"
    (pointers 1133, 1135, 1164, 1166: U+00CA or U+00EA with U+0304 or
    U+030C). The browser returns two other characters.
  * EUC-JP decoder, for a lead byte that is set: "Set EUC-JP jis0212 to
    false", before the code point is looked at. The browser leaves it set
    when the sequence fails, and reads the next two-byte character from the
    three-byte table.
  * ISO-2022-JP decoder, escape state, for bytes that are no escape:
    "restore « leading, byte » to ioQueue". The browser reads the second
    byte again only when it is a valid one.
  * the same step: "If byte is end-of-queue, then restore leading to
    ioQueue", and then "Set ... ISO-2022-JP decoder state to ISO-2022-JP
    decoder output state": the byte is read again in the mode the text was
    in. The browser reads it as ASCII.
"""

import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT

DATA = ROOT / "tests" / "data" / "encoding.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]
LABELS = [(label, encoding["name"]) for group in json.loads((ROOT / "libs" / "encoding" / "encodings.json").read_text(encoding="utf-8"))
          for encoding in group["encodings"] for label in encoding["labels"]]


def run(cases: list[dict], tmp_path) -> list:
    path = tmp_path / "cases.json"
    path.write_text(json.dumps({"cases": cases}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "encoding", str(path)], capture_output=True, text=True, timeout=900)
    assert out.returncode == 0, out.stderr[-3000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def test_same_as_a_browser(tmp_path):
    results = run(CASES, tmp_path)
    assert len(results) == len(CASES)
    wrong = [f"{c['encoding']} {c.get('kind', c.get('in'))}: ours {mine}, expected {c['out']}" for c, mine in zip(CASES, results) if mine != c["out"]]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:10])


def test_every_encoding_is_swept():
    sweeps = [c for c in CASES if c["op"] == "sweep"]
    assert Counter(c["kind"] for c in sweeps) == {"pairs": 38, "random": 36, "random_without_8f": 1, "random_without_broken_escape": 1,
                                                  "four": 1, "three": 1, "escapes": 1}
    names = {name for _, name in LABELS} - {"replacement", "x-user-defined"}
    assert {c["encoding"] for c in sweeps if c["kind"] == "pairs"} == names and len(names) == 38
    # where the browser leaves the standard's text, the expected answer is the text's and not the browser's
    texts = [c for c in CASES if c["op"] == "text"]
    assert len(texts) == 21 and sum("browser" in c for c in texts) == 9 and all(c["out"] != c["browser"] for c in texts if "browser" in c)


def test_labels(tmp_path):
    """Every name an encoding goes by in the standard, in any case and with
    space around it; and names that are none."""
    assert len(LABELS) == 228
    cases = [{"op": "label", "label": label} for label, _ in LABELS]
    cases += [{"op": "label", "label": form} for form in ("SJIS", "  Shift_JIS\t", "\nutf8\r", "Latin1", "CP1252", "UTF-16", "unicode", "x-sjis")]
    cases += [{"op": "label", "label": none} for none in ("", "utf-9", "shift jis", "utf 8", " utf-8", "cp932", "utf-32", "ebcdic")]
    results = run(cases, tmp_path)
    assert results[:228] == [name for _, name in LABELS]
    assert results[228:236] == ["Shift_JIS", "Shift_JIS", "UTF-8", "windows-1252", "windows-1252", "UTF-16LE", "UTF-16LE", "Shift_JIS"]
    assert results[236:] == [""] * 8
