#pragma once

#include <stddef.h>
#include <stdint.h>

#include "convo.h"

/* 16 kHz playback. Start after ~400 ms, and after a dry ring wait for
 * ~200 ms again. The buffer holds CONVO_PLAY_RING_MS (30 s, 960 KB, PSRAM
 * only): a 3 s ring filled a few seconds into a reply streamed faster than
 * real time, and the writer then waited on the websocket task (convo.h).
 * A 5 ms ramp covers the edges. */
#define PLAY_RATE_HZ 16000
#define PLAY_START_SAMPLES (PLAY_RATE_HZ * 400 / 1000)
#define PLAY_REBUFFER_SAMPLES (PLAY_RATE_HZ * 200 / 1000)
#define PLAY_RING_SAMPLES (PLAY_RATE_HZ * CONVO_PLAY_RING_MS / 1000)
#define PLAY_FADE_SAMPLES (PLAY_RATE_HZ * 5 / 1000)

typedef struct {
    int16_t *data;
    size_t cap;
    size_t read_at;
    size_t count;
    int live;
    int release;
    int rebuffer;
    uint32_t underruns;
    uint32_t high_samples;
    uint32_t low_samples;
    int have_low;
    int16_t last;
    int have_last;
    size_t start_samples;
} play_ring_t;

void play_ring_init(play_ring_t *ring, int16_t *data, size_t cap);
void play_ring_reset(play_ring_t *ring);
size_t play_ring_write(play_ring_t *ring, const int16_t *src, size_t n);
/* Fills dst with chunk samples. Returns how many came from the ring.
 * A gated response never returns a short count: a dry ring yields a full
 * frame of silence (with a fade on the first dry frame) and waits again. */
size_t play_ring_fill(play_ring_t *ring, int16_t *dst, size_t chunk, int gated);
/* wake-duplex-barge: a gated reply is audible once its audio has arrived
 * (queued, playing, or rebuffering after a dry spell). From response.created
 * to the first delta the gate is up but the speaker plays silence, and the
 * mic must not be dropped as if Groky were talking. */
int play_ring_audible(const play_ring_t *ring, int gated);
