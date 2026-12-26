#pragma once

#include <stdbool.h>

#include "groky.h"

void state_machine_start(void);
groky_state_t state_machine_state(void);
/* The 5 s follow-up listen window after a reply is open. The face shows
 * a soft rim breath for it (no text, no countdown). */
bool state_machine_followup(void);
