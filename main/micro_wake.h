#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MICRO_WAKE_MAX_MODELS 3
#define MICRO_WAKE_WORD_MAX 48

typedef struct {
    const char *name;
    int prob_milli;
    int peak_milli;
    int avg_milli;
    int cutoff_milli;
    int window;
} micro_wake_hit_t;

bool micro_wake_start(void);
bool micro_wake_ready(void);
int micro_wake_model_count(void);
const char *micro_wake_model_name(int index);
bool micro_wake_model_score(int index, micro_wake_hit_t *hit);

bool micro_wake_feed(const int16_t *pcm, size_t n, micro_wake_hit_t *hit);

void micro_wake_reset(const char *why);

#ifdef __cplusplus
}
#endif
