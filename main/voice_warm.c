#include "voice_warm.h"

#include <string.h>

void voice_warm_dns_init(voice_warm_dns_t *cache)
{
    if (cache == NULL) {
        return;
    }
    memset(cache, 0, sizeof(*cache));
}

bool voice_warm_dns_store(voice_warm_dns_t *cache, const char *host, uint32_t addr, int64_t now_ms, int64_t ttl_ms)
{
    size_t n;
    if (cache == NULL || host == NULL || host[0] == '\0' || addr == 0 || ttl_ms <= 0) {
        return false;
    }
    n = strlen(host);
    if (n >= sizeof(cache->host)) {
        return false;
    }
    memcpy(cache->host, host, n + 1);
    cache->addr = addr;
    cache->stored_ms = now_ms;
    cache->ttl_ms = ttl_ms;
    cache->have = true;
    return true;
}

bool voice_warm_dns_lookup(const voice_warm_dns_t *cache, const char *host, int64_t now_ms, uint32_t *addr)
{
    int64_t age;
    if (cache == NULL || host == NULL || !cache->have || cache->host[0] == '\0') {
        return false;
    }
    if (strcmp(cache->host, host) != 0) {
        return false;
    }
    age = now_ms - cache->stored_ms;
    if (age < 0 || age >= cache->ttl_ms) {
        return false;
    }
    if (addr != NULL) {
        *addr = cache->addr;
    }
    return true;
}

bool voice_warm_dns_needs_refresh(const voice_warm_dns_t *cache, const char *host, int64_t now_ms,
                                  int64_t refresh_before_ms)
{
    int64_t age;
    int64_t left;
    if (!voice_warm_dns_lookup(cache, host, now_ms, NULL)) {
        return true;
    }
    age = now_ms - cache->stored_ms;
    left = cache->ttl_ms - age;
    return left <= refresh_before_ms;
}

void voice_warm_dns_drop(voice_warm_dns_t *cache)
{
    voice_warm_dns_init(cache);
}

bool voice_warm_token_needs_fetch(int64_t left_ms)
{
    return left_ms <= 0;
}

bool voice_warm_token_needs_refresh(int64_t left_ms, int64_t refresh_ms)
{
    if (refresh_ms < 0) {
        refresh_ms = 0;
    }
    return left_ms <= refresh_ms;
}

int64_t voice_warm_idle_wait_ms(int64_t token_left_ms, int64_t dns_refresh_in_ms)
{
    int64_t wait = 60000;
    if (token_left_ms > VOICE_WARM_TOKEN_REFRESH_MS) {
        int64_t until_refresh = token_left_ms - VOICE_WARM_TOKEN_REFRESH_MS;
        if (until_refresh < wait) {
            wait = until_refresh;
        }
    } else {
        wait = 1000;
    }
    if (dns_refresh_in_ms >= 0 && dns_refresh_in_ms < wait) {
        wait = dns_refresh_in_ms;
    }
    if (wait < 200) {
        wait = 200;
    }
    return wait;
}

void voice_warm_session_reset(voice_warm_session_t *session)
{
    if (session == NULL) {
        return;
    }
    session->busy = false;
    session->turns = 0;
}

void voice_warm_session_lock(voice_warm_session_t *session)
{
    if (session == NULL) {
        return;
    }
    session->busy = true;
    session->turns++;
}

void voice_warm_session_unlock(voice_warm_session_t *session)
{
    if (session == NULL) {
        return;
    }
    session->busy = false;
}

bool voice_warm_session_busy(const voice_warm_session_t *session)
{
    return session != NULL && session->busy;
}

bool voice_warm_refresh_allowed(const voice_warm_session_t *session)
{
    return session != NULL && !session->busy;
}

void voice_warm_seq_reset(voice_warm_seq_t *seq)
{
    if (seq != NULL) {
        seq->phase = VOICE_WARM_PHASE_IDLE;
    }
}

bool voice_warm_seq_advance(voice_warm_seq_t *seq, voice_warm_phase_t next)
{
    if (seq == NULL) {
        return false;
    }
    if (next != (voice_warm_phase_t)(seq->phase + 1)) {
        return false;
    }
    if (next < VOICE_WARM_PHASE_TOKEN || next > VOICE_WARM_PHASE_READY) {
        return false;
    }
    seq->phase = next;
    return true;
}

bool voice_warm_seq_ready(const voice_warm_seq_t *seq)
{
    return seq != NULL && seq->phase == VOICE_WARM_PHASE_READY;
}

voice_warm_phase_t voice_warm_seq_phase(const voice_warm_seq_t *seq)
{
    return seq != NULL ? seq->phase : VOICE_WARM_PHASE_IDLE;
}
