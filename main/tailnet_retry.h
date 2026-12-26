#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "tailnet_login.h"

#define TAILNET_RETRY_MIN_MS 2000
#define TAILNET_RETRY_MAX_MS 30000
#define TAILNET_RETRY_MAX_ATTEMPTS 5
#define TAILNET_STAGE_LOG_MS 15000

typedef enum {
    TAILNET_LINK_CONNECTING = 0,
    TAILNET_LINK_CONNECTED,
    TAILNET_LINK_GAVE_UP,
} tailnet_link_t;

typedef struct {
    int attempts;
    int64_t next_ms;
    bool gave_up;
} tailnet_retry_t;

void tailnet_retry_init(tailnet_retry_t *r);
uint32_t tailnet_retry_delay_ms(int attempts);
bool tailnet_retry_due(const tailnet_retry_t *r, int64_t now_ms);
bool tailnet_retry_can_attempt(const tailnet_retry_t *r);
void tailnet_retry_note_attempt(tailnet_retry_t *r, int64_t now_ms);
void tailnet_retry_note_fail(tailnet_retry_t *r);
void tailnet_retry_note_up(tailnet_retry_t *r);
void tailnet_retry_reset(tailnet_retry_t *r);
bool tailnet_retry_should_start(tailnet_phase_t phase, bool wifi_up, bool start_busy, bool microlink_running,
                                bool gave_up);
bool tailnet_retry_stage_log_due(int64_t last_log_ms, int64_t now_ms);
tailnet_link_t tailnet_link_of(bool connected, bool gave_up);
const char *tailnet_link_name(tailnet_link_t link);
int tailnet_gave_up_reason(int attempts, char *out, size_t cap);
