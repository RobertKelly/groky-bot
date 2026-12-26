#include "aec_ref.h"

#include <string.h>

int aec_ref_delay_ms(int desc_num, int frame_num, int rate_hz, int margin_ms)
{
    if (desc_num <= 0 || frame_num <= 0 || rate_hz <= 0) {
        return 0;
    }
    int queue_ms = (int)((int64_t)desc_num * frame_num * 1000 / rate_hz);
    int ms = queue_ms - (margin_ms > 0 ? margin_ms : 0);
    if (ms < 0) {
        ms = 0;
    }
    if (ms > AEC_REF_MAX_MS) {
        ms = AEC_REF_MAX_MS;
    }
    return ms;
}

bool aec_ref_init(aec_ref_t *d, int16_t *buf, size_t cap, size_t delay)
{
    if (d == NULL) {
        return false;
    }
    d->pos = 0;
    if (buf == NULL || delay == 0 || delay > cap) {
        d->buf = NULL;
        d->delay = 0;
        return false;
    }
    memset(buf, 0, delay * sizeof(int16_t));
    d->buf = buf;
    d->delay = delay;
    return true;
}

void aec_ref_run(aec_ref_t *d, int16_t *pcm, size_t n)
{
    if (d == NULL || d->buf == NULL || d->delay == 0 || pcm == NULL) {
        return;
    }
    for (size_t i = 0; i < n; i++) {
        int16_t out = d->buf[d->pos];
        d->buf[d->pos] = pcm[i];
        pcm[i] = out;
        d->pos++;
        if (d->pos == d->delay) {
            d->pos = 0;
        }
    }
}

void aec_ref_clear(aec_ref_t *d)
{
    if (d == NULL || d->buf == NULL || d->delay == 0) {
        return;
    }
    memset(d->buf, 0, d->delay * sizeof(int16_t));
}

int aec_ref_hw_slot(int ref_slot, int rx_slots)
{
    if (ref_slot < 0 || rx_slots <= 0 || ref_slot >= rx_slots) {
        return -1;
    }
    return ref_slot;
}
