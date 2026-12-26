#pragma once

#include <stdbool.h>

#include "lvgl.h"

/* Face behaviour that is not the clip player: backlight dimmer,
 * mic mute / DND, the volume slider, rim cues and the minimal clock.
 * Everything here is visual or an earcon; no words reach the face.
 * face_ux_start() runs from face_start(); the rest runs on the LVGL task. */

void face_ux_start(void);
void face_ux_init(lv_obj_t *screen);

typedef struct {
    int voice_state;      /* groky_state_t */
    bool ringing;         /* a timer is ringing */
    bool show_night;      /* "night" of the last idle frame (POST /show) */
    bool clock_valid;     /* wall clock known */
    int clock_seconds;    /* seconds since local midnight */
    bool idle_quiet;      /* idle, nothing shown, no touch for 15 s */
    int volume_alpha;     /* touch_gesture volume arc opacity */
    int hold_permille;    /* settings hold fill, -1 hidden */
} face_ux_ctx_t;

void face_ux_tick(const face_ux_ctx_t *ctx);
/* Any touch: bring the backlight to the set level for 30 s. */
void face_ux_touch(void);

bool face_ux_dnd(void);
void face_ux_set_dnd(bool on, const char *why);

/* Live volume while dragging the right rim; tick plays a soft step earcon. */
void face_ux_volume(int volume, bool tick);
/* Finger lifted: keep the level in NVS. */
void face_ux_volume_done(int volume);
int face_ux_volume_now(void);

/* Settings live preview and toggles. */
void face_ux_set_brightness(int pct, bool save);
void face_ux_set_auto_dim(bool on, int quiet_start_h, int quiet_end_h);
bool face_ux_reduced_motion(void);

/* Called with each new app state before the player sees it, so a night
 * or DND sleepy pose never covers listening or a reply. */
void face_ux_pre_state(int state);
