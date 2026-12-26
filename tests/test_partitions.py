#!/usr/bin/env python3
from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import check_mmap_layout  # noqa: E402

FAILED = 0
EXPECTED = {
    "nvs": ("data", "nvs", 0x9000, 0x6000),
    "otadata": ("data", "ota", 0xF000, 0x2000),
    "phy_init": ("data", "phy", 0x11000, 0x1000),
    "coredump": ("data", "coredump", 0x12000, 0xE000),
    "factory": ("app", "factory", 0x20000, 0x200000),
    "model": ("data", "spiffs", 0x220000, 0x300000),
    "ota_0": ("app", "ota_0", 0x520000, 0x570000),
    "ota_1": ("app", "ota_1", 0xA90000, 0x570000),
    "storage": ("data", "littlefs", 0x1000000, 0x1000000),
}


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
        return
    print(f"FAIL {name}", file=sys.stderr)
    FAILED += 1


def find_gen_esp32part() -> Path:
    candidates = []
    idf = os.environ.get("IDF_PATH")
    if idf:
        candidates.append(Path(idf) / "components" / "partition_table" / "gen_esp32part.py")
    candidates.extend(
        [
            Path("/opt/esp/idf/components/partition_table/gen_esp32part.py"),
            Path("/tmp/idf-tools/gen_esp32part.py"),
        ]
    )
    which = subprocess.run(["which", "gen_esp32part.py"], capture_output=True, text=True)
    if which.returncode == 0 and which.stdout.strip():
        candidates.append(Path(which.stdout.strip()))
    for path in candidates:
        if path.is_file():
            return path
    raise SystemExit("gen_esp32part.py not found; set IDF_PATH to ESP-IDF v5.5.6")


def parse_gen_table(text: str) -> dict[str, tuple[str, str, int, int]]:
    rows: dict[str, tuple[str, str, int, int]] = {}
    for line in text.splitlines():
        body = line.split("#", 1)[0].strip()
        if not body:
            continue
        parts = [part.strip() for part in body.split(",")]
        if len(parts) < 5 or parts[0].lower() == "name":
            continue
        rows[parts[0]] = (
            parts[1],
            parts[2],
            check_mmap_layout.parse_int(parts[3]),
            check_mmap_layout.parse_int(parts[4]),
        )
    return rows


def main() -> None:
    rows = check_mmap_layout.load_partitions()
    by_name = {row.name: row for row in rows}
    check_mmap_layout.require_mmap_safe(rows)
    expect("every named partition is present", set(EXPECTED) <= set(by_name))
    for name, (kind, subtype, offset, size) in EXPECTED.items():
        row = by_name[name]
        expect(f"{name} type", row.kind == kind and row.subtype == subtype)
        expect(f"{name} offset", row.offset == offset)
        expect(f"{name} size", row.size == size)
    expect("ota_1 ends at the 16 MB mmap limit", by_name["ota_1"].end == 0x1000000)
    expect("storage starts at 16 MB", by_name["storage"].offset == 0x1000000)
    expect("storage ends at 32 MB", by_name["storage"].end == 0x2000000)
    expect(
        "every mmapped partition ends at or before 16 MB",
        all(row.end <= 0x1000000 for row in rows if row.mmapped()),
    )
    expect(
        "factory and both OTA slots are app partitions",
        all(by_name[name].kind == "app" for name in ("factory", "ota_0", "ota_1")),
    )

    gen = find_gen_esp32part()
    binary = Path("/tmp/groky-partition-table.bin")
    subprocess.run(
        [sys.executable, str(gen), "--flash-size", "32MB", str(ROOT / "partitions.csv"), str(binary)],
        check=True,
        capture_output=True,
    )
    built = subprocess.run(
        [sys.executable, str(gen), "--flash-size", "32MB", str(binary)],
        check=True,
        capture_output=True,
        text=True,
    )
    generated = parse_gen_table(built.stdout)
    expect("gen_esp32part accepted the CSV", set(EXPECTED) <= set(generated))
    for name, expected in EXPECTED.items():
        expect(f"gen_esp32part {name}", generated.get(name) == expected)

    if FAILED:
        raise SystemExit(f"{FAILED} partition checks failed")
    print("partition checks passed")


if __name__ == "__main__":
    main()
