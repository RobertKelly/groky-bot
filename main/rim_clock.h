#pragma once

#include <stdbool.h>

#include "groky_panel.h"

/* Minimal clock drawn on the rim of the round glass: twelve hour
 * dots, an hour arc from 12 o'clock to the hour hand, and a minute dot.
 * No digits, no words, no AM/PM. Pure C, host tested.
 *
 * Angles are tenths of a degree, clockwise from 12 o'clock ("clock"
 * angles). LVGL arcs start at 3 o'clock, so rim_clock_lv_deg() converts. */

#define RIM_CENTER GROKY_PANEL_CENTER
#define RIM_DOT_RADIUS GROKY_PX(326)  /* hour dots, inside the timer arcs */
#define RIM_HAND_RADIUS GROKY_PX(300) /* minute dot */

typedef enum {
    RIM_CLOCK_HIDDEN = 0,
    RIM_CLOCK_DIM,  /* backlight is down: fainter marks */
    RIM_CLOCK_FULL,
} rim_clock_mode_t;

/* Hour hand: 30 degrees an hour plus half a degree a minute. 12:00 and
 * 00:00 are both 0. */
int rim_clock_hour_deg10(int hour, int minute);
/* Minute hand: 6 degrees a minute plus a tenth of a degree a second. */
int rim_clock_minute_deg10(int minute, int second);
/* LVGL arc angle in whole degrees (0 = 3 o'clock, clockwise). */
int rim_clock_lv_deg(int clock_deg10);
/* Point on a circle around the panel centre. */
void rim_clock_point(int clock_deg10, int radius, int *x, int *y);
/* Shown only when the mode is on, Groky is idle (or dimmed), and the
 * wall clock is synced. An unsynced clock is never guessed. */
rim_clock_mode_t rim_clock_mode(bool enabled, bool synced, bool idle, bool dimmed);
/* Opacity 0..255 of the marks in a mode. */
int rim_clock_opa(rim_clock_mode_t mode);
/* Seconds since midnight to hour, minute, second, wrapping each day. */
void rim_clock_split(long long seconds, int *hour, int *minute, int *second);
