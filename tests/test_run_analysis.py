"""What is made of a correlation run's results (src/analysis: dbscan.h, the
summary in dense.h, diagnosis.h, sync_stability.h) and Python's exact
statistics (src/base/pystats.h), against the Python app.

tests/data/run_analysis.json is written by tests/reference/gen_run_analysis.py
from the Python app's own functions and scikit-learn; vsg-unit runs the
native code on the same inputs."""

import json
import struct
import subprocess
from collections import Counter

from helpers import ROOT, VSG_UNIT, without_own_lines

DATA = ROOT / "tests" / "data" / "run_analysis.json"
CASES = json.loads(DATA.read_text(encoding="utf-8"))["cases"]


def of(op: str) -> list[dict]:
    return [c for c in CASES if c["op"] == op]


def expected(case: dict):
    """What the native code must give: the reference's answer, without what it only records beside it."""
    out = case["out"]
    return {k: v for k, v in out.items() if k != "rate_numpy"} if isinstance(out, dict) else out


def number(bits: str) -> float:
    return struct.unpack(">d", bytes.fromhex(bits))[0]


def test_same_as_python():
    out = subprocess.run([str(VSG_UNIT), "analysis", str(DATA)], capture_output=True, text=True, timeout=600)
    assert out.returncode == 0, out.stderr[-3000:]
    # (the delay timeline of the summary and the lines of the selection are this app's own: helpers.is_own_line)
    results = [without_own_lines(json.loads(line)) for line in out.stdout.split("\n") if line]
    assert len(results) == len(CASES)
    wrong = [f"{ {k: str(v)[:80] for k, v in c.items() if k != 'out'} }:\n    ours   {str(mine)[:700]}\n    Python {str(expected(c))[:700]}"
             for c, mine in zip(CASES, results) if mine != without_own_lines(expected(c))]
    assert not wrong, f"{len(wrong)} of {len(CASES)} differ:\n" + "\n".join(wrong[:6])


def test_what_differs_from_python_on_purpose():
    # Groups of delays: "near" is |x - y| <= eps. scikit-learn's answer is another one only for sets holding
    # values eps apart to the last digit, 2 of the 57 sets made that way here.
    sets = of("dbscan")
    assert sum(c["sklearn"] != c["out"] for c in sets) == 2 and len(sets) == 182
    # The slope of a drift: by the plain formula, where numpy goes through LAPACK. The far digits differ in
    # most cases, never by more than a billionth of the value, and never in a logged line.
    drifts = [c["out"] for c in of("diagnose") if "rate" in c["out"]]
    assert len(drifts) == 79 and sum(o["rate"] != o["rate_numpy"] for o in drifts) == 67
    for o in drifts:
        assert abs(number(o["rate"]) - number(o["rate_numpy"])) <= 1e-9 * max(1.0, abs(number(o["rate_numpy"])))
    # The stability check with no accepted window and a setting that asks for none: the Python app stops with
    # an error, the native code gives the record it gives for one window.
    raised = [c for c in of("stability") if c["python"] == "StatisticsError"]
    assert len(raised) == 1 and raised[0]["out"]["stability"]["reason"] == "insufficient_chunks"


