#!/usr/bin/env python3
"""The storage image install must name littlefs-python, not the missing littlefs distribution."""

from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "face"))

import check_bake_deps  # noqa: E402

FAILED = 0


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
        return
    print(f"FAIL {name}", file=sys.stderr)
    FAILED += 1


def main() -> None:
    workflow = (ROOT / ".github/workflows/build.yml").read_text()
    expect("workflow pins littlefs-python==0.19.2", "littlefs-python==0.19.2" in workflow)
    bare = re.search(r"pip\s+install\b[^\n]*?(?<![\w-])littlefs(?!-python)\b", workflow)
    expect("workflow does not pip-install the missing littlefs distribution", bare is None)
    docker = workflow.split("Build with espressif", 1)[1]
    guard = docker.find("tools/face/check_bake_deps.py")
    storage = docker.find("tools/build_storage.py")
    expect("missing littlefs fails before the first storage image build", 0 <= guard < storage)
    expect("no face pack bake is left in the workflow", "bake_face_scale.py" not in workflow)
    expect("the failure names the PyPI package", "littlefs-python==0.19.2" in check_bake_deps.MISSING)
    expect("the failure names the import", "import name is littlefs" in check_bake_deps.MISSING)
    ran = subprocess.run([sys.executable, str(ROOT / "tools" / "face" / "check_bake_deps.py")], check=False)
    expect("littlefs-python imports and can format an image", ran.returncode == 0)
    if FAILED:
        raise SystemExit(f"{FAILED} storage dependency checks failed")
    print("storage dependency checks passed")


if __name__ == "__main__":
    main()
