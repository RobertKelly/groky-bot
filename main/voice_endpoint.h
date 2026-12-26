#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Realtime voice WebSocket endpoint. voice_client opens the URL that
 * local_mode_xai_ws_url() stored (the xAI realtime URI for the configured
 * model), else the api.grok.com default. Pure C, host tested. */

/* Room for the stored URL, terminator included. */
#define VOICE_WS_URL_MAX 256
#define VOICE_WS_PORT 443

/* The URL to open: stored when it is non-empty, else fallback. */
const char *voice_endpoint_pick(const char *stored, const char *fallback);

/* True when url is a plain (non-TLS) ws:// address. */
bool voice_endpoint_is_plain(const char *url);
