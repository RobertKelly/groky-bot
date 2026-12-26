#include "still_working.h"

#include <stddef.h>

static const int64_t k_slot_ms[STILL_WORKING_MAX] = {STILL_WORKING_FIRST_MS, STILL_WORKING_SECOND_MS};
static const char *const k_line[STILL_WORKING_MAX] = {STILL_WORKING_FIRST_LINE, STILL_WORKING_SECOND_LINE};

void still_working_init(still_working_t *sw)
{
    if (sw == NULL) {
        return;
    }
    sw->armed = false;
    sw->ask_us = 0;
    sw->next = STILL_WORKING_MAX;
}

void still_working_arm(still_working_t *sw, int64_t now_us)
{
    if (sw == NULL) {
        return;
    }
    sw->armed = true;
    sw->ask_us = now_us;
    sw->next = 0;
}

void still_working_cancel(still_working_t *sw)
{
    if (sw == NULL) {
        return;
    }
    sw->armed = false;
    sw->next = STILL_WORKING_MAX;
}

const char *still_working_due(still_working_t *sw, int64_t now_us, const still_working_in_t *in)
{
    if (sw == NULL || in == NULL || !sw->armed) {
        return NULL;
    }
    if (!in->awaiting || in->answer_in) {
        still_working_cancel(sw);
        return NULL;
    }
    /* Slots whose moment passed without a clear moment are skipped. */
    while (sw->next < STILL_WORKING_MAX) {
        int64_t at = sw->ask_us + k_slot_ms[sw->next] * 1000;
        if (now_us < at) {
            return NULL;
        }
        if (now_us - at <= (int64_t)STILL_WORKING_GRACE_MS * 1000) {
            break;
        }
        sw->next++;
    }
    if (sw->next >= STILL_WORKING_MAX) {
        still_working_cancel(sw);
        return NULL;
    }
    if (!in->session_ready || in->person_talking || in->reply_busy || in->spoken_waiting ||
        in->outbound_waiting) {
        return NULL;
    }
    const char *line = k_line[sw->next];
    sw->next++;
    if (sw->next >= STILL_WORKING_MAX) {
        sw->armed = false;
    }
    return line;
}
