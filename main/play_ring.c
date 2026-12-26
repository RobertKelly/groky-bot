#include "play_ring.h"

#include <string.h>

void play_ring_init(play_ring_t *ring, int16_t *data, size_t cap)
{
    memset(ring, 0, sizeof(*ring));
    ring->data = data;
    ring->cap = cap;
    ring->start_samples = (size_t)PLAY_START_SAMPLES;
}

void play_ring_reset(play_ring_t *ring)
{
    int16_t *data = ring->data;
    size_t cap = ring->cap;
    memset(ring, 0, sizeof(*ring));
    ring->data = data;
    ring->cap = cap;
    ring->start_samples = (size_t)PLAY_START_SAMPLES;
}

size_t play_ring_write(play_ring_t *ring, const int16_t *src, size_t n)
{
    size_t space;
    size_t i;
    size_t at;
    if (ring->data == NULL || ring->cap == 0 || n == 0) {
        return 0;
    }
    space = ring->cap - ring->count;
    if (n > space) {
        n = space;
    }
    at = (ring->read_at + ring->count) % ring->cap;
    for (i = 0; i < n; i++) {
        ring->data[at] = src[i];
        at++;
        if (at == ring->cap) {
            at = 0;
        }
    }
    ring->count += n;
    return n;
}

static void take(play_ring_t *ring, int16_t *dst, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        dst[i] = ring->data[ring->read_at];
        ring->read_at++;
        if (ring->read_at == ring->cap) {
            ring->read_at = 0;
        }
    }
    ring->count -= n;
    if (n > 0) {
        ring->last = dst[n - 1];
        ring->have_last = 1;
    }
}

static void fade_down(int16_t *dst, size_t n, int16_t from)
{
    size_t fade = n < PLAY_FADE_SAMPLES ? n : PLAY_FADE_SAMPLES;
    size_t i;
    int32_t span = fade > 1 ? (int32_t)fade - 1 : 1;
    for (i = 0; i < fade; i++) {
        dst[i] = (int16_t)(((int32_t)from * (span - (int32_t)i)) / span);
    }
    if (fade < n) {
        memset(dst + fade, 0, (n - fade) * sizeof(int16_t));
    }
}

static void fade_up(int16_t *dst, size_t n)
{
    size_t fade = n < PLAY_FADE_SAMPLES ? n : PLAY_FADE_SAMPLES;
    size_t i;
    int32_t span = fade > 1 ? (int32_t)fade - 1 : 1;
    for (i = 0; i < fade; i++) {
        dst[i] = (int16_t)(((int32_t)dst[i] * (int32_t)i) / span);
    }
}

size_t play_ring_fill(play_ring_t *ring, int16_t *dst, size_t chunk, int gated)
{
    size_t need;
    size_t n;
    if (dst == NULL || chunk == 0) {
        return 0;
    }
    memset(dst, 0, chunk * sizeof(int16_t));
    if (!gated) {
        n = ring->count < chunk ? ring->count : chunk;
        take(ring, dst, n);
        return n;
    }
    if (!ring->live) {
        need = ring->rebuffer ? (size_t)PLAY_REBUFFER_SAMPLES
                              : (ring->start_samples > 0 ? ring->start_samples : (size_t)PLAY_START_SAMPLES);
        if (ring->count >= need || (ring->release && ring->count > 0)) {
            ring->live = 1;
        } else {
            return 0;
        }
    }
    if (!ring->release && ring->count < chunk) {
        ring->underruns++;
        ring->live = 0;
        ring->rebuffer = 1;
        if (!ring->have_low || ring->count < ring->low_samples) {
            ring->low_samples = (uint32_t)ring->count;
            ring->have_low = 1;
        }
        fade_down(dst, chunk, ring->have_last ? ring->last : 0);
        ring->last = 0;
        return 0;
    }
    if (ring->release && ring->count == 0) {
        ring->live = 0;
        return 0;
    }
    n = ring->count < chunk ? ring->count : chunk;
    if (ring->count > ring->high_samples) {
        ring->high_samples = (uint32_t)ring->count;
    }
    take(ring, dst, n);
    if (!ring->have_low || ring->count < ring->low_samples) {
        ring->low_samples = (uint32_t)ring->count;
        ring->have_low = 1;
    }
    if (ring->rebuffer) {
        fade_up(dst, n);
        ring->rebuffer = 0;
    }
    if (ring->release && ring->count == 0) {
        ring->live = 0;
    }
    return n;
}

int play_ring_audible(const play_ring_t *ring, int gated)
{
    if (ring == NULL || !gated) {
        return 0;
    }
    return ring->live || ring->rebuffer || ring->count > 0;
}
