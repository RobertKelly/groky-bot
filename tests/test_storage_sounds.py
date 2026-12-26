#!/usr/bin/env python3
from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOUNDS = ("wake", "done", "error", "timer", "offline", "setup", "updating")
FAILED = 0


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
        return
    print(f"FAIL {name}", file=sys.stderr)
    FAILED += 1


def main() -> None:
    env = dict(os.environ, GROKY_STORAGE_PACK_ONLY="1")
    ran = subprocess.run([sys.executable, str(ROOT / "tools" / "build_storage.py")], cwd=ROOT, env=env,
                         capture_output=True, text=True)
    expect("storage image builds", ran.returncode == 0)
    image = ROOT / "assets" / "storage.bin"
    expect("storage image exists", image.is_file())
    sys.path.insert(0, str(ROOT / "tools" / "face"))
    from check_bake_deps import require_littlefs

    LittleFS = require_littlefs()
    fs = LittleFS(block_size=4096, block_count=image.stat().st_size // 4096)
    fs.context.buffer[:] = image.read_bytes()
    names = sorted(fs.listdir("/sounds"))
    expect("storage holds the seven spoken sounds", names == sorted(f"{name}.adpcm" for name in SOUNDS))
    expect("storage has no time clip", "time.adpcm" not in names)
    if FAILED:
        raise SystemExit(f"{FAILED} storage sound checks failed")
    print("storage sound checks passed")


if __name__ == "__main__":
    main()
