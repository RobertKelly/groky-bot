#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

/* Responsiveness rules for the face. Pure C (no ESP-IDF headers) so the
 * host tests compile this file.
 *
 * Ask the decoder for the frame that will be due when its decode finishes
 * (ux_pace_lead), never freeze on a missing frame (ux_pace_pick), and hand
 * state changes to the LVGL task through a latest-wins mailbox
 * (ux_mailbox). */

#define UX_FRAME_US 33333
#define UX_FRAME_MS 33

/* Wake pop: 1.0 -> 1.06 -> 1.0 over 160 ms, peak at 60 ms. 256 is 1.0
 * (LV_SCALE_NONE). The pose has to change inside 100 ms of the wake. */
#define UX_POP_MS 160
#define UX_POP_PEAK_MS 60
#define UX_SCALE_ONE 256
#define UX_POP_PEAK_SCALE 271 /* 1.06 * 256 = 271.4 */
#define UX_WAKE_BUDGET_MS 100

/* Decode lead and fallback window, in 30 fps frames. */
#define UX_PACE_MAX_LEAD 3
#define UX_PACE_MAX_BACK 4
#define UX_PACE_MAX_AHEAD 3

/* Scale (256 = 1.0) at elapsed_ms after the wake. Reduced motion has no
 * overshoot. Outside 0..UX_POP_MS the scale is exactly 1.0. */
int ux_pop_scale(int elapsed_ms, bool reduced_motion);
bool ux_pop_done(int elapsed_ms, bool reduced_motion);

typedef struct {
    int ewma_us;   /* smoothed decode time of one frame */
    int samples;
    int exact;     /* presents of the due frame */
    int fallbacks; /* presents of a nearby frame instead of a stall */
} ux_pace_t;

void ux_pace_init(ux_pace_t *p);
/* The decode worker reports each frame's read + inflate time. */
void ux_pace_note_decode(ux_pace_t *p, int decode_us);
/* Frames to ask for ahead of the due frame so a decode lands on time.
 * 0 while a decode fits in one frame period, at most UX_PACE_MAX_LEAD. */
int ux_pace_lead(const ux_pace_t *p);

/* When the due frame (seq, target) is not decoded, choose a decoded slot
 * to show instead so the face never freezes: the earliest frame ahead
 * within UX_PACE_MAX_AHEAD (the decoder ran ahead), else the newest frame
 * behind within UX_PACE_MAX_BACK. Returns the slot, or -1. */
int ux_pace_pick(const int *slot_seq, const int *slot_frame, int slots, int seq, int target);

/* Latest-wins hand-off from any task to the LVGL task. post() never
 * blocks and never takes a lock, so the wake and touch paths cannot stall
 * behind a slow inflate or draw. take() reports a value once. */
typedef struct {
    atomic_uint seq;
    atomic_int value;
    unsigned seen;
} ux_mailbox_t;

void ux_mailbox_init(ux_mailbox_t *m, int initial);
void ux_mailbox_post(ux_mailbox_t *m, int value);
bool ux_mailbox_take(ux_mailbox_t *m, int *value);
