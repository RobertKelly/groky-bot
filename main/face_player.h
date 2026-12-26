#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sdkconfig.h"
#include "lvgl.h"

#include "groky.h"

/* Draw the Grok Bot face: the polar vector face (face_vec_view.c), with all
 * 25 canonical shapes. No raster pack is read. No text. */
void face_player_attach(lv_obj_t *screen);
/* Paint the saved theme again. face_ui_init fills the screen black
 * after attach, so boot must call this once the widgets exist. */
void face_player_apply_theme(void);
void face_player_set_app_state(groky_state_t state);
bool face_player_set_sequence(const char *name);
bool face_player_set_color(const char *name);
bool face_player_set_shape(const char *name);
/* A named bot's colour / shape (NULL keeps it) for one reply,
 * never saved; restore puts the user's saved look back. LVGL task. */
void face_player_look_override(const char *color, const char *shape);
void face_player_look_restore(void);
const char *face_player_shape(void);
bool face_player_fullscreen(void);
bool face_player_set_fullscreen(bool on);
void face_player_touch(int x, int y);
/* Always FVS_SHAPE_COUNT (8): every canonical shape is drawn. */
int face_player_shape_count(void);
/* True for every canonical index 0..FVS_SHAPE_COUNT-1. */
bool face_player_has_shape(int canon_index);
void face_player_set_theme(bool light);
/* Readiness for the face colour, once per UI tick (LVGL task). The face
 * is dim gray until Wi-Fi is connected and the link flag is up, then
 * fades to its colour (face_ready.h). */
void face_player_set_link_ready(bool wifi_connected, bool link_up, int64_t now_ms);
void face_player_tick(void);
/* Wake pop: 1.0 -> 1.06 -> 1.0 over 160 ms (no overshoot with reduced
 * motion). LVGL task only. */
void face_player_pop(void);

/* Last vector render time (decode is always 0), and frames per second. */
void face_player_stats(int *decode_ms, int *blit_ms, int *fps);
const char *face_player_sequence(void);
const char *face_player_color(void);
bool face_player_theme_light(void);
