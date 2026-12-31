#include "health_json.h"

#include <stdio.h>
#include <string.h>

#include "crash_store.h"
#include "wake_hist.h"

static int json_escape(char *out, size_t cap, const char *src)
{
    size_t n = 0;
    if (out == NULL || cap == 0) {
        return -1;
    }
    if (src == NULL) {
        src = "";
    }
    for (; *src != '\0'; src++) {
        unsigned char c = (unsigned char)*src;
        const char *rep = NULL;
        char hex[7];
        if (c == '"' || c == '\\') {
            hex[0] = '\\';
            hex[1] = (char)c;
            hex[2] = '\0';
            rep = hex;
        } else if (c < 0x20) {
            snprintf(hex, sizeof(hex), "\\u%04x", c);
            rep = hex;
        }
        if (rep != NULL) {
            size_t r = strlen(rep);
            if (n + r >= cap) {
                return -1;
            }
            memcpy(out + n, rep, r);
            n += r;
        } else {
            if (n + 1 >= cap) {
                return -1;
            }
            out[n++] = (char)c;
        }
    }
    out[n] = '\0';
    return (int)n;
}

int health_json(char *out, size_t cap, int last_reset_reason, unsigned uptime_s, const char *last_rollback,
                const char *tailnet, int tailnet_attempts, const char *last_ota_error, const char *ota_stage,
                const health_voice_t *voice)
{
    int n;
    const char *trigger = "none";
    const char *input = "json";
    const char *selected_bot = "groky";
    const char *last_session_error = "";
    char session_error[384];
    int token_ms = 0;
    int dns_ms = 0;
    int tcp_ms = 0;
    int tls_ms = 0;
    int tls_resumed = 0;
    int ws_ms = 0;
    int update_ms = 0;
    int ready_ms = 0;
    int first_mic_ms = 0;
    int first_play_ms = 0;
    unsigned underruns = 0;
    unsigned ring_low_ms = 0;
    unsigned high_ms = 0;
    unsigned i2s_timeouts = 0;
    unsigned i2s_fails = 0;
    int render_ms = 0;
    int face_fps = 0;
    int face_inv = 0;

    if (out == NULL || cap == 0) {
        return -1;
    }
    if (last_rollback == NULL) {
        last_rollback = "";
    }
    if (tailnet == NULL || tailnet[0] == '\0') {
        tailnet = "connecting";
    }
    if (tailnet_attempts < 0) {
        tailnet_attempts = 0;
    }
    if (last_ota_error == NULL) {
        last_ota_error = "";
    }
    if (ota_stage == NULL || ota_stage[0] == '\0') {
        ota_stage = "idle";
    }
    if (voice != NULL) {
        if (voice->trigger != NULL && voice->trigger[0] != '\0') {
            trigger = voice->trigger;
        }
        if (voice->input_transport != NULL && voice->input_transport[0] != '\0') {
            input = voice->input_transport;
        }
        if (voice->selected_bot != NULL && voice->selected_bot[0] != '\0') {
            selected_bot = voice->selected_bot;
        }
        if (voice->last_session_error != NULL) {
            last_session_error = voice->last_session_error;
        }
        token_ms = voice->token_ms;
        dns_ms = voice->dns_ms;
        tcp_ms = voice->tcp_ms;
        tls_ms = voice->tls_ms;
        tls_resumed = voice->tls_resumed;
        ws_ms = voice->ws_ms;
        update_ms = voice->update_ms;
        ready_ms = voice->ready_ms;
        first_mic_ms = voice->first_mic_ms;
        first_play_ms = voice->first_play_ms;
        underruns = voice->underruns;
        ring_low_ms = voice->ring_low_ms;
        high_ms = voice->high_ms;
        i2s_timeouts = voice->i2s_timeouts;
        i2s_fails = voice->i2s_fails;
        render_ms = voice->render_ms;
        face_fps = voice->face_fps;
        face_inv = voice->face_inv;
    }
    if (json_escape(session_error, sizeof(session_error), last_session_error) < 0) {
        out[0] = '\0';
        return -1;
    }
    n = snprintf(out, cap,
                 "{\"ok\":true,\"last_reset_reason\":%d,\"uptime_s\":%u,\"last_rollback\":\"%s\",\"tailnet\":\"%s\","
                 "\"tailnet_attempts\":%d,\"last_ota_error\":\"%s\",\"ota\":\"%s\","
                 "\"timing\":{\"trigger\":\"%s\",\"token_ms\":%d,\"dns_ms\":%d,\"tcp_ms\":%d,\"tls_ms\":%d,"
                 "\"tls_resumed\":%d,\"ws_ms\":%d,\"update_ms\":%d,\"ready_ms\":%d,\"first_mic_ms\":%d,"
                 "\"first_play_ms\":%d},\"playback\":{\"underruns\":%u,\"ring_low_ms\":%u,\"high_ms\":%u,"
                 "\"i2s_timeouts\":%u,\"i2s_fails\":%u},\"face\":{\"render_ms\":%d,\"fps\":%d,\"inv\":%d},"
                 "\"input_transport\":\"%s\",\"selected_bot\":\"%s\","
                 "\"last_session_error\":\"%s\"}",
                 last_reset_reason, uptime_s, last_rollback, tailnet, tailnet_attempts, last_ota_error, ota_stage,
                 trigger, token_ms, dns_ms, tcp_ms, tls_ms, tls_resumed, ws_ms, update_ms, ready_ms, first_mic_ms,
                 first_play_ms, underruns, ring_low_ms, high_ms, i2s_timeouts, i2s_fails, render_ms, face_fps, face_inv,
                 input,
                 selected_bot, session_error);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    if (n < 1 || out[n - 1] != '}') {
        out[0] = '\0';
        return -1;
    }
    {
        size_t used = (size_t)(n - 1);
        int prefix;
        int w;
        int tail;
        if (used + 10 >= cap) {
            out[0] = '\0';
            return -1;
        }
        prefix = snprintf(out + used, cap - used, ",\"wakes\":");
        if (prefix < 0 || (size_t)prefix >= cap - used) {
            out[0] = '\0';
            return -1;
        }
        used += (size_t)prefix;
        w = wake_hist_json_array(out + used, cap - used);
        if (w < 0) {
            out[0] = '\0';
            return -1;
        }
        used += (size_t)w;
        prefix = snprintf(out + used, cap - used, ",\"wakes_span_reboot\":%s,\"last_crash\":",
                          wake_hist_spans_reboot() ? "true" : "false");
        if (prefix < 0 || (size_t)prefix >= cap - used) {
            out[0] = '\0';
            return -1;
        }
        used += (size_t)prefix;
        w = crash_store_json(out + used, cap - used);
        if (w < 0) {
            out[0] = '\0';
            return -1;
        }
        used += (size_t)w;
        tail = snprintf(out + used, cap - used, "}");
        if (tail < 0 || (size_t)tail >= cap - used) {
            out[0] = '\0';
            return -1;
        }
        n = (int)(used + (size_t)tail);
    }
    return n;
}
