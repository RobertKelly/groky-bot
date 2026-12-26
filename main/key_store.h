#pragma once

/* Encrypted API key storage in NVS (docs/KEY_SETUP.md).
 *
 * Each allowlisted key (main/key_setup.h) is one AES-256-GCM blob in the
 * "groky_keys" namespace. The AES key comes from a random device secret
 * (NVS, "groky_kmeta") and the factory MAC. No eFuse, flash encryption,
 * secure boot or NVS encryption is used.
 *
 * Only PUT /v1/keys writes here and only GET /v1/keys reads the status.
 * Local mode (docs/LOCAL_MODE.md) reads values: local_mode_esp.c decrypts
 * xai_api_key, grokbot_webhook_url and grokbot_webhook_auth for its
 * direct HTTPS calls; speak_server.c only compares (key_store_value_eq). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "key_setup.h"

/* Boot: load the status bits and the setup token (made on first boot).
 * Cheap; a failure leaves the store off and is only logged. Call after
 * nvs_flash_init(), from a task with an internal-RAM stack. */
void key_store_init(void);
bool key_store_ready(void);

/* Bit i set = key i is stored. RAM only, any task. */
uint32_t key_store_status_bits(void);
bool key_store_is_set(int id);

/* Apply a parsed request: set or clear each item. NVS work runs through
 * run_on_internal_stack(), so any task may call this. */
esp_err_t key_store_apply(const key_setup_req_t *req);
uint32_t key_store_generation(void);

/* Decrypted value for later firmware use. Never exposed over HTTP.
 * out gets a NUL-terminated string. */
esp_err_t key_store_get(int id, char *out, size_t cap, size_t *len);

/* Constant-time check of got against stored key id (speak token, webhook
 * secret). Compares SHA-256 digests; the first call per key decrypts once
 * on an internal stack, later calls are RAM only. An unset key never
 * matches. Any task. */
bool key_store_value_eq(int id, const char *got);

/* Setup token: constant-time check (RAM, any task). */
bool key_store_setup_token_ok(const char *got);
/* For the USB console only: copy / replace the setup token. */
esp_err_t key_store_copy_setup_token(char *out, size_t cap);
esp_err_t key_store_rotate_setup_token(void);
esp_err_t key_store_set_setup_token(const char *token);
