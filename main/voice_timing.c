#include "voice_timing.h"

#include <stdio.h>
#include <string.h>

static voice_timing_snap_t s_live;
static voice_timing_snap_t s_kept;
static int64_t s_origin_us;
static int s_have_live;
static int s_connect_token_ms;
static int s_connect_dns_ms;
static int s_connect_tcp_ms;
static int s_connect_tls_ms;
static int s_connect_tls_resumed;
static int s_connect_ws_ms;
static int s_connect_update_ms;
static int s_connect_ready_ms;

static int rel_ms(int64_t now_us)
{
    int64_t delta;
    if (s_origin_us == 0 || now_us < s_origin_us) {
        return 0;
    }
    delta = (now_us - s_origin_us) / 1000;
    if (delta > 600000) {
        return 600000;
    }
    return (int)delta;
}

static void copy_connect(voice_timing_snap_t *dst)
{
    dst->token_ms = s_connect_token_ms;
    dst->dns_ms = s_connect_dns_ms;
    dst->tcp_ms = s_connect_tcp_ms;
    dst->tls_ms = s_connect_tls_ms;
    dst->tls_resumed = s_connect_tls_resumed;
    dst->ws_ms = s_connect_ws_ms;
    dst->update_ms = s_connect_update_ms;
    dst->ready_ms = s_connect_ready_ms;
}

void voice_timing_begin(const char *trigger, int64_t now_us)
{
    if (s_have_live) {
        return;
    }
    memset(&s_live, 0, sizeof(s_live));
    if (trigger != NULL && trigger[0] != '\0') {
        snprintf(s_live.trigger, sizeof(s_live.trigger), "%s", trigger);
    } else {
        snprintf(s_live.trigger, sizeof(s_live.trigger), "%s", "wake");
    }
    copy_connect(&s_live);
    s_live.live = 1;
    s_origin_us = now_us > 0 ? now_us : 1;
    s_have_live = 1;
}

void voice_timing_note_connect(int token_ms, int dns_ms, int tcp_ms, int tls_ms, int tls_resumed,
                               int ws_ms, int update_ms, int ready_ms)
{
    if (token_ms >= 0) {
        s_connect_token_ms = token_ms;
    }
    if (dns_ms >= 0) {
        s_connect_dns_ms = dns_ms;
    }
    if (tcp_ms >= 0) {
        s_connect_tcp_ms = tcp_ms;
    }
    if (tls_ms >= 0) {
        s_connect_tls_ms = tls_ms;
    }
    if (tls_resumed >= 0) {
        s_connect_tls_resumed = tls_resumed;
    }
    if (ws_ms >= 0) {
        s_connect_ws_ms = ws_ms;
    }
    if (update_ms >= 0) {
        s_connect_update_ms = update_ms;
    }
    if (ready_ms >= 0) {
        s_connect_ready_ms = ready_ms;
    }
    if (s_have_live) {
        copy_connect(&s_live);
        s_kept = s_live;
    }
}

void voice_timing_note_first_mic(int64_t now_us)
{
    if (!s_have_live || s_live.first_mic_ms > 0) {
        return;
    }
    s_live.first_mic_ms = rel_ms(now_us);
    if (s_live.first_mic_ms == 0) {
        s_live.first_mic_ms = 1;
    }
    s_kept = s_live;
}

void voice_timing_note_first_play(int64_t now_us)
{
    if (!s_have_live || s_live.first_play_ms > 0) {
        return;
    }
    s_live.first_play_ms = rel_ms(now_us);
    if (s_live.first_play_ms == 0) {
        s_live.first_play_ms = 1;
    }
    s_kept = s_live;
}

void voice_timing_end(void)
{
    if (!s_have_live) {
        return;
    }
    s_live.live = 0;
    s_kept = s_live;
    s_have_live = 0;
    s_origin_us = 0;
}

void voice_timing_snapshot(voice_timing_snap_t *out)
{
    if (out == NULL) {
        return;
    }
    if (s_have_live) {
        *out = s_live;
        return;
    }
    *out = s_kept;
}

int voice_timing_format(char *out, size_t cap, const voice_timing_snap_t *snap)
{
    int n;
    const char *trigger;
    if (out == NULL || cap == 0) {
        return -1;
    }
    if (snap == NULL) {
        out[0] = '\0';
        return -1;
    }
    trigger = snap->trigger[0] != '\0' ? snap->trigger : "none";
    n = snprintf(out, cap,
                 "timing trigger %s token %d dns %d tcp %d tls %d resumed %d ws %d update %d ready %d mic %d play %d",
                 trigger, snap->token_ms, snap->dns_ms, snap->tcp_ms, snap->tls_ms, snap->tls_resumed,
                 snap->ws_ms, snap->update_ms, snap->ready_ms, snap->first_mic_ms, snap->first_play_ms);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}
