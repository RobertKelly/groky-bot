#!/usr/bin/env python3
"""Fail if sdkconfig disagrees with the memory settings in sdkconfig.defaults.

ESP-IDF keeps an existing sdkconfig and does not refresh values that
were already set. A stale file silently drops queue-size and PSRAM
reserve changes. sdkconfig is gitignored; delete it and rebuild when
this check fails.
"""

from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULTS = ROOT / "sdkconfig.defaults"
SDKCONFIG = ROOT / "sdkconfig"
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
)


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


def main() -> None:
    if not SDKCONFIG.is_file():
        print("sdkconfig not generated yet; defaults will be applied")
        return
    want = assignments(DEFAULTS)
    have = assignments(SDKCONFIG)
    missing = [key for key in KEYS if key not in want]
    if missing:
        raise SystemExit(f"sdkconfig.defaults does not set {', '.join(missing)}")
    stale = []
    for key in KEYS:
        if have.get(key) != want[key]:
            stale.append(f"  {key}: sdkconfig has {have.get(key, 'absent')}, defaults say {want[key]}")
    if stale:
        raise SystemExit(
            "sdkconfig is stale and does not match sdkconfig.defaults:\n"
            + "\n".join(stale)
            + "\nDelete sdkconfig and rebuild so ESP-IDF regenerates it."
        )
    print("sdkconfig matches the PSRAM and SDIO defaults")


if __name__ == "__main__":
    main()
