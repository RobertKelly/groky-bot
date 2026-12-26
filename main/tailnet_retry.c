#include "tailnet_retry.h"

#include <stddef.h>
#include <stdio.h>

void tailnet_retry_init(tailnet_retry_t *r)
{
    if (r == NULL) {
        return;
    }
    r->attempts = 0;
    r->next_ms = 0;
    r->gave_up = false;
}

uint32_t tailnet_retry_delay_ms(int attempts)
{
    unsigned shift = 0;
    uint32_t ms = TAILNET_RETRY_MIN_MS;
    if (attempts > 1) {
        shift = (unsigned)(attempts - 1);
        if (shift > 4) {
            shift = 4;
        }
        ms = TAILNET_RETRY_MIN_MS << shift;
    }
    if (ms > TAILNET_RETRY_MAX_MS) {
        ms = TAILNET_RETRY_MAX_MS;
    }
    return ms;
}

bool tailnet_retry_due(const tailnet_retry_t *r, int64_t now_ms)
{
    return r != NULL && !r->gave_up && now_ms >= r->next_ms;
}

bool tailnet_retry_can_attempt(const tailnet_retry_t *r)
{
    return r != NULL && !r->gave_up && r->attempts < TAILNET_RETRY_MAX_ATTEMPTS;
}

void tailnet_retry_note_attempt(tailnet_retry_t *r, int64_t now_ms)
{
    if (r == NULL || r->gave_up) {
        return;
    }
    r->attempts++;
    r->next_ms = now_ms + (int64_t)tailnet_retry_delay_ms(r->attempts);
}

void tailnet_retry_note_fail(tailnet_retry_t *r)
{
    if (r == NULL) {
        return;
    }
    if (r->attempts >= TAILNET_RETRY_MAX_ATTEMPTS) {
        r->gave_up = true;
    }
}

void tailnet_retry_note_up(tailnet_retry_t *r)
{
    tailnet_retry_init(r);
}

void tailnet_retry_reset(tailnet_retry_t *r)
{
    tailnet_retry_init(r);
}

bool tailnet_retry_should_start(tailnet_phase_t phase, bool wifi_up, bool start_busy, bool microlink_running,
                                bool gave_up)
{
    if (!wifi_up || start_busy || microlink_running || gave_up) {
        return false;
    }
    return phase == TAILNET_OFF || phase == TAILNET_ERROR;
}

bool tailnet_retry_stage_log_due(int64_t last_log_ms, int64_t now_ms)
{
    if (last_log_ms <= 0) {
        return true;
    }
    return now_ms - last_log_ms >= TAILNET_STAGE_LOG_MS;
}

tailnet_link_t tailnet_link_of(bool connected, bool gave_up)
{
    if (connected) {
        return TAILNET_LINK_CONNECTED;
    }
    if (gave_up) {
        return TAILNET_LINK_GAVE_UP;
    }
    return TAILNET_LINK_CONNECTING;
}

const char *tailnet_link_name(tailnet_link_t link)
{
    switch (link) {
    case TAILNET_LINK_CONNECTED:
        return "connected";
    case TAILNET_LINK_GAVE_UP:
        return "gave_up";
    case TAILNET_LINK_CONNECTING:
    default:
        return "connecting";
    }
}

int tailnet_gave_up_reason(int attempts, char *out, size_t cap)
{
    int n;
    if (out == NULL || cap == 0) {
        return -1;
    }
    if (attempts < 1) {
        attempts = TAILNET_RETRY_MAX_ATTEMPTS;
    }
    n = snprintf(out, cap, "tailnet gave up after %d attempts", attempts);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}
