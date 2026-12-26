#pragma once

#include <stdbool.h>

/* Whether a timer's 704 px countdown arc should be drawn.
 *
 * A finished timer keeps its slot (on, fired) while it rings, and its arc
 * then shows only the dark full-circle track at value 0. That LVGL arc is
 * drawn with radius masks over its whole box, and the face redraws part of
 * the screen on almost every frame, so the track was redrawn again and
 * again while a timer rang: the task watchdog caught CPU 0 in lv_arc_draw
 * and lv_draw_mask_radius. The amber ringing ring already shows the state,
 * so the arc is hidden once its timer has fired. A timer that is still
 * counting down keeps its arc, even while another timer rings.
 *
 * Pure C, no LVGL: host-tested in tests/test_timer_arc.c. */
static inline bool timer_arc_visible(bool on, int seconds, bool fired)
{
    return on && seconds > 0 && !fired;
}
