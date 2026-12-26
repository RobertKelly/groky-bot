#include "voice_uplink.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

void voice_uplink_init(voice_uplink_t *u)
{
    if (u == NULL) {
        return;
    }
    u->want_binary = true;
    u->use_binary = true;
    u->fallback_json = false;
}

const char *voice_uplink_request_transport(const voice_uplink_t *u)
{
    if (u == NULL || u->fallback_json || !u->want_binary) {
        return "json";
    }
    return "binary";
}

void voice_uplink_on_echo(voice_uplink_t *u, bool transport_present, bool echoed_binary)
{
    if (u == NULL) {
        return;
    }
    if (u->fallback_json) {
        u->use_binary = false;
        return;
    }
    if (!transport_present) {
        u->use_binary = u->want_binary;
        return;
    }
    u->use_binary = echoed_binary;
    if (!echoed_binary) {
        u->want_binary = false;
    }
}

bool voice_uplink_on_reject(voice_uplink_t *u)
{
    if (u == NULL || u->fallback_json) {
        return false;
    }
    u->fallback_json = true;
    u->want_binary = false;
    u->use_binary = false;
    return true;
}

bool voice_uplink_send_binary(const voice_uplink_t *u)
{
    return u != NULL && u->use_binary && !u->fallback_json;
}

int voice_uplink_json_append(char *out, size_t cap, const char *b64)
{
    int n;
    if (out == NULL || cap == 0 || b64 == NULL) {
        return -1;
    }
    n = snprintf(out, cap, "{\"type\":\"input_audio_buffer.append\",\"audio\":\"%s\"}", b64);
    if (n < 0 || (size_t)n >= cap) {
        if (cap > 0) {
            out[0] = '\0';
        }
        return -1;
    }
    return n;
}

bool voice_uplink_error_rejects_binary(const char *raw)
{
    if (raw == NULL || raw[0] == '\0') {
        return false;
    }
    if (strcasestr(raw, "transport") != NULL) {
        return true;
    }
    if (strcasestr(raw, "binary") != NULL) {
        return true;
    }
    return false;
}
