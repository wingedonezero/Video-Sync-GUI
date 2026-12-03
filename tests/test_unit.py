"""vsg-unit (tests/unit/): the base module's own checks, and the one promise
of the process runner that needs a second process to watch: a child never
outlives the program that started it."""

import os
import signal
import subprocess
import time

from helpers import VSG_UNIT


def test_unit_checks():
    out = subprocess.run([str(VSG_UNIT)], capture_output=True, text=True, timeout=300)
    assert out.returncode == 0, out.stdout + out.stderr
    assert "FAILED" not in out.stdout and " 0 failed" in out.stdout


def alive(pid: int) -> bool:
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    # a zombie still answers kill(0): look at its state (it may be gone by now, between the two looks)
    try:
        with open(f"/proc/{pid}/stat") as f:
            return f.read().rsplit(")", 1)[1].split()[0] != "Z"
    except (ProcessLookupError, FileNotFoundError):
        return False


def test_a_child_dies_with_the_program_that_started_it(tmp_path):
    pid_file = tmp_path / "child.pid"
    holder = subprocess.Popen([str(VSG_UNIT), "hold-child", str(pid_file)])
    try:
        deadline = time.monotonic() + 10
        while not (pid_file.exists() and pid_file.read_text().strip()) and time.monotonic() < deadline:
            time.sleep(0.02)
        child = int(pid_file.read_text())
        assert alive(child) and holder.poll() is None

        # the program is killed outright: it gets no chance to clean up
        holder.send_signal(signal.SIGKILL)
        holder.wait(timeout=10)
        deadline = time.monotonic() + 5
        while alive(child) and time.monotonic() < deadline:
            time.sleep(0.02)
        assert not alive(child), "the child outlived the program that started it"
    finally:
        if holder.poll() is None:
            holder.kill()
