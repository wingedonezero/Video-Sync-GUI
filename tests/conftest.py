"""Fixtures for the native app's tests (run by ./build.sh test)."""

import os
import subprocess
import sys
from pathlib import Path

import pytest

# No test fetches from outside this machine: every program a test starts
# refuses an address that is not this machine's own (src/net/fetch.h). A
# test's files come from a server it starts itself (web_server.py).
os.environ["VSG_FETCH_ONLY_LOCAL"] = "1"

sys.path.insert(0, str(Path(__file__).resolve().parent))

from helpers import FFMPEG, VSG  # noqa: E402


def pytest_sessionstart(session: pytest.Session) -> None:
    if not VSG.exists():
        pytest.exit(f"{VSG} is not built: run ./build.sh test", returncode=2)


@pytest.fixture
def config(tmp_path: Path) -> Path:
    """A settings file path of this test's own (the file does not exist yet).
    The app log goes beside it, so a test never touches the real ones."""
    return tmp_path / "vsg.toml"


@pytest.fixture(scope="session")
def sample_mkv(tmp_path_factory: pytest.TempPathFactory) -> Path:
    """A two-second file made by our ffmpeg: MPEG-4 video at 24000/1001 and
    two AC-3 tracks, the second Japanese, forced and named."""
    path = tmp_path_factory.mktemp("media") / "sample.mkv"
    subprocess.run(
        [
            str(FFMPEG), "-v", "error", "-y",
            "-f", "lavfi", "-i", "testsrc=d=2:s=720x480:r=24000/1001",
            "-f", "lavfi", "-i", "sine=d=2:r=48000",
            "-f", "lavfi", "-i", "sine=d=2:r=44100:f=880",
            "-map", "0:v", "-map", "1:a", "-map", "2:a",
            "-c:v", "mpeg4", "-c:a", "ac3", "-ac:a:1", "2",
            "-metadata:s:a:0", "language=eng",
            "-metadata:s:a:1", "language=jpn", "-metadata:s:a:1", "title=Commentary",
            "-disposition:a:0", "default", "-disposition:a:1", "forced",
            str(path),
        ],
        check=True,
    )
    return path
