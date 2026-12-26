#pragma once

/* Local mode: how Groky works on its own, with webhooks over the tailnet
 * (docs/LOCAL_MODE.md). Pure rules, no ESP-IDF, tested on the host by
 * tests/test_local_mode.c.
 *
 *  1. answers over the tailnet: who may POST /speak and the Grok Bot
 *     callback, and the GET/PUT /v1/local control endpoint;
 *  2. Groky asks Grok Bot's webhook directly;
 *  3. Groky opens the xAI realtime session directly;
 *  4. voice timers run on Groky (local_timers.h).
 *
 * 2 to 4 are always on. Of the settings only
 * notes_local still chooses (notes on Groky or kept by Grok Bot).
 * main/local_mode_esp.c does NVS, HTTPS and the key store. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- who may call ----------------------------------------------------- */

/* What the HTTP glue found on one request. Each *_ok is a constant-time
 * compare already done against a non-empty secret (an unset secret is
 * never "ok"). peer/local are host-order IPv4 of the two socket ends. */
typedef struct {
    uint32_t peer;
    uint32_t local;
    bool compiled_ok; /* X-Groky-Token == CONFIG_GROKY_SPEAK_TOKEN */
    bool stored_ok;   /* X-Groky-Token == stored speak_token */
    bool setup_ok;    /* X-Groky-Setup-Token == the device setup token */
    bool webhook_ok;  /* Authorization: Bearer == stored grokbot_webhook_auth */
} local_auth_in_t;

typedef enum {
    LOCAL_AUTH_NONE = 0,
    LOCAL_AUTH_COMPILED,    /* the compiled speak token (unchanged path) */
    LOCAL_AUTH_STORED,      /* the stored speak_token, from any source */
    LOCAL_AUTH_SETUP,       /* the setup token, tailnet source only */
    LOCAL_AUTH_WEBHOOK,     /* the Grok Bot webhook secret (callback only) */
} local_auth_t;

/* POST /speak: the compiled token, else the stored speak_token, else the
 * setup token but only from a tailnet client on the tailnet address
 * (key_setup_source_ok). NONE means 401. */
local_auth_t local_mode_speak_auth(const local_auth_in_t *in);

/* POST /v1/grokbot/callback: tailnet clients only (403 otherwise), then the
 * webhook secret as Bearer, the stored speak_token or the setup token.
 * Returns 0 and sets *how, or 403 / 401. */
int local_mode_callback_auth(const local_auth_in_t *in, local_auth_t *how);

local_auth_t local_mode_admin_auth(const local_auth_in_t *in);

const char *local_mode_auth_name(local_auth_t how);

/* "Bearer <token>" (scheme case-insensitive, one or more spaces). Copies
 * the token into out; false (out "") when the header is not a Bearer. */
bool local_mode_bearer(const char *header, char *out, size_t cap);

/* ---- settings and routes ---------------------------------------------- */

typedef struct {
    bool notes_local;
} local_mode_settings_t;

/* NONE: the direct route is not ready (why says what is missing); the
 * call then fails. There is no other route. */
typedef enum {
    LOCAL_ROUTE_NONE = 0,
    LOCAL_ROUTE_DIRECT,
} local_route_t;

/* Why a direct route is not used (for logs and the status JSON). */
typedef enum {
    LOCAL_WHY_OK = 0,
    LOCAL_WHY_NO_URL,     /* grokbot_webhook_url not stored */
    LOCAL_WHY_NO_AUTH,    /* grokbot_webhook_auth not stored */
    LOCAL_WHY_NO_TAILNET, /* tailnet not connected: no callback address */
    LOCAL_WHY_NO_KEY,     /* xai_api_key not stored */
} local_why_t;

const char *local_mode_why_name(local_why_t why);

local_route_t local_mode_grokbot_route(bool url_set, bool auth_set, uint32_t tailnet_ip, local_why_t *why);
local_route_t local_mode_voice_route(bool key_set, local_why_t *why);

/* ---- PUT /v1/local ---------------------------------------------------- */

#define LOCAL_BODY_MAX 512

typedef enum {
    LOCAL_ACTION_NONE = 0,
    LOCAL_ACTION_GROKBOT_TEST, /* one direct webhook post, status code logged */
    LOCAL_ACTION_VOICE_TEST,   /* one direct xAI session with a short text turn */
} local_action_t;

typedef struct {
    bool has_notes_local;
    bool notes_local;
    bool has_quiet_hours;
    bool quiet_hours;
    bool has_quiet_start;
    int quiet_start_min;
    bool has_quiet_end;
    int quiet_end_min;
    local_action_t action;
} local_mode_req_t;

/* {"notes_local":bool,"action":"grokbot_test"|"voice_test"}: every field
 * optional, at least one. Unknown names, wrong types and duplicates refuse
 * the whole request. Returns 0 or 400 with a short tag in *why ("json",
 * "name", "value", "duplicate", "empty"). body is not modified; len bytes,
 * NUL not needed. */
int local_mode_parse(const char *body, size_t len, local_mode_req_t *out, const char **why);

