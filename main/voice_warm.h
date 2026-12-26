#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VOICE_WARM_HOST "api.grok.com"
#define VOICE_WARM_DNS_TTL_MS 60000
#define VOICE_WARM_DNS_REFRESH_MS 15000
#define VOICE_WARM_TOKEN_REFRESH_MS 30000
#define VOICE_WARM_HOST_MAX 64

typedef struct {
    char host[VOICE_WARM_HOST_MAX];
    uint32_t addr;
    int64_t stored_ms;
    int64_t ttl_ms;
    bool have;
} voice_warm_dns_t;

typedef enum {
    VOICE_WARM_PHASE_IDLE = 0,
    VOICE_WARM_PHASE_TOKEN,
    VOICE_WARM_PHASE_DNS,
    VOICE_WARM_PHASE_TCP,
    VOICE_WARM_PHASE_TLS,
    VOICE_WARM_PHASE_WS,
    VOICE_WARM_PHASE_UPDATE,
    VOICE_WARM_PHASE_READY
} voice_warm_phase_t;

typedef struct {
    voice_warm_phase_t phase;
} voice_warm_seq_t;

void voice_warm_dns_init(voice_warm_dns_t *cache);
bool voice_warm_dns_store(voice_warm_dns_t *cache, const char *host, uint32_t addr, int64_t now_ms, int64_t ttl_ms);
bool voice_warm_dns_lookup(const voice_warm_dns_t *cache, const char *host, int64_t now_ms, uint32_t *addr);
bool voice_warm_dns_needs_refresh(const voice_warm_dns_t *cache, const char *host, int64_t now_ms,
                                  int64_t refresh_before_ms);
void voice_warm_dns_drop(voice_warm_dns_t *cache);

bool voice_warm_token_needs_fetch(int64_t left_ms);
bool voice_warm_token_needs_refresh(int64_t left_ms, int64_t refresh_ms);
int64_t voice_warm_idle_wait_ms(int64_t token_left_ms, int64_t dns_refresh_in_ms);

typedef struct {
    bool busy;
    int turns;
} voice_warm_session_t;

void voice_warm_session_reset(voice_warm_session_t *session);
void voice_warm_session_lock(voice_warm_session_t *session);
void voice_warm_session_unlock(voice_warm_session_t *session);
bool voice_warm_session_busy(const voice_warm_session_t *session);
bool voice_warm_refresh_allowed(const voice_warm_session_t *session);

void voice_warm_seq_reset(voice_warm_seq_t *seq);
bool voice_warm_seq_advance(voice_warm_seq_t *seq, voice_warm_phase_t next);
bool voice_warm_seq_ready(const voice_warm_seq_t *seq);
voice_warm_phase_t voice_warm_seq_phase(const voice_warm_seq_t *seq);
