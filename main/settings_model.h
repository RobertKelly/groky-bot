#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "groky_panel.h"

/* Layout and navigation rules for the round settings menu. Pure C, host
 * tested. settings_ui.c draws with LVGL; words appear only there. */

#define SETTINGS_PANEL_PX GROKY_PANEL_PX
#define SETTINGS_RADIUS GROKY_PANEL_CENTER
#define SETTINGS_BEZEL_MARGIN GROKY_PX(28) /* keep clear of the round bezel */
#define SETTINGS_TARGET_PX GROKY_PX(72)    /* thumb target height, >= 64 */
#define SETTINGS_MIN_TARGET_PX GROKY_PX(64)
#define SETTINGS_ROW_GAP GROKY_PX(10)

typedef enum {
    SETTINGS_HOME = 0,
    SETTINGS_CONTROLS,
    SETTINGS_DISPLAY,
    SETTINGS_AUDIO,
    SETTINGS_NETWORK,
    SETTINGS_STATUS,
    SETTINGS_SYSTEM,
    SETTINGS_PAGE_COUNT
} settings_page_t;

const char *settings_page_title(settings_page_t page);
/* Next and Back walk the six category pages in order and wrap. Home stays
 * Home for both. */
settings_page_t settings_page_next(settings_page_t page);
settings_page_t settings_page_prev(settings_page_t page);
bool settings_page_valid(int page);

/* Widest a row of height h centred at y (panel pixels) can be and still
 * sit inside the circle less the bezel margin. 0 when it does not fit. */
int settings_safe_width(int y_center, int h);
/* Top of the scroll area and its height, for a header and a footer of
 * target height inside the circle. */
void settings_content_box(int *y, int *h, int *w);

#define SETTINGS_SCAN_RETRIES 5
#define SETTINGS_SCAN_RETRY_MS 800
bool settings_scan_retry(bool failed, int attempts, int64_t since_ms);
void settings_pass_layout(int *field_y, int *field_h, int *field_w, int *kb_y, int *kb_h, int *kb_w);

/* "3d 04h 12m", "4h 12m", "12m 5s". */
void settings_format_uptime(int64_t seconds, char *out, size_t out_len);
/* Bytes as "12.3 MB", "512 KB". */
void settings_format_bytes(uint32_t bytes, char *out, size_t out_len);
/* Brightness slider values, 10..100 in steps of 5. */
int settings_brightness_snap(int pct);
/* Quiet hour pickers step 0..23 and wrap. */
int settings_hour_step(int hour, int delta);
