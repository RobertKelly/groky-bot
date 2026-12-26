#include "voice_warm.h"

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

static void test_token(void)
{
    expect("no token needs a fetch", voice_warm_token_needs_fetch(0));
    expect("expired token needs a fetch", voice_warm_token_needs_fetch(-1));
    expect("live token does not need a fetch", !voice_warm_token_needs_fetch(1));
    expect("refresh starts at the refresh window",
           voice_warm_token_needs_refresh(VOICE_WARM_TOKEN_REFRESH_MS, VOICE_WARM_TOKEN_REFRESH_MS));
    expect("refresh is due inside the window",
           voice_warm_token_needs_refresh(VOICE_WARM_TOKEN_REFRESH_MS - 1, VOICE_WARM_TOKEN_REFRESH_MS));
    expect("refresh is not due while the token is fresh",
           !voice_warm_token_needs_refresh(VOICE_WARM_TOKEN_REFRESH_MS + 1, VOICE_WARM_TOKEN_REFRESH_MS));
    expect("missing token is refreshed", voice_warm_token_needs_refresh(0, VOICE_WARM_TOKEN_REFRESH_MS));
    expect("idle wait stays positive", voice_warm_idle_wait_ms(0, 0) >= 200);
    expect("idle wait shortens near token refresh",
           voice_warm_idle_wait_ms(VOICE_WARM_TOKEN_REFRESH_MS + 500, 60000) <= 1000);
}

static void test_dns(void)
{
    voice_warm_dns_t cache;
    uint32_t addr = 0;
    voice_warm_dns_init(&cache);
    expect("empty cache misses", !voice_warm_dns_lookup(&cache, VOICE_WARM_HOST, 0, &addr));
    expect("empty cache needs refresh", voice_warm_dns_needs_refresh(&cache, VOICE_WARM_HOST, 0, 15000));
    expect("store rejects a zero address", !voice_warm_dns_store(&cache, VOICE_WARM_HOST, 0, 0, 60000));
    expect("store accepts the xAI host",
           voice_warm_dns_store(&cache, VOICE_WARM_HOST, 0x01020304u, 1000, VOICE_WARM_DNS_TTL_MS));
    expect("fresh lookup hits", voice_warm_dns_lookup(&cache, VOICE_WARM_HOST, 1000, &addr) && addr == 0x01020304u);
    expect("lookup still hits before ttl",
           voice_warm_dns_lookup(&cache, VOICE_WARM_HOST, 1000 + VOICE_WARM_DNS_TTL_MS - 1, &addr));
    expect("lookup misses at ttl", !voice_warm_dns_lookup(&cache, VOICE_WARM_HOST, 1000 + VOICE_WARM_DNS_TTL_MS, &addr));
    expect("other host misses", !voice_warm_dns_lookup(&cache, "example.com", 1000, &addr));
    expect("refresh is due near expiry",
           voice_warm_dns_needs_refresh(&cache, VOICE_WARM_HOST, 1000 + VOICE_WARM_DNS_TTL_MS - 1000,
                                        VOICE_WARM_DNS_REFRESH_MS));
    expect("refresh is not due when fresh",
           !voice_warm_dns_needs_refresh(&cache, VOICE_WARM_HOST, 2000, VOICE_WARM_DNS_REFRESH_MS));
    voice_warm_dns_drop(&cache);
    expect("drop clears the cache", !voice_warm_dns_lookup(&cache, VOICE_WARM_HOST, 2000, &addr));
    expect("clock going backwards misses",
           voice_warm_dns_store(&cache, VOICE_WARM_HOST, 7, 5000, 60000) &&
               !voice_warm_dns_lookup(&cache, VOICE_WARM_HOST, 4000, &addr));
}

static void test_seq(void)
{
    voice_warm_seq_t seq;
    voice_warm_seq_reset(&seq);
    expect("reset starts idle", voice_warm_seq_phase(&seq) == VOICE_WARM_PHASE_IDLE);
    expect("cannot skip to dns", !voice_warm_seq_advance(&seq, VOICE_WARM_PHASE_DNS));
    expect("token is first", voice_warm_seq_advance(&seq, VOICE_WARM_PHASE_TOKEN));
    expect("dns follows token", voice_warm_seq_advance(&seq, VOICE_WARM_PHASE_DNS));
    expect("tcp follows dns", voice_warm_seq_advance(&seq, VOICE_WARM_PHASE_TCP));
    expect("tls follows tcp", voice_warm_seq_advance(&seq, VOICE_WARM_PHASE_TLS));
    expect("ws follows tls", voice_warm_seq_advance(&seq, VOICE_WARM_PHASE_WS));
    expect("cannot jump to ready", !voice_warm_seq_advance(&seq, VOICE_WARM_PHASE_READY));
    expect("update follows ws", voice_warm_seq_advance(&seq, VOICE_WARM_PHASE_UPDATE));
    expect("ready follows update", voice_warm_seq_advance(&seq, VOICE_WARM_PHASE_READY));
    expect("sequence is ready", voice_warm_seq_ready(&seq));
    expect("ready does not advance further", !voice_warm_seq_advance(&seq, VOICE_WARM_PHASE_READY));
}

static void test_session(void)
{
    voice_warm_session_t session;
    voice_warm_session_reset(&session);
    expect("a fresh session allows ticket refresh", voice_warm_refresh_allowed(&session));
    voice_warm_session_lock(&session);
    expect("turn 1 marks the session busy", voice_warm_session_busy(&session) && session.turns == 1);
    expect("refresh is refused during turn 1", !voice_warm_refresh_allowed(&session));
    voice_warm_session_lock(&session);
    expect("a follow-up turn stays busy", voice_warm_session_busy(&session) && session.turns == 2);
    expect("refresh stays refused across the follow-up", !voice_warm_refresh_allowed(&session));
    voice_warm_session_unlock(&session);
    expect("refresh is allowed after the session ends", voice_warm_refresh_allowed(&session));
    expect("the session is no longer busy", !voice_warm_session_busy(&session));
}

int main(void)
{
    test_token();
    test_dns();
    test_seq();
    test_session();
    if (g_failed) {
        fprintf(stderr, "%d voice warm checks failed\n", g_failed);
        return 1;
    }
    puts("voice warm checks passed");
    return 0;
}
