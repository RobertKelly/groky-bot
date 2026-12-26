#!/usr/bin/env python3
"""Adjust every Waveshare BSP copy after the component is fetched.

The published BSP 3.0.1 calls the backlight init twice. The second call
finds GPIO 26 already reserved and logs that the pin is not usable.
The main app and the factory app each keep their own managed_components
tree, so both copies have to be patched.

Tear avoidance stays TRIPLE_PARTIAL. That is what Waveshare example 08
uses on this 720x720 panel. Full-frame triple buffering redraws every
pixel in the DPI buffers and, on this chip, only presents a frame every
few seconds.
"""

from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BSP_NAME = Path("waveshare__esp32_p4_wifi6_touch_lcd_xc") / "esp32_p4_wifi6_touch_lcd_xc.c"
CANDIDATES = (
    ROOT / "managed_components" / BSP_NAME,
    ROOT / "factory" / "managed_components" / BSP_NAME,
)

OLD_BRIGHTNESS = """    BSP_ERROR_CHECK_RETURN_NULL(esp_lv_adapter_init(&cfg->lv_adapter_cfg));

    BSP_ERROR_CHECK_RETURN_NULL(bsp_display_brightness_init());

    BSP_NULL_CHECK(disp = bsp_display_lcd_init(cfg), NULL);
"""

NEW_BRIGHTNESS = """    BSP_ERROR_CHECK_RETURN_NULL(esp_lv_adapter_init(&cfg->lv_adapter_cfg));

    /* Backlight PWM is initialized inside bsp_display_new(). Calling it
     * here as well reserves GPIO 26 a second time. */
    BSP_NULL_CHECK(disp = bsp_display_lcd_init(cfg), NULL);
"""

FULL_TEAR = "ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_FULL"
PARTIAL_TEAR = "ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL"
INTERNAL_DRAW = "            .use_psram = false,"
PSRAM_DRAW = "            .use_psram = true,"


def patch_one(path: Path) -> None:
    text = path.read_text()
    changed = False
    if OLD_BRIGHTNESS in text:
        text = text.replace(OLD_BRIGHTNESS, NEW_BRIGHTNESS, 1)
        changed = True
    if FULL_TEAR in text:
        text = text.replace(FULL_TEAR, PARTIAL_TEAR)
        changed = True
    if INTERNAL_DRAW in text:
        text = text.replace(INTERNAL_DRAW, PSRAM_DRAW)
        changed = True
    if changed:
        path.write_text(text)
        print(f"patched {path}")
    else:
        print(f"already patched {path}")


def main() -> None:
    found = False
    for path in CANDIDATES:
        if not path.is_file():
            print(f"BSP not fetched yet, skip {path}")
            continue
        found = True
        patch_one(path)
    if not found:
        print("no Waveshare BSP copy fetched yet")


if __name__ == "__main__":
    main()
