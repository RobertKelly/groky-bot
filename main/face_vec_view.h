#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#include "groky.h"

/* The vector face on the glass. It owns one full-screen
 * A8 image, double-buffered in PSRAM. A core-1 task below the wake
 * and AFE priorities steps the rig and rasterizes the next pose into the back buffer.
 * When only the face is on screen the PPA blends it into the panel framebuffers;
 * otherwise LVGL recolours it and invalidates only the dirty box. Nothing is
 * read from storage and nothing is inflated. No text, ever.
 *
 * All calls are for the LVGL task, except where noted. */

/* Allocates the buffers and draws the first frame before it returns, so
 * the face is up as soon as LVGL refreshes. */
void face_vec_view_attach(lv_obj_t *screen, int shape, uint32_t rgb, bool shown);
void face_vec_view_show(bool on);
/* Picks the PPA or LVGL path and swaps in a finished frame. */
void face_vec_view_tick(void);

void face_vec_view_set_state(groky_state_t state, bool asleep);
/* Working on or off. The rig still tracks it, but the face draws no dots
 * and keeps its size.
 * Independent of the state's own face. */
void face_vec_view_set_working(bool on);
/* Mood or pack sequence name ("done_b", "expr_sleepy", "blink", ...).
 * Returns false when the name means nothing to the rig. */
bool face_vec_view_set_sequence(const char *name);
/* Swipe up/down: a 280 ms polar morph. morph=false jumps. */
void face_vec_view_set_shape(int shape, bool morph);
void face_vec_view_set_color(uint32_t rgb);
void face_vec_view_set_backdrop(uint32_t rgb);
bool face_vec_view_fullscreen(void);
void face_vec_view_set_followup(bool on);
void face_vec_view_touch(int x, int y);
void face_vec_view_refresh(void);
void face_vec_view_pop(void);

void face_vec_view_stats(int *render_ms, int *fps);
