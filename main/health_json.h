#pragma once

#include <stddef.h>

typedef struct {
    const char *trigger;
    int token_ms;
    int dns_ms;
    int tcp_ms;
    int tls_ms;
    int tls_resumed;
    int ws_ms;
    int update_ms;
    int ready_ms;
    int first_mic_ms;
    int first_play_ms;
    unsigned underruns;
    unsigned ring_low_ms;
    unsigned high_ms;
    unsigned i2s_timeouts;
    unsigned i2s_fails;
    int render_ms;
    int face_fps;
    int face_inv;
    const char *input_transport;
    const char *selected_bot;
    const char *last_session_error;
} health_voice_t;

#define HEALTH_JSON_MAX 7168

int health_json(char *out, size_t cap, int last_reset_reason, unsigned uptime_s, const char *last_rollback,
                const char *tailnet, int tailnet_attempts, const char *last_ota_error, const char *ota_stage,
                const health_voice_t *voice);