def test_every_rule_has_cases():
    assert Counter(c["op"] for c in CASES) == {"dbscan": 182, "summary": 140, "pystats": 129, "diagnose": 526, "stability": 465}

    # groups: none, one, several, with and without noise
    groups = Counter(max(c["out"], default=-1) + 1 for c in of("dbscan"))
    assert groups == {0: 11, 1: 65, 2: 48, 3: 27, 4: 21, 5: 9, 7: 1} and sum(-1 in c["out"] for c in of("dbscan")) == 128

    # the summary: every kind of result, the groups and their transitions, hours in a time
    lines = [line for c in of("summary") for line in c["out"]]
    kinds = Counter(line.split("(")[0].replace("Result:", "").strip() for line in lines if "Result:" in line)
    assert kinds == {"⚠ LOW DATA": 34, "STEPPING": 34, "UNIFORM": 32, "MODERATE": 22, "⚠ NOISY": 6}
    count = lambda text, where: sum(text in line for line in where)  # noqa: E731
    assert count("NO ACCEPTED WINDOWS", lines) == 12 and count("Cluster Analysis", lines) == 43 and count(" → ", lines) == 156
    assert count("Inliers:", lines) == 49 and count("[jump: +", lines) == 27 and count("[jump: -", lines) == 49
    assert count("█" * 50, lines) == 36 and count("% of 2:", lines) + count("% of 1:", lines) > 10

    # the diagnosis: every outcome and every way a group passes or fails its checks
    diagnosed = of("diagnose")
    assert Counter(c["out"]["kind"] for c in diagnosed) == {"UNIFORM": 290, "STEPPING": 157, "LINEAR_DRIFT": 73, "PAL_DRIFT": 6}
    log = [line for c in diagnosed for line in c["out"]["log"]]
    for text, times in (("[Stepping Accepted]", 93), ("[Stepping Rejected]", 66), ("[Filtered Stepping Accepted]", 49),
                        ("[Filtered Stepping Rejected] Only", 30), ("[Filtered Stepping Rejected] Fallback", 1),
                        ("but stepping correction is disabled", 15), ("FILTERED OUT", 286), ("✗ Cluster size", 96),
                        ("✗ Duration", 79), ("✗ Match quality", 213), ("[Cluster Diagnostics]", 253), ("Consistent jump size", 39),
                        ("Variable jump sizes", 214), ("clusters have chunks with match < 70%", 59), ("lossless=True", 65),
                        ("lossless=False", 142), ("Filtered regions will use fallback", 6)):
        assert count(text, log) == times, text
    # (the groups are listed by rising delay, so the Python app's pattern line is always this one)
    assert count("All delays INCREASE", log) == 253 and count("All delays DECREASE", log) == 0 and count("Mixed pattern", log) == 0
    stepped = [c["out"] for c in diagnosed if c["out"]["kind"] == "STEPPING"]
    assert Counter(o["cluster_count"] for o in stepped) == {3: 83, 2: 58, 4: 16}
    assert sum(bool(o["noise"]) for o in stepped) == 17 and sum(bool(o["invalid"]) for o in stepped) == 6
    assert Counter(str(o["fallback_mode"]) for o in stepped) == {"None": 108, "nearest": 30, "interpolate": 10, "reject": 9}
    assert sum(not o["validation"] for o in stepped) == 15  # the old rule of a mode that is not known

    # the stability check: switched off or too few, the run as a whole, a stepped run group by group
    checked = of("stability")
    kind = lambda o: ("none" if o["stability"] is None else "few" if "reason" in o["stability"] else  # noqa: E731
                      "stepped" if o["stepped"] else "whole")
    assert Counter(kind(c["out"]) for c in checked) == {"whole": 246, "stepped": 148, "none": 67, "few": 4}
    log = [line for c in checked for line in c["out"]["log"]]
    for text, times in (("Skipped - only", 26), ("Variance detected!", 193), ("OK - consistent results", 53),
                        ("Variance within stepping clusters!", 69), ("OK - clusters internally consistent", 79), ("    * Chunk", 525),
                        ("(threshold: 0.0ms)", 33), ("(threshold: -1.0ms)", 18)):
        assert count(text, log) == times, text
    records = [c["out"]["stability"] for c in checked if c["out"]["stability"]]
    assert sum(r.get("outlier_count", 0) > 10 and len(r["outliers"]) == 10 for r in records) == 167
    assert sum(bool(r.get("cluster_issues")) for r in records) == 35


def test_the_delay_timeline_is_the_distribution_in_the_files_order():
    """The summary's own block (not in the Python summary): the accepted windows' whole-millisecond delays as
    stretches in time order. Every accepted window is in exactly one stretch, neighbours never share a delay, and
    a delay's stretches add up to its row of the distribution."""
    import re
    from helpers import is_timeline_line
    out = subprocess.run([str(VSG_UNIT), "analysis", str(DATA)], capture_output=True, text=True, timeout=600)
    results = [json.loads(line) for line in out.stdout.split("\n") if line]
    seen = 0
    for case, mine in zip(CASES, results):
        if case["op"] != "summary" or not any("Delay distribution" in line for line in mine):
            continue
        accepted = int(re.search(r"Windows:\s+(\d+) accepted", "\n".join(mine)).group(1))
        rows = [re.match(r"\s+\S+ +- +\S+ +([-+]\d+)ms \(([-+][\d.]+)\): +(\d+) \(", line) for line in mine if is_timeline_line(line) and "Delay timeline" not in line and "more stretches" not in line]
        assert rows and all(rows), mine
        stretches = [(int(r[1]), float(r[2]), int(r[3])) for r in rows]
        if not any("more stretches" in line for line in mine):
            assert sum(n for _, _, n in stretches) == accepted
        assert all(a[0] != b[0] for a, b in zip(stretches, stretches[1:]))            # a new stretch is a new delay
        assert all(abs(raw - delay) <= 0.5 + 1e-9 for delay, raw, _ in stretches)     # its mean rounds to its delay
        top = {int(m[1]): int(m[2]) for m in (re.match(r"\s+([-+]\d+)ms:\s+(\d+) \(", line) for line in mine) if m}
        if not any("more stretches" in line for line in mine):
            for delay, count in top.items():
                assert sum(n for d, _, n in stretches if d == delay) == count
        seen += 1
    assert seen > 100
