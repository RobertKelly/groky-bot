#!/usr/bin/env python3
from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REL = Path("espressif__esp_lvgl_adapter") / "src" / "display" / "display_manager.c"
CANDIDATES = (
    ROOT / "managed_components" / REL,
    ROOT / "factory" / "managed_components" / REL,
)

OLD = "        void *buf = display_manager_alloc_draw_buffer(cfg->draw_buf_pixels * color_size, false);"
NEW = "        void *buf = display_manager_alloc_draw_buffer(cfg->draw_buf_pixels * color_size, profile->use_psram);"


def patch_one(path: Path) -> None:
    text = path.read_text()
    if NEW in text:
        print(f"already patched {path}")
        return
    if OLD not in text:
        raise SystemExit(f"partial draw buffer allocation not found in {path}")
    path.write_text(text.replace(OLD, NEW, 1))
    print(f"patched {path}")


def main() -> None:
    found = False
    for path in CANDIDATES:
        if not path.is_file():
            print(f"LVGL adapter not fetched yet, skip {path}")
            continue
        found = True
        patch_one(path)
    if not found:
        print("no LVGL adapter copy fetched yet")


if __name__ == "__main__":
    main()
