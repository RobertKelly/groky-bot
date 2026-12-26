#pragma once

/* Time zone setting on Groky (docs/TIMEZONE.md): NVS, TZ and get_time.
 * The rules are in tz_setting.c (host tested). */

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#include "esp_err.h"
#include "tz_setting.h"

/* Boot, right after NVS and before the face and audio tasks: read the
 * saved zone and apply it (setenv TZ + tzset). No saved zone: TZ stays
 * unset, so localtime_r is UTC. */
void tz_setting_init(void);

/* Set ("America/Chicago", "US/Central", a POSIX TZ string) or clear ("",
 * "unset", "none"). Invalid input returns ESP_ERR_INVALID_ARG and changes
 * nothing. The NVS write runs on an internal stack; on a write error the
 * old zone stays in force. On success TZ is applied at once. *result
 * (optional) gets the resolve kind. Any task. */
esp_err_t tz_setting_change(const char *input, tz_resolve_t *result);

/* A copy of the current setting. */
void tz_setting_get(tz_state_t *out);

/* get_time's answer: local time with the zone, or UTC said plainly when no
 * zone is set. False when the clock is not set yet. */
bool tz_setting_time_answer(time_t utc, char *out, size_t cap);

/* GET /v1/timezone and the console: tz_status_json for now. */
int tz_setting_status_json(char *out, size_t cap);
