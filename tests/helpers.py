"""What the tests share: where the built programs are, and running vsg with
--json so a test reads the engine's events as records."""

import json
import os
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MODE = os.environ.get("VSG_MODE", "debug")
DIST = ROOT / "dist" / MODE
BIN = ROOT / "build" / MODE / "bin"

VSG = DIST / "vsg"
VSG_GUI = DIST / "vsg-gui"
VSG_GPU = DIST / "vsg-gpu"
VSG_UNIT = BIN / "vsg-unit"
FFMPEG = DIST / "ffmpeg"
FFPROBE = DIST / "ffprobe"


class Run:
    """One run of vsg --json: its exit code, its event records, its stderr."""

    def __init__(self, completed: subprocess.CompletedProcess) -> None:
        self.code = completed.returncode
        self.stderr = completed.stderr
        # one record per line; split on the newline only (str.splitlines would also
        # split on other line-ending characters)
        self.events = [json.loads(line) for line in completed.stdout.split("\n") if line.strip()]

    def of(self, kind: str) -> list[dict]:
        return [e for e in self.events if e["event"] == kind]

    def one(self, kind: str) -> dict:
        found = self.of(kind)
        assert len(found) == 1, f"expected one {kind} event, got {len(found)}: {self.events}"
        return found[0]

    def log(self, code: int) -> list[dict]:
        """The log lines carrying one message number."""
        return [e for e in self.of("log") if e["code"] == code]

    @property
    def status(self) -> str:
        return self.one("result")["status"]


def vsg(config: Path, *args: str, env: dict[str, str] | None = None) -> Run:
    """vsg --json --config <config> <args>."""
    full_env = dict(os.environ)
    if env:
        full_env.update(env)
    completed = subprocess.run(
        [str(VSG), "--json", "--config", str(config), *args],
        capture_output=True,
        text=True,
        timeout=120,
        env=full_env,
    )
    return Run(completed)


# The correlation summary's "Delay timeline (in order)" is this app's own (src/analysis/dense_summary.cpp): the
# Python summary has no such block, so a comparison with the Python app's lines leaves it out.
_TIMELINE = re.compile(r"^(\[\d\d:\d\d:\d\d\] ?)?\s*(Delay timeline \(in order\):|-?\d+:\d\d(:\d\d)? +- +-?\d+:\d\d(:\d\d)? +[-+]\d+ms \(|\.\.\. and \d+ more stretches)")


def is_timeline_line(line: str) -> bool:
    return bool(_TIMELINE.match(line))


# The lines that say how the delay was chosen from the windows are this app's own too (src/analysis/
# delay_selection.cpp: the rule is the Python app's, what is said of it is not: what was looked at, what was there,
# what was taken, once). The warning of a fallback and the line that names the delay are still the Python app's.
_SELECTION = re.compile(r"^(\[\d\d:\d\d:\d\d\] ?)?\[(Delay Selection|Early Cluster|First Stable)\]")


def is_selection_line(line: str) -> bool:
    return bool(_SELECTION.match(line))


# The Python job probes Source 1's frame rate again for every text subtitle track, and reads nothing of the answer
# (the rate comes from the properties read once for the job, the frame times from the frame index); this app makes
# no such probe, so its two lines are the Python job's alone (docs/plans/native-rewrite.md, "Differences from the
# Python app, on purpose").
_RATE_PROBE = re.compile(r"^(\[\d\d:\d\d:\d\d\] ?)?\[FPS Detection\]")


def is_rate_probe_line(line: str) -> bool:
    return bool(_RATE_PROBE.match(line))


def is_own_line(line: str) -> bool:
    """A line this app words its own way, or one it does not say: set aside on both sides of a comparison with the
    Python app."""
    return is_timeline_line(line) or is_selection_line(line) or is_rate_probe_line(line)


def without_own_lines(value):
    """A log (a list of lines, or anything holding such lists) without the lines of is_own_line."""
    if isinstance(value, list):
        return [without_own_lines(v) for v in value if not (isinstance(v, str) and is_own_line(v))]
    if isinstance(value, dict):
        return {k: without_own_lines(v) for k, v in value.items()}
    return value


def without_timeline(value):
    """A log (a list of lines, or anything holding such lists) without the delay timeline's lines."""
    if isinstance(value, list):
        return [without_timeline(v) for v in value if not (isinstance(v, str) and is_timeline_line(v))]
    if isinstance(value, dict):
        return {k: without_timeline(v) for k, v in value.items()}
    return value
