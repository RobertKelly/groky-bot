#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Dark glass is black. Light glass is the cream from SPEC 13.4. */
#define FACE_BG_BLACK 0x000000u
#define FACE_BG_CREAM 0xF8F8F6u

uint32_t face_theme_background(bool light);

/* color_index 0 is the white swatch. On a cream background that swatch
 * is drawn as a black bot so it stays visible. */
uint32_t face_theme_bot_rgb(bool light, int color_index, uint32_t swatch);

/* Paint state for the boot path. face_player_attach loads the saved
 * theme, face_ui_init then covers the screen in black, and
 * face_player_apply_theme restores the saved background. */
typedef struct {
    bool light;
    int color_index;
    uint32_t swatch;
    uint32_t bg;
    uint32_t bot;
} face_paint_t;

void face_theme_load(face_paint_t *paint, bool light, int color_index, uint32_t swatch);
void face_theme_cover_black(face_paint_t *paint);
void face_theme_apply(face_paint_t *paint);
