#include "play_jitter.h"
#include "play_ring.h"

#include <stdio.h>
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

int main(void)
{
    play_jitter_cfg_t cfg;
    play_jitter_result_t result;
    play_jitter_result_t tight;
    play_jitter_result_t loose;
    char line[192];

    play_jitter_cfg_default(&cfg);
    expect("default stall is 480 ms", cfg.stall_ms == 480);
    expect("default prime matches the production start",
           cfg.prime_ms == (int)(PLAY_START_SAMPLES * 1000 / PLAY_RATE_HZ));
    expect("production start stays 400 ms", PLAY_START_SAMPLES == PLAY_RATE_HZ * 400 / 1000);

    expect("default jitter run succeeds", play_jitter_run(&cfg, &result) == 0);
    expect("480 ms stall after 400 ms prime underruns", result.underruns > 0);
    expect("underrun fades are counted", result.fades == result.underruns);
    expect("recoveries follow fades", result.recoveries > 0);
    expect("ring low is recorded", result.ring_low == 0 || result.min_depth <= result.ring_low);
    expect("max depth reaches at least the prime", result.max_depth >= PLAY_START_SAMPLES);
    expect("format reports underruns",
           play_jitter_format(line, sizeof(line), &result) > 0 && strstr(line, "underrun") != NULL &&
               strstr(line, "ring_low") != NULL);

    cfg.stall_ms = 480;
    cfg.burst_ms = 240;
    cfg.prime_ms = 160;
    cfg.cycles = 6;
    expect("short prime run succeeds", play_jitter_run(&cfg, &tight) == 0);
    cfg.prime_ms = 800;
    expect("long prime run succeeds", play_jitter_run(&cfg, &loose) == 0);
    expect("a longer prime does not raise underruns", loose.underruns <= tight.underruns);
    expect("a longer prime keeps a deeper minimum", loose.min_depth >= tight.min_depth);

    cfg.stall_ms = 80;
    cfg.burst_ms = 200;
    cfg.prime_ms = 400;
    cfg.cycles = 4;
    expect("short stall run succeeds", play_jitter_run(&cfg, &result) == 0);
    expect("80 ms stall after 400 ms prime stays continuous", result.underruns == 0 && result.fades == 0);

    expect("null result is refused", play_jitter_run(&cfg, NULL) < 0);
    expect("short format buffer is refused", play_jitter_format(line, 8, &result) < 0);

    if (g_failed) {
        fprintf(stderr, "%d play jitter checks failed\n", g_failed);
        return 1;
    }
    printf("play jitter checks passed\n");
    return 0;
}