/* 253 characters plus the NUL (ML_DNS_NAME_MAX, TAILNET_DNS_NAME_MAX). */
#define LOCAL_TAILNET_NAME_MAX 254
/* Room for local_mode_status_json() with the longest tailnet name. */
#define LOCAL_STATUS_JSON_MAX 1280

/* Everything GET /v1/local reports. Booleans, fixed tags and the tailnet
 * address and name only. The struct is about 300 bytes: callers keep it
 * in PSRAM, not on an internal stack. */
typedef struct {
    local_mode_settings_t settings;
    uint32_t key_bits;       /* key_store_status_bits() */
    uint32_t tailnet_ip;     /* 0 when not connected */
    /* Our MagicDNS name while connected, "" when unknown. Reported only if
     * ml_dns_name_normalize() accepts it. Not a secret: a hostname. */
    char tailnet_name[LOCAL_TAILNET_NAME_MAX];
    bool compiled_speak_token;
    local_route_t grokbot_route;
    local_why_t grokbot_why;
    local_route_t voice_route;
    local_why_t voice_why;
    int grokbot_test_status; /* last test post: HTTP status, 0 none, -1 transport */
    const char *voice_test;  /* "idle", "running", "pass", "fail" */
    unsigned voice_test_deltas;
    unsigned voice_test_bytes;
    bool quiet_on;
    int quiet_start_min;
    int quiet_end_min;
    bool quiet_now;
    int pushes_waiting;
    const char *ota_image;
} local_mode_status_t;

/* {"grokbot_direct":false,...,"keys":{...},...}. Never a value or a token.
 * Returns the length or -1 if cap is short. */
int local_mode_status_json(const local_mode_status_t *st, char *out, size_t cap);

/* ---- Grok Bot webhook ------------------------------------------------- */

#define LOCAL_CALLBACK_PATH "/v1/grokbot/callback"
/* "http://" + a 253-character name + ":65535" + the path, with the NUL. */
#define LOCAL_CALLBACK_URL_MAX 300

/* "http://100.x.y.z/v1/grokbot/callback" (":port" when port != 80).
 * Returns the length or -1. ip 0 is refused. */
int local_mode_callback_url(uint32_t ip, int port, char *out, size_t cap);

/* The callback URL Grok Bot is handed. The answering routine only calls
 * back to tailnet DNS names (*.ts.net), so Groky's MagicDNS name is used
 * when known: "http://groky.example-tailnet.ts.net/v1/grokbot/callback"
 * (":port" when port != 80). dns_name is normalised and checked with
 * ml_dns_name_normalize() (trailing dot dropped, lowercased, LDH labels,
 * <= 253, at least one dot, no scheme/port/path); NULL, "" or an invalid
 * name falls back to local_mode_callback_url(ip, ...) exactly as before.
 * *by_name (may be NULL) says which was used. Returns the length or -1
 * (cap short, bad port, or no valid name and ip 0); out is "" on -1. */
int local_mode_callback_url_for(const char *dns_name, uint32_t ip, int port, char *out, size_t cap,
                                bool *by_name);

/* The webhook body Grok Bot expects:
 * {"request_id":..,"text":..,"context":{"source":"groky"},"callback_url":..}
 * Returns the length or -1 if cap is short or an argument is missing. */
int local_mode_grokbot_body(const char *request_id, const char *text, const char *callback_url, char *out,
                            size_t cap);

typedef struct {
    const char *kind;
    const char *status;
    const char *device;
    const char *transcript;
    const char *history_json;
} local_grokbot_ctx_t;

int local_mode_grokbot_body_ctx(const char *request_id, const char *text, const char *callback_url,
                                const local_grokbot_ctx_t *ctx, char *out, size_t cap);

/* What ask_grok_bot hands the tool code after a direct post, in the shape
 * voice_turn_ask_accepted() and the function_call_output path read.
 * 2xx -> {"request_id":.., "status":"pending","function_call_output":<ack>};
 * else -1 (the call fails with a short line). */
int local_mode_ask_ack(const char *request_id, int webhook_status, char *out, size_t cap);

/* X-Hub-Signature-256 value for a body MAC: "sha256=" + 64 lowercase hex. */
int local_mode_sig_header(const uint8_t mac[32], char *out, size_t cap);

/* The line to speak for a callback {"request_id","text","status"}: the
 * text as a verbatim GROKY_SAY line (prefix added unless present), or a
 * short failure line when there is no text and status is not "ok"/"done"/
 * absent. False when there is nothing to say. */
bool local_mode_callback_line(const char *text, const char *status, char *out, size_t cap);

/* ---- direct xAI voice ------------------------------------------------- */

#define LOCAL_XAI_SECRET_URL "https://api.grok.com/v1/realtime/client_secrets"
#define LOCAL_XAI_SECRET_BODY "{\"expires_after\":{\"seconds\":300}}"

/* "wss://api.grok.com/v1/realtime?model=<model>" (the host main uses, see
 * tests/test_voice_host.py). Model: [A-Za-z0-9._-]+.
 * Returns the length or -1. */
int local_mode_xai_ws_url(const char *model, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
