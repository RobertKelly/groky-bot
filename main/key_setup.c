#include "key_setup.h"

#include <stdio.h>
#include <string.h>

#include "tailnet_login.h"

/* ---- names ------------------------------------------------------------ */

static const char *const NAMES[KEY_SETUP_COUNT] = {
    [KEY_SETUP_XAI_API_KEY] = "xai_api_key",
    [KEY_SETUP_GROKBOT_WEBHOOK_URL] = "grokbot_webhook_url",
    [KEY_SETUP_GROKBOT_WEBHOOK_AUTH] = "grokbot_webhook_auth",
    [KEY_SETUP_SPEAK_TOKEN] = "speak_token",
};

const char *key_setup_name(int id)
{
    if (id < 0 || id >= KEY_SETUP_COUNT) {
        return NULL;
    }
    return NAMES[id];
}

int key_setup_id(const char *name)
{
    if (name == NULL) {
        return -1;
    }
    for (int i = 0; i < KEY_SETUP_COUNT; i++) {
        if (strcmp(name, NAMES[i]) == 0) {
            return i;
        }
    }
    return -1;
}

bool key_setup_is_url(int id)
{
    return id == KEY_SETUP_GROKBOT_WEBHOOK_URL;
}

/* ---- who may ask ------------------------------------------------------ */

bool key_setup_source_ok(uint32_t peer, uint32_t local)
{
    return tailnet_ipv4_is_tailnet(peer) && tailnet_ipv4_is_tailnet(local);
}

bool key_setup_token_eq(const char *got, const char *want)
{
    if (got == NULL || want == NULL || want[0] == '\0') {
        return false;
    }
    size_t gl = strlen(got);
    size_t wl = strlen(want);
    size_t n = gl > wl ? gl : wl;
    unsigned diff = (unsigned)(gl ^ wl);
    for (size_t i = 0; i < n; i++) {
        unsigned a = i < gl ? (unsigned char)got[i] : 0u;
        unsigned b = i < wl ? (unsigned char)want[i] : 0u;
        diff |= a ^ b;
    }
    return diff == 0;
}

bool key_setup_token_valid(const char *token)
{
    size_t n;
    size_t i;
    if (token == NULL) {
        return false;
    }
    n = strlen(token);
    if (n < KEY_SETUP_TOKEN_MIN || n > KEY_SETUP_TOKEN_MAX) {
        return false;
    }
    for (i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)token[i];
        if (ch <= 0x20 || ch > 0x7E) {
            return false;
        }
    }
    return true;
}

int key_setup_token_replace(char *stored, size_t cap, const char *token)
{
    size_t n;
    if (stored == NULL || cap < KEY_SETUP_TOKEN_MAX + 1 || !key_setup_token_valid(token)) {
        return -1;
    }
    n = strlen(token);
    key_setup_wipe(stored, cap);
    memcpy(stored, token, n);
    stored[n] = '\0';
    return 0;
}

/* ---- request ---------------------------------------------------------- */

bool key_setup_value_ok(int id, const char *value, size_t len)
{
    if (key_setup_name(id) == NULL || value == NULL) {
        return false;
    }
    if (len < KEY_SETUP_VALUE_MIN || len > KEY_SETUP_VALUE_MAX) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)value[i];
        if (ch < 0x20 || ch > 0x7E) {
            return false;
        }
    }
    if (key_setup_is_url(id)) {
        static const char HTTPS[] = "https://";
        const size_t hl = sizeof(HTTPS) - 1;
        if (len <= hl || memcmp(value, HTTPS, hl) != 0) {
            return false;
        }
        if (value[hl] == '/' || value[hl] == '@' || value[hl] == ':' || value[hl] == '?' ||
            value[hl] == '#') {
            return false;
        }
        for (size_t i = hl; i < len; i++) {
            if (value[i] == ' ') {
                return false;
            }
        }
    }
    return true;
}

typedef struct {
    char *p;
    char *end;
} cursor_t;

static void skip_ws(cursor_t *c)
{
    while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' || *c->p == '\n' || *c->p == '\r')) {
        c->p++;
    }
}

