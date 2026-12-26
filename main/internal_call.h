#pragma once

#include "esp_err.h"

/* Run fn on a task whose stack is in internal RAM. Handlers on a PSRAM
 * stack cannot call NVS: that disables the flash cache. */
esp_err_t run_on_internal_stack(esp_err_t (*fn)(void *), void *arg);
