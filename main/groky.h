#pragma once

#include <stdint.h>

#define GROKY_SAMPLE_RATE_HZ 16000
#define GROKY_SPEAK_HEADER "X-Groky-Token"

/* Rate asked for by the local session.update fallback. Playback follows
 * the session's output format and resamples it to GROKY_SAMPLE_RATE_HZ. */
#define GROKY_VOICE_PCM_RATE 16000

typedef enum {
    GROKY_STATE_IDLE = 0,
    GROKY_STATE_LISTENING,
    GROKY_STATE_THINKING,
    GROKY_STATE_SPEAKING,
    GROKY_STATE_ERROR,
} groky_state_t;

const char *groky_state_name(groky_state_t state);

void groky_log_heap(const char *when);
void groky_log_stacks(void);
void groky_mem_report(const char *when);
