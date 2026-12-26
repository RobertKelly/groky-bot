#include "ux_status.h"

#include <stdatomic.h>

static atomic_int s_turn;
/* Seconds since boot in 32-bit atomics: RV32 has no native 64-bit ones. */
static atomic_int s_turn_s;

void ux_status_note_turn(ux_turn_t result, int64_t now_ms)
{
    atomic_store(&s_turn_s, (int)(now_ms / 1000));
    atomic_store(&s_turn, (int)result);
}

ux_turn_t ux_status_last_turn(int64_t *at_ms)
{
    if (at_ms != NULL) {
        *at_ms = (int64_t)atomic_load(&s_turn_s) * 1000;
    }
    return (ux_turn_t)atomic_load(&s_turn);
}

const char *ux_status_turn_name(ux_turn_t result)
{
    switch (result) {
    case UX_TURN_REPLY:
        return "replied";
    case UX_TURN_MISS:
        return "didn't catch that";
    case UX_TURN_ERROR:
        return "voice error";
    case UX_TURN_CANCEL:
        return "stopped";
    default:
        return "no session yet";
    }
}
