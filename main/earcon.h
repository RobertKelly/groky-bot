#pragma once

#include <stdbool.h>

#include "earcon_synth.h"

/* Earcons play on their own task, never on the LVGL task: a sound write
 * can wait up to seconds for room in the playback ring, and the face and
 * touch must not wait with it. Nothing plays while the mic is open
 * (listening), so no earcon lands in a capture. */

void earcon_start(void);
/* Never blocks. Returns false when the queue is full or not started. */
bool earcon_post(earcon_kind_t kind);
