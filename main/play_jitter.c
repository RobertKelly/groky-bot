#include "play_jitter.h"

#include "play_ring.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void play_jitter_cfg_default(play_jitter_cfg_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    cfg->stall_ms = 480;
    cfg->burst_ms = 240;
    cfg->prime_ms = (int)(PLAY_START_SAMPLES * 1000 / PLAY_RATE_HZ);
    cfg->cycles = 8;
}

static int clamp_ms(int value, int lo, int hi, int fallback)
{
    if (value <= 0) {
        return fallback;
    }
    if (value < lo) {
        return lo;
    }
    if (value > hi) {
        return hi;
    }
    return value;
}

static void note_depth(play_ring_t *ring, play_jitter_result_t *out, int *have_min)
{
    uint32_t depth = (uint32_t)ring->count;
    if (depth > out->max_depth) {
        out->max_depth = depth;
    }
    if (!*have_min || depth < out->min_depth) {
        out->min_depth = depth;
        *have_min = 1;
    }
}

static void write_ms(play_ring_t *ring, int ms, int16_t tone)
{
    size_t n = (size_t)PLAY_RATE_HZ * (size_t)ms / 1000u;
    int16_t *buf;
    size_t i;
    if (n == 0) {
        return;
    }
    buf = malloc(n * sizeof(int16_t));
    if (buf == NULL) {
        return;
    }
    for (i = 0; i < n; i++) {
        buf[i] = tone;
    }
    (void)play_ring_write(ring, buf, n);
    free(buf);
}

static void play_ms(play_ring_t *ring, int16_t *frame, size_t chunk, int ms, play_jitter_result_t *out,
                    int *have_min, int *was_rebuffer)
{
    int ticks = ms / 10;
    int t;
    if (ticks < 1 && ms > 0) {
        ticks = 1;
    }
    for (t = 0; t < ticks; t++) {
        uint32_t before = ring->underruns;
        size_t got = play_ring_fill(ring, frame, chunk, 1);
        out->frames++;
        note_depth(ring, out, have_min);
        if (ring->underruns > before) {
            out->fades++;
        }
        if (*was_rebuffer && ring->live && !ring->rebuffer && got == chunk) {
            out->recoveries++;
        }
        *was_rebuffer = ring->rebuffer;
        (void)got;
    }
}

int play_jitter_run(const play_jitter_cfg_t *cfg, play_jitter_result_t *out)
{
    play_jitter_cfg_t local;
    play_ring_t ring;
    int16_t *storage;
    int16_t *frame;
    size_t cap;
    size_t chunk = 160;
    int have_min = 0;
    int was_rebuffer = 0;
    int cycle;
    if (out == NULL) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    play_jitter_cfg_default(&local);
    if (cfg != NULL) {
        local.stall_ms = clamp_ms(cfg->stall_ms, 10, 5000, local.stall_ms);
        local.burst_ms = clamp_ms(cfg->burst_ms, 10, 5000, local.burst_ms);
        local.prime_ms = clamp_ms(cfg->prime_ms, 10, 2000, local.prime_ms);
        local.cycles = clamp_ms(cfg->cycles, 1, 40, local.cycles);
    }
    out->stall_ms = local.stall_ms;
    out->burst_ms = local.burst_ms;
    out->prime_ms = local.prime_ms;
    cap = (size_t)PLAY_RATE_HZ * 2u;
    storage = calloc(cap, sizeof(int16_t));
    frame = calloc(chunk, sizeof(int16_t));
    if (storage == NULL || frame == NULL) {
        free(storage);
        free(frame);
        return -1;
    }
    play_ring_init(&ring, storage, cap);
    ring.start_samples = (size_t)PLAY_RATE_HZ * (size_t)local.prime_ms / 1000u;
    write_ms(&ring, local.prime_ms, 12000);
    note_depth(&ring, out, &have_min);
    play_ms(&ring, frame, chunk, 10, out, &have_min, &was_rebuffer);
    for (cycle = 0; cycle < local.cycles; cycle++) {
        play_ms(&ring, frame, chunk, local.stall_ms, out, &have_min, &was_rebuffer);
        write_ms(&ring, local.burst_ms, 8000);
        note_depth(&ring, out, &have_min);
        play_ms(&ring, frame, chunk, local.burst_ms, out, &have_min, &was_rebuffer);
    }
    out->underruns = ring.underruns;
    out->ring_low = ring.have_low ? ring.low_samples : 0;
    free(storage);
    free(frame);
    return 0;
}

int play_jitter_format(char *out, unsigned cap, const play_jitter_result_t *result)
{
    int n;
    uint32_t low_ms;
    uint32_t min_ms;
    uint32_t max_ms;
    if (out == NULL || cap == 0 || result == NULL) {
        return -1;
    }
    low_ms = result->ring_low * 1000u / PLAY_RATE_HZ;
    min_ms = result->min_depth * 1000u / PLAY_RATE_HZ;
    max_ms = result->max_depth * 1000u / PLAY_RATE_HZ;
    n = snprintf(out, cap,
                 "jitter stall %d burst %d prime %d underrun %u ring_low %u ms min %u ms max %u ms fades %u recoveries %u frames %u",
                 result->stall_ms, result->burst_ms, result->prime_ms, (unsigned)result->underruns,
                 (unsigned)low_ms, (unsigned)min_ms, (unsigned)max_ms, (unsigned)result->fades,
                 (unsigned)result->recoveries, (unsigned)result->frames);
    if (n < 0 || (unsigned)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}
