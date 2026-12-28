#!/usr/bin/env python3
from __future__ import annotations

import argparse
import binascii
import os
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from check_mmap_layout import load_partitions, require_mmap_safe  # noqa: E402

MODEL_MARGIN = 64 * 1024


def ota_crc(seq: int) -> int:
    return binascii.crc32(struct.pack("<I", seq), 0xFFFFFFFF) & 0xFFFFFFFF


def ota_data() -> bytes:
    entry = struct.pack("<I20sII", 1, b"\x00" * 20, 0, ota_crc(1))
    if len(entry) != 32:
        raise SystemExit("OTA select entry must be 32 bytes")
    sector = entry + b"\xff" * (0x1000 - len(entry))
    return sector + sector


def place(image: bytearray, address: int, blob: bytes) -> None:
    end = address + len(blob)
    if end > len(image):
        image.extend(b"\xff" * (end - len(image)))
    image[address:end] = blob


def require_fit(label: str, blob: bytes, slot_size: int, margin: int = 0) -> None:
    limit = slot_size - margin
    if len(blob) > limit:
        extra = f" with {margin} bytes of margin" if margin else ""
        raise SystemExit(f"{label} is {len(blob)} bytes; the slot is {slot_size}{extra}")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    parser.add_argument("--factory", type=Path, default=ROOT / "factory" / "build" / "groky_factory.bin")
    args = parser.parse_args()
    build = args.build if args.build.is_absolute() else ROOT / args.build
    factory_path = args.factory if args.factory.is_absolute() else ROOT / args.factory
    bootloader = (build / "bootloader" / "bootloader.bin").read_bytes()
    table = (build / "partition_table" / "partition-table.bin").read_bytes()
    app = (build / "groky.bin").read_bytes()
    models = (build / "srmodels" / "srmodels.bin").read_bytes()
    factory = factory_path.read_bytes()
    rows = load_partitions(ROOT / "partitions.csv")
    require_mmap_safe(rows)
    by_name = {row.name: row for row in rows}
    slot = by_name["factory"]
    app_slot = by_name["ota_0"]
    model_slot = by_name["model"]
    ota_slot = by_name["otadata"]
    require_fit("factory image", factory, slot.size)
    require_fit("app image", app, app_slot.size)
    require_fit("model image", models, model_slot.size, MODEL_MARGIN)

    image = bytearray()
    place(image, 0x2000, bootloader)
    place(image, 0x8000, table)
    place(image, ota_slot.offset, ota_data())
    place(image, slot.offset, factory)
    place(image, app_slot.offset, app)
    place(image, model_slot.offset, models)
    storage_slot = by_name.get("storage")
    storage_path = ROOT / "assets" / "storage.bin"
    storage = storage_path.read_bytes() if storage_path.is_file() else b""
    if storage_slot is not None and storage:
        require_fit("storage image", storage, storage_slot.size)
        place(image, storage_slot.offset, storage)
    out = build / "groky-flash.bin"
    out.write_bytes(image)

    factory_rel = Path(os.path.relpath(factory_path, build))
    flash_args = build / "flash_args"
    flash_args.write_text(
        "\n".join(
            [
                "--flash_mode dio --flash_freq 80m --flash_size 32MB",
                "0x2000 bootloader/bootloader.bin",
                "0x8000 partition_table/partition-table.bin",
                f"0x{ota_slot.offset:x} ota_data_initial.bin",
                f"0x{slot.offset:x} {factory_rel}",
                f"0x{app_slot.offset:x} groky.bin",
                f"0x{model_slot.offset:x} srmodels/srmodels.bin",
                *([f"0x{storage_slot.offset:x} ../assets/storage.bin"] if storage_slot is not None and storage else []),
                "",
            ]
        )
    )
    (build / "ota_data_initial.bin").write_bytes(ota_data())
    print(f"wrote {out} ({len(image)} bytes)")
    print(f"factory {len(factory)} app {len(app)} models {len(models)} storage {len(storage)}")


if __name__ == "__main__":
    main()
