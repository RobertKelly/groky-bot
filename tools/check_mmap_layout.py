#!/usr/bin/env python3
from __future__ import annotations

from pathlib import Path

MMAP_LIMIT = 0x1000000
FLASH_END = 0x2000000
ROOT = Path(__file__).resolve().parents[1]
TABLE = ROOT / "partitions.csv"


class Partition:
    def __init__(self, name: str, kind: str, subtype: str, offset: int, size: int):
        self.name = name
        self.kind = kind
        self.subtype = subtype
        self.offset = offset
        self.size = size

    @property
    def end(self) -> int:
        return self.offset + self.size

    def mmapped(self) -> bool:
        if self.kind == "app":
            return True
        return self.name == "model" or self.subtype == "spiffs"


def parse_int(text: str) -> int:
    token = text.strip().lower()
    mult = 1
    if token.endswith("m"):
        mult = 1024 * 1024
        token = token[:-1]
    elif token.endswith("k"):
        mult = 1024
        token = token[:-1]
    return int(token, 0) * mult


def load_partitions(path: Path = TABLE) -> list[Partition]:
    rows: list[Partition] = []
    for line in path.read_text().splitlines():
        body = line.split("#", 1)[0].strip()
        if not body:
            continue
        parts = [part.strip() for part in body.split(",")]
        if len(parts) < 5 or parts[0].lower() == "name":
            continue
        rows.append(
            Partition(parts[0], parts[1], parts[2], parse_int(parts[3]), parse_int(parts[4]))
        )
    if not rows:
        raise SystemExit(f"{path} has no partitions")
    return rows


def require_mmap_safe(rows: list[Partition]) -> None:
    rows = sorted(rows, key=lambda row: row.offset)
    cursor = 0
    for row in rows:
        if row.offset < cursor:
            raise SystemExit(
                f"{row.name} at 0x{row.offset:x} overlaps the previous partition"
            )
        if row.end > FLASH_END:
            raise SystemExit(
                f"{row.name} ends at 0x{row.end:x}, past the 32 MB flash"
            )
        if row.mmapped() and row.end > MMAP_LIMIT:
            raise SystemExit(
                f"{row.name} ends at 0x{row.end:x}, past the 16 MB mmap limit "
                f"(0x{MMAP_LIMIT:x}). Move it below 16 MB; do not enable the "
                "experimental 32-bit quad cache."
            )
        align = 0x10000 if row.kind == "app" or row.mmapped() else 0x1000
        if row.offset % align != 0:
            raise SystemExit(
                f"{row.name} offset 0x{row.offset:x} is not {align // 1024} KB aligned"
            )
        cursor = row.end


def main() -> None:
    rows = load_partitions()
    require_mmap_safe(rows)
    mapped = [row for row in rows if row.mmapped()]
    print("mmapped partitions end at or before 0x1000000:")
    for row in mapped:
        print(f"  {row.name:8} 0x{row.offset:07x} + 0x{row.size:x} = 0x{row.end:07x}")


if __name__ == "__main__":
    main()
