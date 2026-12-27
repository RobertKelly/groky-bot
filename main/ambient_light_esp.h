#pragma once

#include "ambient_light.h"

/* Look for a VEML7700 on the board's I2C bus and read it once a second.
 * Call after the display and audio have brought that bus up. With no
 * sensor fitted the task ends after the first look. */
void ambient_light_start(void);

/* A copy of the latest reading. Any task. */
void ambient_light_get(ambient_light_t *out);
