#include "mww_decide.h"

#include <string.h>

int8_t mww_quantize(uint16_t value)
{
    /* ESPHome micro_wake_word generate_features_: the frontend gives about
     * 0..670; training divides by 25.6 (0..26) and the int8 input spans
     * 0..26 over -128..127, so input = value * 256 / (25.6 * 26) - 128.
     * value_div 666 is 25.6 * 26 rounded; adding half of it rounds. */
    const int32_t value_scale = 256;
    const int32_t value_div = 666;
    int32_t v = ((int32_t)value * value_scale + value_div / 2) / value_div;
    v -= 128;
    if (v < -128) {
        v = -128;
    }
    if (v > 127) {
        v = 127;
    }
    return (int8_t)v;
}

void mww_quantize_slice(const uint16_t *values, size_t n, int8_t *out)
{
    for (size_t i = 0; i < n; i++) {
        out[i] = mww_quantize(values[i]);
    }
}

uint8_t mww_cutoff_u8(int cutoff_milli)
{
    if (cutoff_milli < 0) {
        cutoff_milli = 0;
    }
    if (cutoff_milli > 1000) {
        cutoff_milli = 1000;
    }
    /* int(cutoff * 255), truncated as ESPHome's codegen does. */
    return (uint8_t)(cutoff_milli * 255 / 1000);
}

int mww_prob_milli(unsigned prob_u8)
{
    if (prob_u8 > 255u) {
        prob_u8 = 255u;
    }
    return (int)((prob_u8 * 1000u + 127u) / 255u);
}

bool mww_stride_init(mww_stride_t *s, int stride)
{
    if (stride < 1 || stride > MWW_STRIDE_MAX) {
        s->stride = 0;
        s->step = 0;
        return false;
    }
    s->stride = stride;
    s->step = 0;
    return true;
}

void mww_stride_reset(mww_stride_t *s)
{
    s->step = 0;
}

bool mww_stride_push(mww_stride_t *s, int8_t *input, const int8_t slice[MWW_FEATURE_SIZE])
{
    if (s->stride <= 0) {
        return false;
    }
    if (s->step >= s->stride) {
        s->step = 0;
    }
    memcpy(input + (size_t)s->step * MWW_FEATURE_SIZE, slice, MWW_FEATURE_SIZE);
    s->step++;
    if (s->step < s->stride) {
        return false;
    }
    s->step = 0;
    return true;
}

void mww_decider_init(mww_decider_t *d, int cutoff_milli, int window, int cooldown_ms)
{
    memset(d, 0, sizeof(*d));
    if (window < 1) {
        window = 1;
    }
    if (window > MWW_WINDOW_MAX) {
        window = MWW_WINDOW_MAX;
    }
    if (cooldown_ms < 0) {
        cooldown_ms = 0;
    }
    int cooldown = (cooldown_ms + MWW_STEP_MS - 1) / MWW_STEP_MS;
    if (cooldown < MWW_WARMUP_SLICES) {
        cooldown = MWW_WARMUP_SLICES;
    }
    d->window = window;
    d->cutoff = mww_cutoff_u8(cutoff_milli);
    d->cooldown = cooldown;
    mww_decider_reset(d);
}

void mww_decider_reset(mww_decider_t *d)
{
    memset(d->probs, 0, sizeof(d->probs));
    d->last = 0;
    d->ignore = -MWW_WARMUP_SLICES;
    d->fresh = false;
}

void mww_decider_slice(mww_decider_t *d, bool invoked, uint8_t prob)
{
    if (invoked) {
        d->last++;
        if (d->last >= d->window) {
            d->last = 0;
        }
        d->probs[d->last] = prob;
        d->fresh = true;
    }
    if (d->probs[d->last] < d->cutoff && d->ignore < 0) {
        d->ignore++;
    }
}

bool mww_decider_check(mww_decider_t *d, mww_event_t *ev)
{
    mww_event_t e;
    memset(&e, 0, sizeof(e));
    e.cutoff = d->cutoff;
    e.latest = d->probs[d->last];
    for (int i = 0; i < d->window; i++) {
        e.sum += d->probs[i];
        if (d->probs[i] > e.max) {
            e.max = d->probs[i];
        }
    }
    e.avg = (uint8_t)(e.sum / (uint32_t)d->window);
    if (d->fresh && d->ignore >= 0) {
        d->fresh = false;
        e.detected = e.sum > (uint32_t)d->cutoff * (uint32_t)d->window;
    }
    if (e.detected) {
        mww_decider_hold(d);
    }
    if (ev != NULL) {
        *ev = e;
    }
    return e.detected;
}

void mww_decider_hold(mww_decider_t *d)
{
    memset(d->probs, 0, sizeof(d->probs));
    d->ignore = -d->cooldown;
    d->fresh = false;
}

int mww_deciders_check(mww_decider_t *const *d, size_t n, mww_event_t *ev)
{
    int won = -1;
    for (size_t i = 0; i < n; i++) {
        if (mww_decider_check(d[i], &ev[i]) && won < 0) {
            won = (int)i;
        }
    }
    if (won >= 0) {
        for (size_t i = 0; i < n; i++) {
            mww_decider_hold(d[i]);
        }
    }
    return won;
}

void mww_diag_init(mww_diag_t *g)
{
    memset(g, 0, sizeof(*g));
}

bool mww_diag_note(mww_diag_t *g, uint32_t now_ms, uint8_t prob, uint8_t avg, uint8_t floor, uint32_t interval_ms)
{
    if (g->spent) {
        g->spent = false;
        g->peak = 0;
        g->peak_avg = 0;
    }
    if (prob > g->peak) {
        g->peak = prob;
    }
    if (avg > g->peak_avg) {
        g->peak_avg = avg;
    }
    if (g->peak < floor) {
        return false;
    }
    if (g->logged && (uint32_t)(now_ms - g->last_ms) < interval_ms) {
        return false;
    }
    g->logged = true;
    g->last_ms = now_ms;
    g->spent = true;
    return true;
}

mww_gate_t mww_gate(bool muted, bool session_busy, bool followup)
{
    if (muted) {
        return MWW_GATE_PAUSE;
    }
    if (!session_busy) {
        return MWW_GATE_WAKE;
    }
    return followup ? MWW_GATE_LISTEN : MWW_GATE_PAUSE;
}

bool mww_gate_resets(mww_gate_t prev, mww_gate_t now)
{
    return prev == MWW_GATE_PAUSE && now != MWW_GATE_PAUSE;
}
