#pragma once

/* Local mode on the device (docs/LOCAL_MODE.md): the notes_local setting,
 * the Grok Bot webhook post, the xAI client secret and timers on Groky.
 * The rules are in local_mode.c (host tested). */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "local_mode.h"

/* Boot, after nvs_flash_init() and key_store_init(), on an internal stack:
 * loads notes_local (NVS "groky_local", default off). */
void local_mode_init(void);

/* What GET /v1/local reports: grokbot_direct, voice_direct and timers_local
 * are always true (those paths are the only ones); notes_local is the
 * saved choice. */
local_mode_settings_t local_mode_settings(void);

/* Persist notes_local when req has it (NVS write on an internal stack)
 * and run its action, if any. The other three flags are accepted and
 * ignored. Any task. */
esp_err_t local_mode_apply(const local_mode_req_t *req);

/* The tailnet IP while the tailnet is connected, else 0. */
uint32_t local_mode_tailnet_ip(void);
/* The same, and our MagicDNS name into name ("" when not connected or not
 * known; name may be NULL). */
uint32_t local_mode_tailnet(char *name, size_t cap);

/* tailnet_name (may be NULL) gets the MagicDNS name for the callback URL. */
local_route_t local_mode_grokbot_route_now(local_why_t *why, uint32_t *tailnet_ip, char *tailnet_name,
                                           size_t name_cap);
local_route_t local_mode_voice_route_now(local_why_t *why);

/* GET /v1/local and the console: booleans and tags only. */
void local_mode_status(local_mode_status_t *st);

/* Post an ask straight to the stored webhook. Returns a malloc'd
 * answer ({"status":"pending","function_call_output":...}) and *status the
 * webhook's HTTP status, or NULL when the webhook keys or the tailnet are
 * missing or the post failed: the call then fails with a short line.
 * Blocking HTTPS; call from a worker task, never the LVGL or HTTP server
 * task. */
char *local_mode_grokbot_ask(const char *request_id, const char *text, int *status);
/* The same post for the named-bot tools (local_bots.h): bot, when not
 * NULL, is added to the webhook body as "bot". Same answer and fallback. */
char *local_mode_grokbot_ask_bot(const char *request_id, const char *text, const char *bot, int *status);

/* One direct webhook test post on the local worker; logs the status code
 * only. ESP_ERR_INVALID_STATE when keys or the tailnet are missing. */
esp_err_t local_mode_grokbot_test(void);

/* Mint an xAI realtime client secret with the stored API key.
 * out gets the secret (NUL-terminated). Logs status, time and the largest
 * internal DMA block, never the key or the secret. Blocking HTTPS. */
esp_err_t local_mode_xai_token(char *out, size_t cap);
bool local_mode_xai_key_set(void);
uint32_t local_mode_xai_key_gen(void);

/* Voice timers on Groky (local_timers.h). Tool worker only.
 *
 * set: checks the arguments (400 {"error":..} on bad ones), starts the
 * face's countdown with a "timer" show frame and returns the create()
 * answer with an 8-hex-digit id, *status 200. NULL when the wall clock is
 * not set, memory is short or the face queue is full: the call then fails
 * with a short line. Both return malloc'd JSON.
 *
 * cancel: clears the timer off the face and returns the cancel() answer.
 * query may be the id, the label, or empty for the only running timer.
 * A name that matches nothing or several timers gets a local "ok":false
 * answer; only an unknown 8-hex id returns NULL: the model then hears
 * "I could not cancel that timer". */
char *local_mode_timer_set(const char *label, int seconds, int *status);
char *local_mode_timer_cancel(const char *query, int *status);
/* list_timers: the local timers still counting down. NULL when memory is
 * short. */
char *local_mode_timer_list(int *status);
/* An ask_grok_bot request that only asks to cancel or list timers is
 * answered locally (*handled true, answer may still be NULL if memory is
 * short). Otherwise *handled false. */
char *local_mode_timer_request(const char *request, bool *handled, int *status);
/* Notes on Groky (docs/LOCAL_NOTES.md). Default off: note / read_notes are
 * sent to Grok Bot, which keeps them. */
bool local_mode_notes_local(void);

/* Implemented in voice_client.c: the direct-voice self test. start opens a
 * direct xAI session (if the key is stored),
 * sends one short text turn and logs token, connect, session.updated,
 * audio deltas and playback. */
esp_err_t voice_client_direct_test_start(void);
/* state: "idle", "running", "pass" or "fail". */
void voice_client_direct_test_status(const char **state, unsigned *deltas, unsigned *bytes);
