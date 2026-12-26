#pragma once

#include <stdbool.h>
#include <stdint.h>

/* The face is dim and gray until Groky can work: Wi-Fi has an address
 * AND the link flag (face_set_link) is up. Groky sets the link up at boot,
 * so in practice the face dims only without Wi-Fi. Once both are up the
 * normal colour fades in; when either drops the face fades back to gray.
 * No text and no dots: only the face's own recolour changes.
 *
 * Pure C, no ESP-IDF: tests/test_face_ready.c drives it on the host.
 * face_player.c owns one face_ready_t on the LVGL task. */

/* Dim -> colour (and back) blend time. */
#define FACE_READY_FADE_MS 450
/* A drop must last this long before the face goes gray again, so a
 * momentary blip does not flash it. Boot is gray with no wait. */
#define FACE_READY_DROP_HOLD_MS 1000
/* mix: 0 is the offline gray, FACE_READY_FULL the normal colour. */
#define FACE_READY_FULL 1000
/* The offline gray: the colour's luma, kept at least this far from the
 * background so every swatch stays visible, then pulled this share of
 * the way back toward the background. */
#define FACE_READY_DIM_CONTRAST 144
#define FACE_READY_DIM_KEEP_PCT 50

/* All-zero is the boot state: offline, fully gray. */
typedef struct {
    int mix;
    bool online;
    bool timed;
    int64_t last_ms;
    bool dropping;
    int64_t drop_ms;
} face_ready_t;

/* The readiness condition itself. */
bool face_ready_online(bool wifi_connected, bool link_up);

void face_ready_init(face_ready_t *r);
/* Feed the current signals once per UI tick. Returns true when mix
 * changed (the caller re-applies the face colour). */
bool face_ready_step(face_ready_t *r, bool wifi_connected, bool link_up, int64_t now_ms);
/* Debounced readiness (the fade target). */
bool face_ready_is_online(const face_ready_t *r);
int face_ready_mix(const face_ready_t *r);

/* The offline gray for a face colour on a background (0xRRGGBB). */
uint32_t face_ready_dim_rgb(uint32_t rgb, uint32_t bg);
/* The colour to draw at this mix, eased. mix >= FACE_READY_FULL returns
 * rgb unchanged, so the online face is exactly the normal face. */
uint32_t face_ready_rgb(uint32_t rgb, uint32_t bg, int mix);
