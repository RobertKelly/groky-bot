#include "earcon_synth.h"

#include <math.h>
#include <stddef.h>

#define TWO_PI 6.28318530717958647692

int earcon_peak(int level)
{
    if (level <= 0) {
        return 0;
    }
    if (level > 100) {
        level = 100;
    }
    /* 8200 is about -12 dBFS. */
    return 8200 * level / 100;
}

/* One tone with a short attack and an exponential-ish release. */
static int tone(int16_t *out, int max, int at, int samples, double hz, int peak)
{
    int attack = EARCON_RATE / 500; /* 2 ms */
    for (int i = 0; i < samples && at + i < max; i++) {
        double env;
        if (i < attack) {
            env = (double)i / attack;
        } else {
            double t = (double)(i - attack) / (double)(samples - attack);
            env = (1.0 - t) * (1.0 - t);
        }
        double v = sin(TWO_PI * hz * (double)i / EARCON_RATE) * env * peak;
        out[at + i] = (int16_t)lround(v);
    }
    int wrote = samples;
    if (at + wrote > max) {
        wrote = max - at;
    }
    return wrote < 0 ? 0 : wrote;
}

int earcon_synth(earcon_kind_t kind, int level, int16_t *out, int max_samples)
{
    int peak = earcon_peak(level);
    int n = 0;
    if (out == NULL || max_samples <= 0) {
        return 0;
    }
    if (max_samples > EARCON_MAX_SAMPLES) {
        max_samples = EARCON_MAX_SAMPLES;
    }
    switch (kind) {
    case EARCON_TICK:
        n = tone(out, max_samples, 0, EARCON_RATE * 12 / 1000, 2200.0, peak / 3);
        break;
    case EARCON_RISE:
        n = tone(out, max_samples, 0, EARCON_RATE * 70 / 1000, 660.0, peak);
        n += tone(out, max_samples, n, EARCON_RATE * 90 / 1000, 990.0, peak);
        break;
    case EARCON_FALL:
        n = tone(out, max_samples, 0, EARCON_RATE * 70 / 1000, 880.0, peak);
        n += tone(out, max_samples, n, EARCON_RATE * 110 / 1000, 587.0, peak * 4 / 5);
        break;
    case EARCON_CONFIRM:
        n = tone(out, max_samples, 0, EARCON_RATE * 60 / 1000, 784.0, peak * 3 / 4);
        break;
    case EARCON_NOTIFY:
        /* Gentle rising arpeggio, softer than DND: G5, B5, D6. */
        n = tone(out, max_samples, 0, EARCON_RATE * 60 / 1000, 784.0, peak * 3 / 5);
        n += tone(out, max_samples, n, EARCON_RATE * 60 / 1000, 988.0, peak * 3 / 5);
        n += tone(out, max_samples, n, EARCON_RATE * 110 / 1000, 1175.0, peak / 2);
        break;
    default:
        return 0;
    }
    return n;
}

bool earcon_allowed(int phase, bool capture_open)
{
    return phase != 1 && !capture_open;
}

void earcon_rate_init(earcon_rate_t *r)
{
    r->last_ms = -1000000000LL;
}

bool earcon_rate_take(earcon_rate_t *r, int64_t now_ms, int gap_ms)
{
    if (now_ms - r->last_ms < gap_ms) {
        return false;
    }
    r->last_ms = now_ms;
    return true;
}
