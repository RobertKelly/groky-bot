#!/usr/bin/env python3
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from check_mmap_layout import load_partitions  # noqa: E402

DIRAM_MAX = 196608


def ota_slot_bytes() -> int:
    by_name = {row.name: row for row in load_partitions()}
    return by_name["ota_0"].size


def diram_used(map_text: str) -> int:
    dram = 0
    for line in map_text.splitlines():
        match = re.match(r"^\.dram0\.\S+\s+0x[0-9a-fA-F]+\s+0x([0-9a-fA-F]+)", line)
        if match:
            dram += int(match.group(1), 16)
            continue
        match = re.match(r"^\s+\.dram0\.\S+\s+0x[0-9a-fA-F]+\s+0x([0-9a-fA-F]+)", line)
        if match:
            dram += int(match.group(1), 16)
    if dram:
        return dram
    m = re.search(r"dram0_0_seg\s+0x[0-9a-fA-F]+\s+0x([0-9a-fA-F]+)", map_text)
    if m:
        return int(m.group(1), 16)
    return 0


def main() -> None:
    if len(sys.argv) < 2:
        raise SystemExit("usage: check_dma_map.py build/groky.map [build/groky.bin]")
    map_path = Path(sys.argv[1])
    if not map_path.is_file():
        raise SystemExit(f"missing map {map_path}")
    text = map_path.read_text(errors="replace")
    used = diram_used(text)
    print(f"DIRAM used {used} bytes (limit {DIRAM_MAX})")
    if used <= 0:
        raise SystemExit("could not read DIRAM usage from the map")
    if used > DIRAM_MAX:
        raise SystemExit(f"DIRAM {used} exceeds the internal RAM budget {DIRAM_MAX}")
    if len(sys.argv) >= 3:
        bin_path = Path(sys.argv[2])
        if not bin_path.is_file():
            raise SystemExit(f"missing app binary {bin_path}")
        size = bin_path.stat().st_size
        slot = ota_slot_bytes()
        print(f"{bin_path.name} {size} bytes (OTA slot {slot})")
        if size > slot:
            raise SystemExit(f"{bin_path.name} is larger than the {slot} byte OTA slot")
    print("dma map budget ok")


if __name__ == "__main__":
    main()
