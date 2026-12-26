#!/usr/bin/env python3
"""Every firmware CI builds must open the realtime socket on api.grok.com.

This check fails if main/voice_client.c, or any app image CI uploads, still
contains the api.x.ai realtime URL or lacks the api.grok.com one.

usage: test_voice_host.py [DIST_DIR ...]

With no arguments only the sources are checked (this runs with the host
tests). Each DIST_DIR is a directory CI uploads as an artifact, such as
dist/groky-esp32p4.
"""

from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

OLD = b"wss://api.x.ai/v1/realtime"
NEW = b"wss://api.grok.com/v1/realtime"
# App images inside an uploaded dist directory. factory.bin is the offline
# recovery app and has no voice client, so it is not listed.
APP_IMAGES = ("groky.bin", "groky-flash.bin")

FAILED = 0


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
        return
    print(f"FAIL {name}", file=sys.stderr)
    FAILED += 1


def check_blob(name: str, data: bytes) -> None:
    expect(f"{name} has no {OLD.decode()}", OLD not in data)
    expect(f"{name} has {NEW.decode()}", NEW in data)


def check_dist(dist: Path) -> None:
    if not dist.is_dir():
        expect(f"{dist} exists", False)
        return
    found = [dist / n for n in APP_IMAGES if (dist / n).is_file()]
    expect(f"{dist} has an app image", bool(found))
    for image in found:
        check_blob(str(image), image.read_bytes())
    # Any other uploaded .bin that carries a realtime URL must carry the new one.
    for image in sorted(dist.glob("*.bin")):
        if image in found:
            continue
        data = image.read_bytes()
        if OLD in data or NEW in data:
            check_blob(str(image), data)


def main(argv: list[str]) -> None:
    if not argv:
        raise SystemExit("usage: test_voice_host.py DIST_DIR")
    for arg in argv:
        check_dist(Path(arg))
    if FAILED:
        raise SystemExit(f"{FAILED} voice host checks failed")
    print("voice host checks passed")


if __name__ == "__main__":
    main(sys.argv[1:])
