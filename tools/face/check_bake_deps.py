#!/usr/bin/env python3
"""Fail clearly when the storage-image dependency is missing.

tools/build_storage.py writes the LittleFS storage image (the sounds; no
face pack) with the import name ``littlefs``. PyPI
publishes that module as ``littlefs-python``. ``pip install littlefs``
finds no distribution.
"""

from __future__ import annotations

import sys

PIN = "littlefs-python==0.19.2"
MISSING = (
    "missing storage image dependency: import littlefs failed. "
    f"The PyPI package is {PIN}. "
    "The import name is littlefs. "
    "`pip install littlefs` finds no distribution."
)


def require_littlefs():
    try:
        from littlefs import LittleFS
    except ImportError:
        raise SystemExit(MISSING)
    fs = LittleFS(block_size=4096, block_count=4)
    fs.mkdir("/probe")
    with fs.open("/probe/ok", "wb") as handle:
        handle.write(b"ok")
    if not hasattr(fs, "context") or not hasattr(fs.context, "buffer"):
        raise SystemExit(
            f"{PIN} imported, but LittleFS.context.buffer is missing. "
            "build_storage.py cannot write the storage image."
        )
    return LittleFS


def main() -> None:
    require_littlefs()
    print(f"storage image dependency {PIN} import littlefs ok")


if __name__ == "__main__":
    main()
