#pragma once

#include <stdint.h>

typedef struct {
    int stall_ms;
    int burst_ms;
    int prime_ms;
    int cycles;
} play_jitter_cfg_t;

typedef struct {
    uint32_t underruns;
    uint32_t ring_low;
    uint32_t min_depth;
    uint32_t max_depth;
    uint32_t fades;
    uint32_t recoveries;
    uint32_t frames;
    int prime_ms;
    int stall_ms;
    int burst_ms;
} play_jitter_result_t;

void play_jitter_cfg_default(play_jitter_cfg_t *cfg);
int play_jitter_run(const play_jitter_cfg_t *cfg, play_jitter_result_t *out);
int play_jitter_format(char *out, unsigned cap, const play_jitter_result_t *result);
