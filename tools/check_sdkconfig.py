#!/usr/bin/env python3
"""Fail if sdkconfig disagrees with the memory and panel settings in the defaults.

ESP-IDF keeps an existing sdkconfig and does not refresh values that
were already set. A stale file silently drops queue-size, PSRAM
reserve, or LCD type changes. sdkconfig is gitignored; delete it and
rebuild when this check fails.
"""

from __future__ import annotations

import os
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
KEYS = (
    "CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL",
    "CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL",
    "CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP",
    "CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC",
    "CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC",
    "CONFIG_ESP_HOSTED_SDIO_TX_Q_SIZE",
    "CONFIG_ESP_HOSTED_SDIO_RX_Q_SIZE",
    "CONFIG_ESP_HOSTED_SDIO_OPTIMIZATION_RX_STREAMING_MODE",
    "CONFIG_WS_BUFFER_SIZE",
    "CONFIG_BSP_LCD_TYPE_720_720_4_INCH",
    "CONFIG_BSP_LCD_TYPE_800_800_3_4_INCH",
)
MEMORY_KEYS = KEYS[:10]


def defaults_paths() -> list[Path]:
    raw = os.environ.get("SDKCONFIG_DEFAULTS", "sdkconfig.defaults")
    paths: list[Path] = []
    for part in raw.split(";"):
        name = part.strip()
        if not name:
            continue
        path = Path(name)
        if not path.is_absolute():
            cwd_path = Path.cwd() / path
            path = cwd_path if cwd_path.is_file() else ROOT / path
        paths.append(path)
    return paths


def sdkconfig_path() -> Path:
    raw = os.environ.get("SDKCONFIG", "")
    if raw:
        path = Path(raw)
        if path.is_absolute():
            return path
        cwd_path = Path.cwd() / path
        return cwd_path if cwd_path.is_file() else ROOT / path
    return ROOT / "sdkconfig"


def assignments(path: Path) -> dict[str, str]:
    found: dict[str, str] = {}
    for line in path.read_text().splitlines():
        body = line.split("#", 1)[0].strip() if not line.strip().startswith("# CONFIG_") else line.strip()
        if body.startswith("# CONFIG_") and body.endswith("is not set"):
            name = body.split()[1]
            if name in KEYS:
                found[name] = "unset"
            continue
        if not body.startswith("CONFIG_") or "=" not in body:
            continue
        name, value = body.split("=", 1)
        if name in KEYS:
            found[name] = value
    return found


def merged_defaults() -> dict[str, str]:
    found: dict[str, str] = {}
    for path in defaults_paths():
        if not path.is_file():
            raise SystemExit(f"missing defaults file {path}")
        found.update(assignments(path))
    if found.get("CONFIG_BSP_LCD_TYPE_800_800_3_4_INCH") == "y":
        found["CONFIG_BSP_LCD_TYPE_720_720_4_INCH"] = "unset"
    elif found.get("CONFIG_BSP_LCD_TYPE_720_720_4_INCH") == "y":
        found.setdefault("CONFIG_BSP_LCD_TYPE_800_800_3_4_INCH", "unset")
    return found


def main() -> None:
    sdkconfig = sdkconfig_path()
    if not sdkconfig.is_file():
        print("sdkconfig not generated yet; defaults will be applied")
        return
    want = merged_defaults()
    have = assignments(sdkconfig)
    missing = [key for key in MEMORY_KEYS if key not in want]
    if missing:
        raise SystemExit(f"sdkconfig.defaults does not set {', '.join(missing)}")
    stale = []
    for key in KEYS:
        if key not in want:
            continue
        got = have.get(key, "absent")
        expect = want[key]
        if expect == "unset":
            if got not in ("unset", "absent"):
                stale.append(f"  {key}: sdkconfig has {got}, defaults say unset")
            continue
        if got != expect:
            stale.append(f"  {key}: sdkconfig has {got}, defaults say {expect}")
    if stale:
        raise SystemExit(
            "sdkconfig is stale and does not match sdkconfig.defaults:\n"
            + "\n".join(stale)
            + "\nDelete sdkconfig and rebuild so ESP-IDF regenerates it."
        )
    print("sdkconfig matches the PSRAM, SDIO and panel defaults")


if __name__ == "__main__":
    main()
