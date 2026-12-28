#pragma once

#include <stdbool.h>

/* User preferences, NVS namespace "groky_ux". Loaded once from
 * face_start(); setters save straight away (they run on a touch release
 * or a settings tap, never per frame). */

typedef struct {
    int volume;         /* 0..100, speaker */
    int brightness;     /* 10..100, backlight */
    bool auto_bright;   /* follow the room light, if a sensor is fitted */
    bool auto_dim;      /* quiet hours / idle frame night dim */
    int quiet_start_h;  /* 0..23 */
    int quiet_end_h;    /* 0..23 */
    bool clock_mode;    /* minimal rim clock when idle */
    bool reduced_motion;
    bool dnd;           /* mic muted / do not disturb */
    int earcon_level;   /* 0..100 */
} ux_prefs_t;

void ux_prefs_load(void);
const ux_prefs_t *ux_prefs(void);
/* True once a volume was saved; boot applies it to the codec. */
bool ux_prefs_have_volume(void);

void ux_prefs_set_volume(int volume);
void ux_prefs_set_brightness(int pct);
void ux_prefs_set_auto_bright(bool on);
void ux_prefs_set_auto_dim(bool on);
void ux_prefs_set_quiet_hours(int start_h, int end_h);
void ux_prefs_set_clock_mode(bool on);
void ux_prefs_set_reduced_motion(bool on);
void ux_prefs_set_dnd(bool on);
void ux_prefs_set_earcon_level(int level);
