#pragma once

#include <stdbool.h>
#include <stdint.h>

#define OTA_VIEW_BG_RGB 0x2C2C2Cu
#define OTA_VIEW_RING_RGB 0xE8E8E8u
#define OTA_VIEW_TRACK_RGB 0x4A4A4Au

typedef struct {
    bool active;
    bool hide_face;
    bool allow_ppa;
    uint32_t bg_rgb;
    uint32_t ring_rgb;
    uint32_t track_rgb;
    int ring_permille;
} ota_view_t;

void ota_view_from_progress(int permille, ota_view_t *out);
bool ota_view_ppa_allowed(int permille, bool busy);
bool ota_view_holds_screen(int permille, bool busy);
bool ota_view_freeze_redraw(bool flashing);
bool ota_view_prompt_needed(bool staged, bool busy);
bool ota_view_install_ready(bool staged, bool busy);
