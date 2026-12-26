#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    bool want_binary;
    bool use_binary;
    bool fallback_json;
} voice_uplink_t;

void voice_uplink_init(voice_uplink_t *u);
const char *voice_uplink_request_transport(const voice_uplink_t *u);
void voice_uplink_on_echo(voice_uplink_t *u, bool transport_present, bool echoed_binary);
bool voice_uplink_on_reject(voice_uplink_t *u);
bool voice_uplink_send_binary(const voice_uplink_t *u);
int voice_uplink_json_append(char *out, size_t cap, const char *b64);
bool voice_uplink_error_rejects_binary(const char *raw);
