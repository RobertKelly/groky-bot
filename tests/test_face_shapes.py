#!/usr/bin/env python3
from __future__ import annotations

import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FAILED = 0


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
        return
    print(f"FAIL {name}", file=sys.stderr)
    FAILED += 1


def main() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "test_face_vec_raster"
        dump = Path(tmp) / "shapes.bin"
        subprocess.check_call([
            "gcc", "-Wall", "-Werror", "-O2", "-I", str(ROOT / "main"),
            str(ROOT / "tests" / "test_face_vec_raster.c"),
            str(ROOT / "main" / "face_vec_raster.c"),
            str(ROOT / "main" / "face_vec_shape.c"),
            str(ROOT / "main" / "face_vec_rig.c"),
            "-o", str(exe), "-lm",
        ])
        subprocess.check_call([str(exe), str(dump)], stdout=subprocess.DEVNULL)
        data = dump.read_bytes()
        frame = 720 * 720
        expect("raster dump holds the 25 idle frames", len(data) >= 25 * frame)
        for i in range(25):
            chunk = data[i * frame:(i + 1) * frame]
            lit = sum(1 for b in chunk if b)
            expect(f"shape {i} draws a body", lit > 1000)
            expect(f"shape {i} leaves the panel edge clear", chunk[0] == 0 and chunk[-1] == 0)
    if FAILED:
        raise SystemExit(f"{FAILED} face shape checks failed")
    print("face shape checks passed")


if __name__ == "__main__":
    main()
