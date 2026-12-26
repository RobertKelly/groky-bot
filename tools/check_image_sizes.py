#!/usr/bin/env python3
from __future__ import annotations

import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from check_mmap_layout import load_partitions  # noqa: E402

MODEL_MARGIN = 64 * 1024


def slot_size(name: str) -> int:
    by_name = {row.name: row for row in load_partitions()}
    if name not in by_name:
        raise SystemExit(f"partitions.csv has no {name} partition")
    return by_name[name].size


def check_file(path: Path, slot: str, margin: int = 0) -> None:
    size = path.stat().st_size
    limit = slot_size(slot)
    if size > limit - margin:
        extra = f" with {margin} bytes of margin" if margin else ""
        raise SystemExit(f"{path} is {size} bytes; {slot} is {limit}{extra}")
    print(f"{path.name} {size} fits {slot} {limit}")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--app", type=Path)
    parser.add_argument("--factory", type=Path)
    parser.add_argument("--model", type=Path)
    parser.add_argument("--print-ota-slot", action="store_true")
    args = parser.parse_args()
    if args.print_ota_slot:
        print(slot_size("ota_0"))
        return
    if args.app:
        check_file(args.app, "ota_0")
        check_file(args.app, "ota_1")
    if args.factory:
        check_file(args.factory, "factory")
    if args.model:
        check_file(args.model, "model", MODEL_MARGIN)
    if not (args.app or args.factory or args.model):
        raise SystemExit("pass --app, --factory, --model, or --print-ota-slot")


if __name__ == "__main__":
    main()