static int hexval(char ch)
{
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

/* A JSON string at c->p (the opening quote). Unescaped in place: the
 * output never outruns the input. Escapes that decode outside 0x01..0x7F
 * are refused here; control bytes are left for the value check. */
static bool parse_string(cursor_t *c, char **out, size_t *out_len)
{
    if (c->p >= c->end || *c->p != '"') {
        return false;
    }
    c->p++;
    char *w = c->p;
    char *start = w;
    while (c->p < c->end) {
        char ch = *c->p++;
        if (ch == '"') {
            *out = start;
            *out_len = (size_t)(w - start);
            *w = '\0'; /* w < c->p: the closing quote's slot or earlier */
            return true;
        }
        if ((unsigned char)ch < 0x20) {
            return false; /* raw control characters are not JSON */
        }
        if (ch != '\\') {
            *w++ = ch;
            continue;
        }
        if (c->p >= c->end) {
            return false;
        }
        char e = *c->p++;
        switch (e) {
        case '"': *w++ = '"'; break;
        case '\\': *w++ = '\\'; break;
        case '/': *w++ = '/'; break;
        case 'b': *w++ = '\b'; break;
        case 'f': *w++ = '\f'; break;
        case 'n': *w++ = '\n'; break;
        case 'r': *w++ = '\r'; break;
        case 't': *w++ = '\t'; break;
        case 'u': {
            if (c->end - c->p < 4) {
                return false;
            }
            int v = 0;
            for (int i = 0; i < 4; i++) {
                int h = hexval(c->p[i]);
                if (h < 0) {
                    return false;
                }
                v = (v << 4) | h;
            }
            c->p += 4;
            if (v == 0 || v > 0x7F) {
                return false; /* ASCII only; no embedded NUL */
            }
            *w++ = (char)v;
            break;
        }
        default:
            return false;
        }
    }
    return false;
}

static int parse_body(char *body, size_t len, key_setup_req_t *out, const char **why)
{
    *why = "json";
    if (out == NULL) {
        return 400;
    }
    memset(out, 0, sizeof(*out));
    if (body == NULL || len == 0 || len > KEY_SETUP_BODY_MAX || memchr(body, '\0', len) != NULL) {
        return 400;
    }
    body[len] = '\0';
    cursor_t c = {body, body + len};
    bool seen[KEY_SETUP_COUNT] = {false};

    skip_ws(&c);
    if (c.p >= c.end || *c.p != '{') {
        return 400;
    }
    c.p++;
    skip_ws(&c);
    if (c.p < c.end && *c.p == '}') {
        c.p++;
    } else {
        for (;;) {
            char *name = NULL;
            size_t name_len = 0;
            skip_ws(&c);
            if (!parse_string(&c, &name, &name_len)) {
                return 400;
            }
            skip_ws(&c);
            if (c.p >= c.end || *c.p != ':') {
                return 400;
            }
            c.p++;
            skip_ws(&c);
            key_setup_item_t item = {.id = -1};
            if (c.end - c.p >= 4 && memcmp(c.p, "null", 4) == 0) {
                c.p += 4;
                item.clear = true;
            } else if (c.p < c.end && *c.p == '"') {
                char *v = NULL;
                if (!parse_string(&c, &v, &item.len)) {
                    return 400;
                }
                item.value = v;
            } else {
                return 400; /* numbers, booleans, objects, arrays */
            }
            /* Names are checked after the syntax so "json" wins over "name"
             * only for broken bodies; any unknown name refuses the lot. */
            item.id = strlen(name) == name_len ? key_setup_id(name) : -1;
            if (item.id < 0) {
                *why = "name";
                return 400;
            }
            if (seen[item.id]) {
                *why = "duplicate";
                return 400;
            }
            seen[item.id] = true;
            if (!item.clear && !key_setup_value_ok(item.id, item.value, item.len)) {
                *why = "value";
                return 400;
            }
            out->items[out->count++] = item;
            skip_ws(&c);
            if (c.p < c.end && *c.p == ',') {
                c.p++;
                continue;
            }
            if (c.p < c.end && *c.p == '}') {
                c.p++;
                break;
            }
            return 400;
        }
    }
    skip_ws(&c);
    if (c.p != c.end) {
        return 400;
    }
    if (out->count == 0) {
        *why = "empty";
        return 400;
    }
    *why = "";
    return 0;
}

int key_setup_parse(char *body, size_t len, key_setup_req_t *out, const char **why)
{
    const char *dummy;
    if (why == NULL) {
        why = &dummy;
    }
    int st = parse_body(body, len, out, why);
    if (st != 0 && out != NULL) {
        memset(out, 0, sizeof(*out)); /* a refused request applies nothing */
    }
    return st;
}

int key_setup_authorize(const key_setup_auth_t *auth)
{
    if (auth == NULL || !key_setup_source_ok(auth->peer, auth->local)) {
        return 403;
    }
    if (!key_setup_token_eq(auth->got_token, auth->setup_token)) {
        return 401;
    }
    return 0;
}

int key_setup_decide(const key_setup_auth_t *auth, long content_len, char *body,
                     key_setup_req_t *out, const char **why)
{
    const char *dummy;
    if (why == NULL) {
        why = &dummy;
    }
    int st = key_setup_authorize(auth);
    if (st != 0) {
        *why = st == 403 ? "forbidden" : "unauthorized";
        return st;
    }
    if (content_len <= 0 || content_len > KEY_SETUP_BODY_MAX) {
        *why = "size";
        return 400;
    }
    return key_setup_parse(body, (size_t)content_len, out, why);
}

int key_setup_status_json(uint32_t set_bits, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    size_t used = 0;
    for (int i = 0; i < KEY_SETUP_COUNT; i++) {
        int n = snprintf(out + used, cap - used, "%s\"%s\":%s", i == 0 ? "{" : ",", NAMES[i],
                         (set_bits & (1u << i)) ? "true" : "false");
        if (n < 0 || (size_t)n >= cap - used) {
            out[0] = '\0';
            return -1;
        }
        used += (size_t)n;
    }
    if (used + 2 > cap) {
        out[0] = '\0';
        return -1;
    }
    out[used++] = '}';
    out[used] = '\0';
    return (int)used;
}

/* ---- crypto ----------------------------------------------------------- */

void key_setup_wipe(void *p, size_t n)
{
    volatile uint8_t *v = p;
    while (n--) {
        *v++ = 0;
    }
}

#define HMAC_MSG_MAX 128

int key_setup_hmac_sha256(const key_setup_crypto_t *c, const uint8_t *key, size_t key_len,
                          const uint8_t *msg, size_t msg_len, uint8_t out[32])
{
    if (c == NULL || c->sha256 == NULL || key == NULL || out == NULL ||
        (msg == NULL && msg_len != 0) || msg_len > HMAC_MSG_MAX) {
        return -1;
    }
    uint8_t k[64];
    memset(k, 0, sizeof(k));
    if (key_len > sizeof(k)) {
        if (c->sha256(c->ctx, key, key_len, k) != 0) {
            return -1;
        }
    } else {
        memcpy(k, key, key_len);
    }
    uint8_t buf[64 + HMAC_MSG_MAX];
    uint8_t inner[32];
    for (int i = 0; i < 64; i++) {
        buf[i] = k[i] ^ 0x36;
    }
    if (msg_len) {
        memcpy(buf + 64, msg, msg_len);
    }
    int rc = c->sha256(c->ctx, buf, 64 + msg_len, inner);
    if (rc == 0) {
        for (int i = 0; i < 64; i++) {
            buf[i] = k[i] ^ 0x5c;
        }
        memcpy(buf + 64, inner, 32);
        rc = c->sha256(c->ctx, buf, 64 + 32, out);
    }
    key_setup_wipe(k, sizeof(k));
    key_setup_wipe(buf, sizeof(buf));
    key_setup_wipe(inner, sizeof(inner));
    return rc == 0 ? 0 : -1;
}

static const char KDF_LABEL[] = "groky-keystore-v1";

int key_setup_derive_key(const key_setup_crypto_t *c, const uint8_t secret[32],
                         const uint8_t *mac, size_t mac_len, uint8_t out[32])
{
    const size_t ll = sizeof(KDF_LABEL) - 1;
    uint8_t msg[sizeof(KDF_LABEL) - 1 + 16];
    if (secret == NULL || mac == NULL || mac_len == 0 || mac_len > 16) {
        return -1;
    }
    memcpy(msg, KDF_LABEL, ll);
    memcpy(msg + ll, mac, mac_len);
    return key_setup_hmac_sha256(c, secret, 32, msg, ll + mac_len, out);
}

/* AAD = version || name. Names are at most 20 bytes. */
static size_t make_aad(int id, uint8_t aad[32])
{
    const char *name = key_setup_name(id);
    size_t n = strlen(name);
    aad[0] = KEY_SETUP_BLOB_VERSION;
    memcpy(aad + 1, name, n);
    return 1 + n;
}

int key_setup_seal(const key_setup_crypto_t *c, const uint8_t key[32], int id,
                   const uint8_t *in, size_t len, uint8_t *blob, size_t cap, size_t *blob_len)
{
    if (c == NULL || c->gcm_encrypt == NULL || c->random == NULL || key == NULL ||
        key_setup_name(id) == NULL || in == NULL || len == 0 || len > KEY_SETUP_VALUE_MAX ||
        blob == NULL || blob_len == NULL || cap < len + KEY_SETUP_BLOB_OVERHEAD) {
        return -1;
    }
    uint8_t aad[32];
    size_t aad_len = make_aad(id, aad);
    uint8_t *nonce = blob + 1;
    uint8_t *ct = nonce + KEY_SETUP_NONCE_LEN;
    uint8_t *tag = ct + len;
    blob[0] = KEY_SETUP_BLOB_VERSION;
    if (c->random(c->ctx, nonce, KEY_SETUP_NONCE_LEN) != 0) {
        return -1;
    }
    if (c->gcm_encrypt(c->ctx, key, nonce, aad, aad_len, in, len, ct, tag) != 0) {
        key_setup_wipe(blob, len + KEY_SETUP_BLOB_OVERHEAD);
        return -1;
    }
    *blob_len = len + KEY_SETUP_BLOB_OVERHEAD;
    return 0;
}

int key_setup_open(const key_setup_crypto_t *c, const uint8_t key[32], int id,
                   const uint8_t *blob, size_t blob_len, uint8_t *out, size_t cap, size_t *out_len)
{
    if (c == NULL || c->gcm_decrypt == NULL || key == NULL || key_setup_name(id) == NULL ||
        blob == NULL || out == NULL || out_len == NULL ||
        blob_len <= KEY_SETUP_BLOB_OVERHEAD || blob_len > KEY_SETUP_BLOB_MAX) {
        return -1;
    }
    size_t len = blob_len - KEY_SETUP_BLOB_OVERHEAD;
    if (cap < len || blob[0] != KEY_SETUP_BLOB_VERSION) {
        return -1;
    }
    uint8_t aad[32];
    size_t aad_len = make_aad(id, aad);
    const uint8_t *nonce = blob + 1;
    const uint8_t *ct = nonce + KEY_SETUP_NONCE_LEN;
    const uint8_t *tag = ct + len;
    if (c->gcm_decrypt(c->ctx, key, nonce, aad, aad_len, ct, len, tag, out) != 0) {
        key_setup_wipe(out, len);
        return -1;
    }
    *out_len = len;
    return 0;
}

int key_setup_new_token(const key_setup_crypto_t *c, char *out, size_t cap)
{
    static const char HEX[] = "0123456789abcdef";
    uint8_t raw[KEY_SETUP_TOKEN_HEX / 2];
    if (c == NULL || c->random == NULL || out == NULL || cap < KEY_SETUP_TOKEN_HEX + 1) {
        return -1;
    }
    if (c->random(c->ctx, raw, sizeof(raw)) != 0) {
        return -1;
    }
    for (size_t i = 0; i < sizeof(raw); i++) {
        out[2 * i] = HEX[raw[i] >> 4];
        out[2 * i + 1] = HEX[raw[i] & 0x0f];
    }
    out[KEY_SETUP_TOKEN_HEX] = '\0';
    key_setup_wipe(raw, sizeof(raw));
    return 0;
}
