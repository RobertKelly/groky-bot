#pragma once

/* Tailnet-only API key setup: the pure rules (no ESP-IDF).
 *
 * - which names may be stored (a fixed allowlist),
 * - who may ask (tailnet peer on the tailnet interface, then a setup token),
 * - what a request body may hold (strict JSON object of string|null),
 * - how a value is sealed (AES-256-GCM, key name bound as AAD).
 *
 * main/key_store.c does NVS and the mbedTLS glue; tests/test_key_setup.c
 * runs all of this on the host with a portable crypto implementation.
 * See docs/KEY_SETUP.md. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- names ------------------------------------------------------------ */

typedef enum {
    KEY_SETUP_XAI_API_KEY = 0,
    KEY_SETUP_GROKBOT_WEBHOOK_URL,
    KEY_SETUP_GROKBOT_WEBHOOK_AUTH,
    KEY_SETUP_SPEAK_TOKEN,
    KEY_SETUP_COUNT,
} key_setup_id_t;

/* Wire name ("xai_api_key", ...) or NULL for an out-of-range id. */
const char *key_setup_name(int id);
/* Exact, case-sensitive match against the allowlist; -1 if not allowed. */
int key_setup_id(const char *name);
/* The value must be an https:// URL. */
bool key_setup_is_url(int id);

/* ---- who may ask ------------------------------------------------------ */

/* Tailnet client: peer in 100.64.0.0/10 AND the connection arrived on a
 * local address in 100.64.0.0/10 (the tailnet interface). Host order.
 * LAN, loopback, public, 0 (native IPv6) are all refused. */
bool key_setup_source_ok(uint32_t peer, uint32_t local);

/* Constant-time string compare over the longer length. An empty or NULL
 * want never matches (an unset token is no token). */
bool key_setup_token_eq(const char *got, const char *want);

#define KEY_SETUP_TOKEN_HEX 32
#define KEY_SETUP_TOKEN_MIN 32
#define KEY_SETUP_TOKEN_MAX 128

bool key_setup_token_valid(const char *token);
int key_setup_token_replace(char *stored, size_t cap, const char *token);

/* ---- request ---------------------------------------------------------- */

#define KEY_SETUP_VALUE_MIN 1
#define KEY_SETUP_VALUE_MAX 1024
#define KEY_SETUP_BODY_MAX 4096

/* Printable ASCII (0x20..0x7E) only, 1..KEY_SETUP_VALUE_MAX bytes; URL
 * names also need "https://" and a non-empty host without spaces. */
bool key_setup_value_ok(int id, const char *value, size_t len);

typedef struct {
    int id;            /* key_setup_id_t */
    bool clear;        /* JSON null: delete this key */
    const char *value; /* NUL-terminated, points into the parsed body */
    size_t len;
} key_setup_item_t;

typedef struct {
    int count;
    key_setup_item_t items[KEY_SETUP_COUNT];
} key_setup_req_t;

/* Parse {"name":"value"|null, ...} in place (strings are unescaped into
 * body). Every name must be allowlisted, appear once, and every value
 * must pass key_setup_value_ok(); otherwise the whole request is refused.
 * Returns 0 or 400; *why gets a short non-secret tag ("json", "name",
 * "duplicate", "value", "empty"). body must hold len bytes plus a NUL. */
int key_setup_parse(char *body, size_t len, key_setup_req_t *out, const char **why);

typedef struct {
    uint32_t peer;          /* host-order IPv4 of the client, 0 if not IPv4 */
    uint32_t local;         /* host-order IPv4 the connection arrived on */
    const char *got_token;  /* X-Groky-Setup-Token header or NULL */
    const char *setup_token;/* the device's setup token */
} key_setup_auth_t;

/* 0 if allowed, 403 if not a tailnet client, 401 if the token is wrong.
 * The source check always comes first. */
int key_setup_authorize(const key_setup_auth_t *auth);

/* Whole write decision in check order: 403 source, 401 token, 400 size
 * (content_len outside 1..KEY_SETUP_BODY_MAX), 400 body (parse). body may
 * be NULL when only the first checks matter. Returns 0 when *out may be
 * applied. */
int key_setup_decide(const key_setup_auth_t *auth, long content_len, char *body,
                     key_setup_req_t *out, const char **why);

/* {"xai_api_key":true,...}: one boolean per allowlisted name, bit id
 * set = stored. Never a value. Returns the length or -1 if cap is short. */
int key_setup_status_json(uint32_t set_bits, char *out, size_t cap);

/* ---- crypto ----------------------------------------------------------- */

/* Small interface so the host tests can swap the implementation.
 * Return 0 on success. gcm_decrypt must return non-zero (and the caller
 * ignores out) when the tag does not verify. */
typedef struct {
    void *ctx;
    int (*gcm_encrypt)(void *ctx, const uint8_t key[32], const uint8_t iv[12],
                       const uint8_t *aad, size_t aad_len,
                       const uint8_t *in, size_t len, uint8_t *out, uint8_t tag[16]);
    int (*gcm_decrypt)(void *ctx, const uint8_t key[32], const uint8_t iv[12],
                       const uint8_t *aad, size_t aad_len,
                       const uint8_t *in, size_t len, const uint8_t tag[16], uint8_t *out);
    int (*sha256)(void *ctx, const uint8_t *in, size_t len, uint8_t out[32]);
    int (*random)(void *ctx, uint8_t *out, size_t len);
} key_setup_crypto_t;

#define KEY_SETUP_BLOB_VERSION 1
#define KEY_SETUP_NONCE_LEN 12
#define KEY_SETUP_TAG_LEN 16
#define KEY_SETUP_BLOB_OVERHEAD (1 + KEY_SETUP_NONCE_LEN + KEY_SETUP_TAG_LEN)
#define KEY_SETUP_BLOB_MAX (KEY_SETUP_VALUE_MAX + KEY_SETUP_BLOB_OVERHEAD)

/* HMAC-SHA256 over the one-shot sha256 in c. msg_len <= 128. */
int key_setup_hmac_sha256(const key_setup_crypto_t *c, const uint8_t *key, size_t key_len,
                          const uint8_t *msg, size_t msg_len, uint8_t out[32]);

/* AES key = HMAC-SHA256(device_secret, "groky-keystore-v1" || mac). */
int key_setup_derive_key(const key_setup_crypto_t *c, const uint8_t secret[32],
                         const uint8_t *mac, size_t mac_len, uint8_t out[32]);

/* Blob: version(1) | nonce(12) | ciphertext(len) | tag(16).
 * AAD = version byte || key name, so a blob only opens under its name. */
int key_setup_seal(const key_setup_crypto_t *c, const uint8_t key[32], int id,
                   const uint8_t *in, size_t len, uint8_t *blob, size_t cap, size_t *blob_len);
/* out needs blob_len - KEY_SETUP_BLOB_OVERHEAD bytes. Non-zero on a bad
 * version, wrong key, wrong name or any changed byte. */
int key_setup_open(const key_setup_crypto_t *c, const uint8_t key[32], int id,
                   const uint8_t *blob, size_t blob_len, uint8_t *out, size_t cap, size_t *out_len);

/* KEY_SETUP_TOKEN_HEX lowercase hex chars + NUL from c->random. */
int key_setup_new_token(const key_setup_crypto_t *c, char *out, size_t cap);

/* Zero memory the compiler may not drop. */
void key_setup_wipe(void *p, size_t n);

#ifdef __cplusplus
}
#endif
