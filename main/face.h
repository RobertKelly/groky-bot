#pragma once

#include <stdbool.h>
#include <stdint.h>

void face_start(void);

/* Parse a protocol v1 show object. Returns false when v is not 1 or the
 * body is not an object. The string is not kept. */
bool face_submit_show(const char *json);

void face_on_state(int state);
void face_set_link(bool up);
bool face_link_up(void);
void face_start_minutes(int minutes);
void face_cancel_timers(void);
/* The time zone changed: read the idle clock from localtime_r again. Any task. */
void face_clock_resync(void);

/* LVGL thread, display lock already held. */
void face_ui_init(void *screen);
void face_ui_tick(void);

/* bit 0 a countdown arc is showing, bit 1 a timer is ringing. */
unsigned face_timer_view(void);
