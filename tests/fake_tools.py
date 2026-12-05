"""Stand-ins for mkvmerge, mkvextract and ffmpeg: small shell scripts that do
what their environment variables say. The reference scripts run the Python
app against them, and the tests run the native app against the very same
scripts, so both sides see identical tool behaviour, failures included,
without any real media.

  mkvmerge     prints the file named by VSG_FAKE_MKVMERGE_JSON, exits with
               VSG_FAKE_MKVMERGE_EXIT (default 0)
  mkvextract   for each "id:path" argument does what VSG_FAKE_EXTRACT says
               for that id ("3=missing 5=empty"; default: writes a few bytes),
               exits with VSG_FAKE_EXTRACT_EXIT (default 0)
  ffprobe      prints the file named by VSG_FAKE_FFPROBE_JSON, exits with
               VSG_FAKE_FFPROBE_EXIT (default 0)
  ffmpeg       writes its last argument; VSG_FAKE_FFMPEG=copy-fails makes a
               stream copy fail, =fail makes every run fail
"""

from pathlib import Path

MKVMERGE = """#!/bin/sh
cat "$VSG_FAKE_MKVMERGE_JSON"
exit "${VSG_FAKE_MKVMERGE_EXIT:-0}"
"""

MKVEXTRACT = """#!/bin/sh
shift 2
echo "Extracting to fake files."
for spec in "$@"; do
    id=${spec%%:*}
    path=${spec#*:}
    action=ok
    for rule in $VSG_FAKE_EXTRACT; do
        [ "${rule%%=*}" = "$id" ] && action=${rule#*=}
    done
    case $action in
        ok) printf 'data of %s\\n' "$id" > "$path" ;;
        empty) : > "$path" ;;
        missing) echo "Error: track $id could not be written." ;;
    esac
    echo "Progress: 50%"
done
echo "Progress: 100%"
exit "${VSG_FAKE_EXTRACT_EXIT:-0}"
"""

FFPROBE = """#!/bin/sh
cat "$VSG_FAKE_FFPROBE_JSON"
exit "${VSG_FAKE_FFPROBE_EXIT:-0}"
"""

FFMPEG = """#!/bin/sh
for last; do :; done
copy=no
for arg in "$@"; do [ "$arg" = copy ] && copy=yes; done
if [ "$VSG_FAKE_FFMPEG" = fail ] || { [ "$VSG_FAKE_FFMPEG" = copy-fails ] && [ $copy = yes ]; }; then
    echo "Error: codec not supported by the fake ffmpeg." >&2
    exit 1
fi
printf 'RIFFfake' > "$last"
"""


def write(folder: Path) -> dict[str, str]:
    """Writes the scripts into folder; returns name -> path."""
    folder.mkdir(parents=True, exist_ok=True)
    paths = {}
    for name, text in (("mkvmerge", MKVMERGE), ("mkvextract", MKVEXTRACT), ("ffmpeg", FFMPEG), ("ffprobe", FFPROBE)):
        path = folder / name
        path.write_text(text)
        path.chmod(0o755)
        paths[name] = str(path)
    return paths
