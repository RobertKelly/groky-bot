#include "play_ring.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

static void write_tone(play_ring_t *ring, size_t n, int16_t tone)
{
    int16_t *buf = malloc(n * sizeof(int16_t));
    size_t i;
    expect("tone buffer", buf != NULL);
    if (buf == NULL) {
        return;
    }
    for (i = 0; i < n; i++) {
        buf[i] = tone;
    }
    expect("tone accepted", play_ring_write(ring, buf, n) == n);
    free(buf);
}

static int fade_down_ok(const int16_t *frame, size_t chunk, int16_t from)
{
    size_t i;
    if (frame[0] != from || frame[PLAY_FADE_SAMPLES - 1] != 0) {
        return 0;
    }
    for (i = 1; i < PLAY_FADE_SAMPLES; i++) {
        if (frame[i] > frame[i - 1]) {
            return 0;
        }
    }
    for (i = PLAY_FADE_SAMPLES; i < chunk; i++) {
        if (frame[i] != 0) {
            return 0;
        }
    }
    return 1;
}

static int fade_up_ok(const int16_t *frame, int16_t tone)
{
    size_t i;
    if (frame[0] != 0 || frame[PLAY_FADE_SAMPLES - 1] != tone) {
        return 0;
    }
    for (i = 1; i < PLAY_FADE_SAMPLES; i++) {
        if (frame[i] < frame[i - 1]) {
            return 0;
        }
    }
    return 1;
}

static size_t drain_until_dry(play_ring_t *ring, int16_t *frame, size_t chunk, int *partial)
{
    size_t pulls = 0;
    while (pulls < 10000 && (ring->live || ring->count >= chunk)) {
        size_t got = play_ring_fill(ring, frame, chunk, 1);
        pulls++;
        if (got != 0 && got != chunk) {
            (*partial)++;
        }
    }
    return pulls;
}

int main(void)
{
    const size_t chunk = 160;
    int16_t *storage = calloc(PLAY_RING_SAMPLES, sizeof(int16_t));
    int16_t *frame = calloc(chunk, sizeof(int16_t));
    play_ring_t ring;
    int partial = 0;
    size_t got;
    size_t i;
    expect("storage", storage != NULL && frame != NULL);
    if (storage == NULL || frame == NULL) {
        return 1;
    }
    expect("ring holds 3 seconds", PLAY_RING_SAMPLES >= PLAY_RATE_HZ * 3);
    expect("start is about 400 ms", PLAY_START_SAMPLES == PLAY_RATE_HZ * 400 / 1000);
    expect("rebuffer is about 200 ms", PLAY_REBUFFER_SAMPLES == PLAY_RATE_HZ * 200 / 1000);
    play_ring_init(&ring, storage, PLAY_RING_SAMPLES);
    write_tone(&ring, 8000, 16000);
    got = play_ring_fill(&ring, frame, chunk, 1);
    expect("playback waits for 400 ms", got == chunk && ring.underruns == 0);
    drain_until_dry(&ring, frame, chunk, &partial);
    expect("first gap is one underrun", ring.underruns == 1);
    expect("dry frame is a fade to silence", fade_down_ok(frame, chunk, 16000));
    expect("dry frame did not consume a partial", ring.count < chunk);
    for (i = 0; i < 70; i++) {
        got = play_ring_fill(&ring, frame, chunk, 1);
        if (got != 0) {
            partial++;
        }
    }
    expect("700 ms gap does not add underruns", ring.underruns == 1);
    write_tone(&ring, PLAY_REBUFFER_SAMPLES + chunk, 8000);
    got = play_ring_fill(&ring, frame, chunk, 1);
    expect("resume after 200 ms is a full frame", got == chunk);
    expect("resume fades in", fade_up_ok(frame, 8000));
    drain_until_dry(&ring, frame, chunk, &partial);
    expect("second gap is the second underrun", ring.underruns == 2);
    for (i = 0; i < 120; i++) {
        got = play_ring_fill(&ring, frame, chunk, 1);
        if (got != 0) {
            partial++;
        }
    }
    expect("1200 ms gap stays silent", ring.underruns == 2);
    expect("no partial frames before release", partial == 0);

    /* Bursts of a counter. While the ring stays live, the only legal
     * discontinuity is a logged fade. */
    play_ring_reset(&ring);
    {
        int16_t burst[160];
        int32_t next = 0;
        int fades = 0;
        int jumps = 0;
        int32_t prev = 0;
        int have_prev = 0;
        size_t b;
        for (b = 0; b < 40; b++) {
            size_t n;
            for (n = 0; n < 160; n++) {
                burst[n] = (int16_t)(next & 0x7fff);
                next++;
            }
            play_ring_write(&ring, burst, 160);
            if ((b % 3) == 2) {
                size_t got_b = play_ring_fill(&ring, frame, chunk, 1);
                size_t s;
                if (got_b == 0 && ring.underruns > 0) {
                    fades++;
                    have_prev = 0;
                    continue;
                }
                for (s = 0; s < got_b; s++) {
                    if (!have_prev) {
                        prev = frame[s];
                        have_prev = 1;
                        continue;
                    }
                    int32_t step = (int32_t)frame[s] - prev;
                    if (step != 1 && !(prev == 0x7fff && frame[s] == 0)) {
                        jumps++;
                    }
                    prev = frame[s];
                }
            }
        }
        while (ring.live && ring.count >= chunk) {
            size_t got_b = play_ring_fill(&ring, frame, chunk, 1);
            size_t s;
            for (s = 0; s < got_b; s++) {
                if (!have_prev) {
                    prev = frame[s];
                    have_prev = 1;
                    continue;
                }
                int32_t step = (int32_t)frame[s] - prev;
                if (step != 1 && !(prev == 0x7fff && frame[s] == 0)) {
                    jumps++;
                }
                prev = frame[s];
            }
        }
        expect("bursty playback has no jumps outside a fade", jumps == 0);
        expect("bursty playback did not fade", fades == 0 && ring.underruns == 0);
    }
    /* wake-duplex-barge: busy is not audible. From response.created (gate
     * up) to the first delta the speaker plays silence and the mic is not
     * dropped; once audio has arrived, or while it rebuffers, it is. */
    {
        play_ring_t a;
        play_ring_init(&a, storage, PLAY_RING_SAMPLES);
        expect("ungated ring is never reply audio", !play_ring_audible(&a, 0));
        expect("gate up, nothing arrived: not audible", !play_ring_audible(&a, 1));
        write_tone(&a, 160, 1000);
        expect("arrived audio is audible before it starts", play_ring_audible(&a, 1));
        write_tone(&a, PLAY_START_SAMPLES, 1000);
        play_ring_fill(&a, frame, 160, 1);
        expect("live playback is audible", a.live && play_ring_audible(&a, 1));
        while (a.count > 0) {
            play_ring_fill(&a, frame, 160, 1);
        }
        play_ring_fill(&a, frame, 160, 1);
        expect("dry ring rebuffering mid-reply is still audible", a.rebuffer && play_ring_audible(&a, 1));
        play_ring_reset(&a);
        expect("flushed ring is not audible", !play_ring_audible(&a, 1));
        expect("null ring is not audible", !play_ring_audible(NULL, 1));
    }
    free(storage);
    free(frame);
    if (g_failed) {
        fprintf(stderr, "%d play ring checks failed\n", g_failed);
        return 1;
    }
    printf("play ring checks passed\n");
    return 0;
}
