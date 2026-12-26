#pragma once

#include <stdbool.h>
#include <stdint.h>

void commands_start(void);

/* Returns true when this audio should stay on the device. */
bool commands_feed(const int16_t *samples, int count);
void commands_note_aec_speech(bool aec_speech);
bool commands_ready(void);
