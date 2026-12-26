#pragma once

#include "groky.h"

void ui_eyes_start(void);
void ui_eyes_set_state(groky_state_t state);
/* Display bring-up shares I2C with the codecs. Audio waits for this. */
void ui_eyes_wait_ready(uint32_t timeout_ms);
/* Fingers on the glass at the last touch read (GT911 touch_cnt). */
int ui_eyes_touch_points(void);
