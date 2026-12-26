#include "ux_pace.h"

#include <stddef.h>

/* Smoothstep-style ease on 0..1000, integer only. */
static int ease_out(int t)
{
    /* 1 - (1 - t)^2 */
    int inv = 1000 - t;
    return 1000 - (inv * inv) / 1000;
}

static int ease_in_out(int t)
{
    /* 3t^2 - 2t^3 */
    long long x = t;
    return (int)((3 * x * x * 1000 - 2 * x * x * x) / 1000000);
}

int ux_pop_scale(int elapsed_ms, bool reduced_motion)
{
    const int rise = UX_POP_PEAK_SCALE - UX_SCALE_ONE;
    if (reduced_motion || elapsed_ms <= 0 || elapsed_ms >= UX_POP_MS) {
        return UX_SCALE_ONE;
    }
    if (elapsed_ms <= UX_POP_PEAK_MS) {
        int t = elapsed_ms * 1000 / UX_POP_PEAK_MS;
        return UX_SCALE_ONE + (rise * ease_out(t) + 500) / 1000;
    }
    int t = (elapsed_ms - UX_POP_PEAK_MS) * 1000 / (UX_POP_MS - UX_POP_PEAK_MS);
    return UX_SCALE_ONE + (rise * (1000 - ease_in_out(t)) + 500) / 1000;
}

bool ux_pop_done(int elapsed_ms, bool reduced_motion)
{
    return reduced_motion || elapsed_ms >= UX_POP_MS;
}

void ux_pace_init(ux_pace_t *p)
{
    p->ewma_us = 0;
    p->samples = 0;
    p->exact = 0;
    p->fallbacks = 0;
}

void ux_pace_note_decode(ux_pace_t *p, int decode_us)
{
    if (decode_us < 0) {
        return;
    }
    if (p->samples == 0) {
        p->ewma_us = decode_us;
    } else {
        /* 1/4 weight: one slow frame moves the lead, noise does not. */
        p->ewma_us += (decode_us - p->ewma_us) / 4;
    }
    if (p->samples < 1000000) {
        p->samples++;
    }
}

int ux_pace_lead(const ux_pace_t *p)
{
    if (p->samples == 0 || p->ewma_us <= UX_FRAME_US) {
        return 0;
    }
    int lead = (p->ewma_us + UX_FRAME_US - 1) / UX_FRAME_US;
    return lead > UX_PACE_MAX_LEAD ? UX_PACE_MAX_LEAD : lead;
}

int ux_pace_pick(const int *slot_seq, const int *slot_frame, int slots, int seq, int target)
{
    int ahead = -1;
    int behind = -1;
    if (slot_seq == NULL || slot_frame == NULL || seq < 0) {
        return -1;
    }
    for (int i = 0; i < slots; i++) {
        if (slot_seq[i] != seq || slot_frame[i] < 0) {
            continue;
        }
        int f = slot_frame[i];
        if (f == target) {
            return i;
        }
        if (f > target && f - target <= UX_PACE_MAX_AHEAD) {
            if (ahead < 0 || f < slot_frame[ahead]) {
                ahead = i;
            }
        } else if (f < target && target - f <= UX_PACE_MAX_BACK) {
            if (behind < 0 || f > slot_frame[behind]) {
                behind = i;
            }
        }
    }
    return ahead >= 0 ? ahead : behind;
}

void ux_mailbox_init(ux_mailbox_t *m, int initial)
{
    atomic_store(&m->value, initial);
    atomic_store(&m->seq, 0u);
    m->seen = 0;
}

void ux_mailbox_post(ux_mailbox_t *m, int value)
{
    atomic_store_explicit(&m->value, value, memory_order_relaxed);
    atomic_fetch_add_explicit(&m->seq, 1u, memory_order_release);
}

bool ux_mailbox_take(ux_mailbox_t *m, int *value)
{
    unsigned seq = atomic_load_explicit(&m->seq, memory_order_acquire);
    if (seq == m->seen) {
        return false;
    }
    m->seen = seq;
    if (value != NULL) {
        *value = atomic_load_explicit(&m->value, memory_order_relaxed);
    }
    return true;
}
