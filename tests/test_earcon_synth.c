/* Earcons. gcc -Wall -Werror -I main tests/test_earcon_synth.c main/earcon_synth.c -lm */
#include "earcon_synth.h"

#include <stdio.h>
#include <stdlib.h>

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

static int peak_of(const int16_t *pcm, int n)
{
    int peak = 0;
    for (int i = 0; i < n; i++) {
        int v = abs(pcm[i]);
        peak = v > peak ? v : peak;
    }
    return peak;
}

/* Rough pitch from zero crossings in [from, to). */
static int crossings(const int16_t *pcm, int from, int to)
{
    int c = 0;
    for (int i = from + 1; i < to; i++) {
        if ((pcm[i - 1] < 0) != (pcm[i] < 0)) {
            c++;
        }
    }
    return c;
}

int main(void)
{
    static int16_t pcm[EARCON_MAX_SAMPLES + 64];
    int n = earcon_synth(EARCON_TICK, 100, pcm, EARCON_MAX_SAMPLES);
    expect("tick is short (under 20 ms)", n > 0 && n <= EARCON_RATE / 50);
    expect("tick is soft", peak_of(pcm, n) <= earcon_peak(100) / 2);
    expect("tick ends quietly (no click at the end)", abs(pcm[n - 1]) < 200);
    expect("tick starts from silence", abs(pcm[0]) < 200);

    n = earcon_synth(EARCON_RISE, 100, pcm, EARCON_MAX_SAMPLES);
    expect("rise is under 200 ms", n > 0 && n <= EARCON_RATE / 5);
    int first = crossings(pcm, 0, EARCON_RATE * 60 / 1000);
    int second = crossings(pcm, EARCON_RATE * 80 / 1000, EARCON_RATE * 140 / 1000);
    expect("rise goes up in pitch", second > first);

    n = earcon_synth(EARCON_FALL, 100, pcm, EARCON_MAX_SAMPLES);
    expect("fall is under 200 ms", n > 0 && n <= EARCON_RATE / 5);
    first = crossings(pcm, 0, EARCON_RATE * 60 / 1000);
    second = crossings(pcm, EARCON_RATE * 80 / 1000, EARCON_RATE * 140 / 1000);
    expect("fall goes down in pitch", second < first);

    n = earcon_synth(EARCON_NOTIFY, 100, pcm, EARCON_MAX_SAMPLES);
    expect("notify chime is short (under 300 ms)", n > 0 && n <= EARCON_RATE * 3 / 10);
    expect("notify chime is gentle (softer than DND)", peak_of(pcm, n) <= earcon_peak(100) * 3 / 5 + 1);
    first = crossings(pcm, 0, EARCON_RATE * 50 / 1000);
    second = crossings(pcm, EARCON_RATE * 125 / 1000, EARCON_RATE * 175 / 1000);
    expect("notify chime rises", second > first);
    expect("notify chime ends quietly", abs(pcm[n - 1]) < 200);

    expect("peak is about -12 dBFS at full earcon volume", earcon_peak(100) > 6000 && earcon_peak(100) < 10000);
    expect("earcon volume 0 is silent", earcon_peak(0) == 0);
    n = earcon_synth(EARCON_RISE, 0, pcm, EARCON_MAX_SAMPLES);
    expect("silent earcon writes zeros", peak_of(pcm, n) == 0);
    expect("level scales the peak", earcon_peak(50) * 2 == earcon_peak(100));
    n = earcon_synth(EARCON_RISE, 100, pcm, 100);
    expect("never writes past the buffer", n == 100);
    expect("named sounds are not synthesized", earcon_synth(EARCON_TIMER, 100, pcm, EARCON_MAX_SAMPLES) == 0);
    expect("none is nothing", earcon_synth(EARCON_NONE, 100, pcm, EARCON_MAX_SAMPLES) == 0);
    expect("NULL buffer is safe", earcon_synth(EARCON_TICK, 100, NULL, 10) == 0);

    expect("no earcon while listening", !earcon_allowed(1, false));
    expect("no earcon while a capture is open", !earcon_allowed(0, true));
    expect("earcons allowed idle", earcon_allowed(0, false));
    expect("earcons allowed speaking", earcon_allowed(3, false));

    earcon_rate_t r;
    earcon_rate_init(&r);
    expect("first earcon passes", earcon_rate_take(&r, 0, 90));
    expect("second inside the gap is dropped", !earcon_rate_take(&r, 50, 90));
    expect("after the gap it passes", earcon_rate_take(&r, 95, 90));
    expect("a dropped one does not reset the gap", !earcon_rate_take(&r, 150, 90) && earcon_rate_take(&r, 185, 90));
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("earcon synth ok\n");
    return 0;
}
