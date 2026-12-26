#pragma once

#include <stdbool.h>

/* The glass shows no words outside settings. Captions were taken off in
 * 962964e; cards, dials and notifications are text boxes too (the dark
 * translucent box over the face was a card from a /v1/show). Timer arcs
 * carry no words and keep running. */
bool face_overlay_allowed(const char *type);

/* Always false: the idle clock and its weather and calendar lines are text. */
bool face_idle_clock_enabled(void);
