#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Facts the settings Status page shows. Pure C, host tested. Writers are
 * the state task; the reader is the LVGL task. Each
 * value is a single word or a short copied string, read on demand. */

typedef enum {
    UX_TURN_NONE = 0,
    UX_TURN_REPLY,  /* the model spoke */
    UX_TURN_MISS,   /* didn't catch that */
    UX_TURN_ERROR,  /* voice socket or session error */
    UX_TURN_CANCEL, /* tap or voice stopped it */
} ux_turn_t;

void ux_status_note_turn(ux_turn_t result, int64_t now_ms);
ux_turn_t ux_status_last_turn(int64_t *at_ms);
const char *ux_status_turn_name(ux_turn_t result);
