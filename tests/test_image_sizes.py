#!/usr/bin/env python3
from __future__ import annotations

import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import check_image_sizes  # noqa: E402
import check_mmap_layout  # noqa: E402

FAILED = 0


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
        return
    print(f"FAIL {name}", file=sys.stderr)
    FAILED += 1


def run_check(args: list[str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(ROOT / "tools" / "check_image_sizes.py"), *args],
        capture_output=True,
        text=True,
    )


def main() -> None:
    model_slot = check_image_sizes.slot_size("model")
    ota_slot = check_image_sizes.slot_size("ota_0")
    expect("model partition is 3 MB", model_slot == 0x300000)
    expect("OTA slot is 0x570000", ota_slot == 0x570000)
    printed = run_check(["--print-ota-slot"])
    expect("print ota slot", printed.returncode == 0 and printed.stdout.strip() == str(ota_slot))

    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        fitting_model = folder / "srmodels.bin"
        fitting_model.write_bytes(b"\x00" * (model_slot - check_image_sizes.MODEL_MARGIN))
        tight_model = folder / "tight.bin"
        tight_model.write_bytes(b"\x00" * (model_slot - check_image_sizes.MODEL_MARGIN + 1))
        fitting_app = folder / "groky.bin"
        fitting_app.write_bytes(b"\x00" * 1024)
        big_app = folder / "big.bin"
        big_app.write_bytes(b"\x00" * (ota_slot + 1))

        ok_model = run_check(["--model", str(fitting_model)])
        bad_model = run_check(["--model", str(tight_model)])
        ok_app = run_check(["--app", str(fitting_app)])
        bad_app = run_check(["--app", str(big_app)])
        expect("model with margin fits", ok_model.returncode == 0)
        expect("model without margin fails", bad_model.returncode != 0)
        expect("app that fits the slot passes", ok_app.returncode == 0)
        expect("app larger than the slot fails", bad_app.returncode != 0)

    rows = check_mmap_layout.load_partitions()
    check_mmap_layout.require_mmap_safe(rows)
    if FAILED:
        raise SystemExit(f"{FAILED} image size checks failed")
    print("image size checks passed")


if __name__ == "__main__":
    main()
