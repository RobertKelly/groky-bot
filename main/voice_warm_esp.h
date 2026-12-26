#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_transport.h"
#include "voice_warm.h"

void voice_warm_esp_start(void);
void voice_warm_esp_note_connect_begin(void);
void voice_warm_esp_note_connect_end(void);
void voice_warm_esp_log_token(int64_t took_ms, bool cached);
void voice_warm_esp_resolve(void);
void voice_warm_esp_ws_bind(esp_transport_handle_t ssl);
esp_transport_handle_t voice_warm_esp_ws_transport(void);
void voice_warm_esp_ws_prepare(const char *path, const char *headers);
void voice_warm_esp_ws_use_ticket(void);
void voice_warm_esp_ws_save_ticket(void);
bool voice_warm_esp_tls_resumed(void);
void voice_warm_esp_log_ws(int64_t took_ms);
void voice_warm_esp_log_update(int64_t took_ms);
void voice_warm_esp_log_ready(int64_t took_ms);
int64_t voice_warm_esp_connect_origin_us(void);
void voice_warm_esp_transport_lock(void);
void voice_warm_esp_transport_unlock(void);
void voice_warm_esp_transport_release(void);
void voice_client_prefetch_token(void);
