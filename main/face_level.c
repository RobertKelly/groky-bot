#include "face_level.h"

#include <math.h>
#include <stdatomic.h>

static atomic_int s_mic;
static atomic_uint s_seq;

int face_level_from_mean(int mean_abs)
{
    float lo;
    float hi;
    float v;
    if (mean_abs <= FACE_LEVEL_FLOOR) {
        return 0;
    }
    if (mean_abs >= FACE_LEVEL_FULL) {
        return 1000;
    }
    lo = logf((float)FACE_LEVEL_FLOOR);
    hi = logf((float)FACE_LEVEL_FULL);
    v = (logf((float)mean_abs) - lo) / (hi - lo);
    return (int)(v * 1000.0f + 0.5f);
}

void face_level_mic_feed(const int16_t *pcm, size_t samples)
{
    uint32_t sum = 0;
    size_t n = 0;
    size_t i;
    if (pcm == NULL || samples == 0) {
        return;
    }
    for (i = 0; i < samples; i += 4) {
        int v = pcm[i];
        sum += (uint32_t)(v < 0 ? -v : v);
        n++;
    }
    atomic_store(&s_mic, face_level_from_mean((int)(sum / (uint32_t)n)));
    atomic_fetch_add(&s_seq, 1u);
}

int face_level_mic_permille(void)
{
    return atomic_load(&s_mic);
}

unsigned face_level_mic_seq(void)
{
    return atomic_load(&s_seq);
}
