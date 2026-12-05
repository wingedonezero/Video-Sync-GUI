"""Rescaling a track onto another video's picture, style patches, font
replacement, the size multiplier, the style filter and the colour
conversions (src/subtitles/style_ops.h) against the Python app.

tests/data/style_ops.json is written by tests/reference/gen_style_ops.py from
the Python app's operations/style_ops.py. `vsg-unit style-ops` runs the
native code on the same cases."""

import json
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT
from test_frame_timing import first_difference, same

DATA = ROOT / "tests" / "data" / "style_ops.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


def run(cases: list[dict], tmp_path) -> list:
    path = tmp_path / "cases.json"
    path.write_text(json.dumps({"cases": cases}), encoding="utf-8")
    out = subprocess.run([str(VSG_UNIT), "style-ops", str(path)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    return [json.loads(line) for line in out.stdout.split("\n") if line]


def test_same_as_python(tmp_path):
    results = run(CASES, tmp_path)
    assert len(results) == len(CASES)
    wrong = []
    for i, (c, mine) in enumerate(zip(CASES, results)):
        if not same(mine, c["out"]):
            where = first_difference(mine, c["out"])
            index = where[where.index("[") + 1:where.index("]")] if c["op"] in ("tags", "effect", "drawing") and "[" in where else ""
            asked = c.get("texts", c.get("effects", c.get("drawings")))
            wrong.append(f"{c['op']} {i} {c.get('name', '')}: " + (f"{asked[int(index)]!r} " if index.isdigit() else "") + where)
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:20])


def test_every_rule_has_cases():
    assert Counter(c["op"] for c in CASES) == {"geometry": 456, "tags": 7, "effect": 7, "drawing": 5, "rescale": 125, "patch": 9, "font": 9, "size": 16,
                                                "filter": 20, "color": 1}
    rescales = [c for c in CASES if c["op"] == "rescale"]
    # a script moved onto the target, one that only got a resolution, one already there, one whose PlayRes is no number
    assert Counter("raises" if "raises" in c["out"] else c["out"]["result"][4].split(" ")[0] for c in rescales) == {"Rescaled": 95, "Set": 12, "Already": 10,
                                                                                                                  "raises": 8}
    tags = [c for c in CASES if c["op"] == "tags"]
    assert sum(len(c["texts"]) for c in tags) == 945 and sum(a != b for c in tags for a, b in zip(c["texts"], c["out"])) == 501


def test_a_value_of_the_wrong_kind_is_refused(tmp_path):
    """A number for a font's name, a text for a size: the Python app stores such a value and then cannot write
    the file. Here it is refused, the log says so, and the rest of the patch is applied."""
    base = next(c for c in CASES if c["op"] == "patch")
    patches = [["Default", [["fontname", 5], ["primary_color", 7.5], ["alignment", True], ["margin_r", False], ["fontsize", True], ["fontsize", "big"],
                            ["bold", 2.5], ["outline_color", "#GG000000"], ["nonsense", 1], ["italic", True], ["shadow", 3]]]]
    (mine,) = run([{"op": "patch", "ass": base["ass"], "patches": patches}], tmp_path)
    success, operation, _events, styles, summary, details, error = mine["result"]
    assert (success, operation, styles, summary, error) == (True, "style_patch", 1, "Patched 1 style(s)", None)
    assert details == [["changes", ["Default.italic: 0 -> -1", "Default.shadow: 2.0 -> 3"]]]
    refused = [line for line in mine["log"] if "is not of that field's kind" in line]
    assert len(refused) == 8 and "[StylePatch] WARNING: Unknown attribute 'nonsense' for style 'Default'" in mine["log"]
    assert mine["log"][-1] == "[StylePatch] Applied 2 change(s) to 1 style(s)"
    written = bytes.fromhex(mine["ass"]).decode("utf-8-sig")
    assert "Style: Default,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,-1,0,0,100,100,0,0,1,2,3,2,10,10,10,1" in written


def test_a_size_that_is_none_is_refused(tmp_path):
    """A target of no width, an aspect of 0: the Python app divides by zero. Here the rescale fails and nothing is changed."""
    base = next(c for c in CASES if c["op"] == "rescale" and c["name"] == "720p")
    for change in ({"target": [0, 1080]}, {"target": [1920, -1]}, {"sar": [0, 1]}, {"sar": [1, 0]}, {"dar": [0, 9]}, {"dar": [16, -9]}):
        (mine,) = run([{**base, **change}], tmp_path)
        assert mine == {"raises": True}, change
