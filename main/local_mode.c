#include "local_mode.h"

#include <stdio.h>
#include <string.h>

#include "key_setup.h"
#include "ml_dns_name.h"
#include "push_policy.h"
#include "tool_plan.h"
#include "tailnet_login.h"
#include "voice_persona.h"

/* ---- who may call ----------------------------------------------------- */

local_auth_t local_mode_speak_auth(const local_auth_in_t *in)
{
    if (in == NULL) {
        return LOCAL_AUTH_NONE;
    }
    if (in->compiled_ok) {
        return LOCAL_AUTH_COMPILED;
    }
    if (in->stored_ok) {
        return LOCAL_AUTH_STORED;
    }
    /* The setup token is the key-setup credential: only over the tailnet,
     * on the tailnet address, never from the LAN. */
    if (in->setup_ok && key_setup_source_ok(in->peer, in->local)) {
        return LOCAL_AUTH_SETUP;
    }
    return LOCAL_AUTH_NONE;
}

int local_mode_callback_auth(const local_auth_in_t *in, local_auth_t *how)
{
    if (how != NULL) {
        *how = LOCAL_AUTH_NONE;
    }
    if (in == NULL || !key_setup_source_ok(in->peer, in->local)) {
        return 403;
    }
    local_auth_t got = LOCAL_AUTH_NONE;
    if (in->webhook_ok) {
        got = LOCAL_AUTH_WEBHOOK;
    } else if (in->stored_ok) {
        got = LOCAL_AUTH_STORED;
    } else if (in->setup_ok) {
        got = LOCAL_AUTH_SETUP;
    }
    if (got == LOCAL_AUTH_NONE) {
        return 401;
    }
    if (how != NULL) {
        *how = got;
    }
    return 0;
}

local_auth_t local_mode_admin_auth(const local_auth_in_t *in)
{
    if (in == NULL) {
        return LOCAL_AUTH_NONE;
    }
    if (!key_setup_source_ok(in->peer, in->local)) {
        return LOCAL_AUTH_NONE;
    }
    if (in->compiled_ok) {
        return LOCAL_AUTH_COMPILED;
    }
    if (in->setup_ok) {
        return LOCAL_AUTH_SETUP;
    }
    return LOCAL_AUTH_NONE;
}

const char *local_mode_auth_name(local_auth_t how)
{
    switch (how) {
    case LOCAL_AUTH_COMPILED:
        return "compiled token";
    case LOCAL_AUTH_STORED:
        return "stored speak token";
    case LOCAL_AUTH_SETUP:
        return "setup token (tailnet)";
    case LOCAL_AUTH_WEBHOOK:
        return "webhook secret";
    default:
        return "none";
    }
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

bool local_mode_bearer(const char *header, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return false;
    }
    out[0] = '\0';
    if (header == NULL) {
        return false;
    }
    static const char scheme[] = "bearer";
    for (size_t i = 0; i < sizeof(scheme) - 1; i++) {
        if (lower(header[i]) != scheme[i]) {
            return false;
        }
    }
    const char *p = header + sizeof(scheme) - 1;
    if (*p != ' ') {
        return false;
    }
    while (*p == ' ') {
        p++;
    }
    size_t n = strlen(p);
    while (n > 0 && p[n - 1] == ' ') {
        n--;
    }
    if (n == 0 || n >= cap) {
        return false;
    }
    memcpy(out, p, n);
    out[n] = '\0';
    return true;
}

/* ---- settings and routes ---------------------------------------------- */

const char *local_mode_why_name(local_why_t why)
{
    switch (why) {
    case LOCAL_WHY_OK:
        return "ok";
    case LOCAL_WHY_NO_URL:
        return "no_webhook_url";
    case LOCAL_WHY_NO_AUTH:
        return "no_webhook_auth";
    case LOCAL_WHY_NO_TAILNET:
        return "no_tailnet";
    case LOCAL_WHY_NO_KEY:
        return "no_xai_key";
    default:
        return "unknown";
    }
}

local_route_t local_mode_grokbot_route(bool url_set, bool auth_set, uint32_t tailnet_ip, local_why_t *why)
{
    local_why_t w = LOCAL_WHY_OK;
    if (!url_set) {
        w = LOCAL_WHY_NO_URL;
    } else if (!auth_set) {
        w = LOCAL_WHY_NO_AUTH;
    } else if (!tailnet_ipv4_is_tailnet(tailnet_ip)) {
        w = LOCAL_WHY_NO_TAILNET;
    }
    if (why != NULL) {
        *why = w;
    }
    return w == LOCAL_WHY_OK ? LOCAL_ROUTE_DIRECT : LOCAL_ROUTE_NONE;
}

local_route_t local_mode_voice_route(bool key_set, local_why_t *why)
{
    local_why_t w = !key_set ? LOCAL_WHY_NO_KEY : LOCAL_WHY_OK;
    if (why != NULL) {
        *why = w;
    }
    return w == LOCAL_WHY_OK ? LOCAL_ROUTE_DIRECT : LOCAL_ROUTE_NONE;
}

/* ---- PUT /v1/local ---------------------------------------------------- */

typedef struct {
    const char *p;
    const char *end;
} cur_t;

static void skip_ws(cur_t *c)
{
    while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' || *c->p == '\n' || *c->p == '\r')) {
        c->p++;
    }
}

static bool eat(cur_t *c, char ch)
{
    skip_ws(c);
    if (c->p < c->end && *c->p == ch) {
        c->p++;
        return true;
    }
    return false;
}

static bool eat_word(cur_t *c, const char *w)
{
    size_t n = strlen(w);
    if ((size_t)(c->end - c->p) >= n && memcmp(c->p, w, n) == 0) {
        c->p += n;
        return true;
    }
    return false;
}

/* A plain JSON string with no escapes (names and action tags are plain
 * ASCII words). Escapes or control characters refuse the request. */
static bool read_plain_string(cur_t *c, char *out, size_t cap)
{
    skip_ws(c);
    if (c->p >= c->end || *c->p != '"') {
        return false;
    }
    c->p++;
    size_t n = 0;
    while (c->p < c->end && *c->p != '"') {
        unsigned char ch = (unsigned char)*c->p;
        if (ch < 0x20 || ch >= 0x7f || ch == '\\' || n + 1 >= cap) {
            return false;
        }
        out[n++] = (char)ch;
        c->p++;
    }
    if (c->p >= c->end) {
        return false;
    }
    c->p++;
    out[n] = '\0';
    return true;
}

/* 1 true, 0 false, -1 not a boolean. */
static int read_bool(cur_t *c)
{
    skip_ws(c);
    if (eat_word(c, "true")) {
        return 1;
    }
    if (eat_word(c, "false")) {
        return 0;
    }
    return -1;
}

static int parse_inner(const char *body, size_t len, local_mode_req_t *out, const char **why)
{
    const char *dummy;
    if (why == NULL) {
        why = &dummy;
    }
    *why = "json";
    if (out == NULL) {
        return 400;
    }
    memset(out, 0, sizeof(*out));
    if (body == NULL || len == 0 || len > LOCAL_BODY_MAX) {
        return 400;
    }
    cur_t c = {body, body + len};
    if (!eat(&c, '{')) {
        return 400;
    }
    bool seen_action = false;
    int fields = 0;
    if (!eat(&c, '}')) {
        while (true) {
            char name[24];
            if (!read_plain_string(&c, name, sizeof(name))) {
                *why = "json";
                return 400;
            }
            if (!eat(&c, ':')) {
                return 400;
            }
            bool *has = NULL;
            bool *val = NULL;
            if (strcmp(name, "notes_local") == 0) {
                has = &out->has_notes_local;
                val = &out->notes_local;
            } else if (strcmp(name, "quiet_hours") == 0) {
                has = &out->has_quiet_hours;
                val = &out->quiet_hours;
            }
            if (has != NULL) {
                if (*has) {
                    *why = "duplicate";
                    return 400;
                }
                int v = read_bool(&c);
                if (v < 0) {
                    *why = "value";
                    return 400;
                }
                *has = true;
                *val = v == 1;
            } else if (strcmp(name, "quiet_start") == 0 || strcmp(name, "quiet_end") == 0) {
                bool start = strcmp(name, "quiet_start") == 0;
                bool *seen = start ? &out->has_quiet_start : &out->has_quiet_end;
                int *mins = start ? &out->quiet_start_min : &out->quiet_end_min;
                if (*seen) {
                    *why = "duplicate";
                    return 400;
                }
                char hhmm[8];
                if (!read_plain_string(&c, hhmm, sizeof(hhmm)) || !push_hhmm_parse(hhmm, mins)) {
                    *why = "value";
                    return 400;
                }
                *seen = true;
            } else if (strcmp(name, "action") == 0) {
                if (seen_action) {
                    *why = "duplicate";
                    return 400;
                }
                char act[24];
                if (!read_plain_string(&c, act, sizeof(act))) {
                    *why = "value";
                    return 400;
                }
                if (strcmp(act, "grokbot_test") == 0) {
                    out->action = LOCAL_ACTION_GROKBOT_TEST;
                } else if (strcmp(act, "voice_test") == 0) {
                    out->action = LOCAL_ACTION_VOICE_TEST;
                } else {
                    *why = "value";
                    return 400;
                }
                seen_action = true;
            } else {
                *why = "name";
                return 400;
            }
            fields++;
            if (eat(&c, ',')) {
                continue;
            }
            if (eat(&c, '}')) {
                break;
            }
            *why = "json";
            return 400;
        }
    }
    skip_ws(&c);
    if (c.p != c.end) {
        *why = "json";
        return 400;
    }
    if (fields == 0) {
        *why = "empty";
        return 400;
    }
    *why = "ok";
    return 0;
}

int local_mode_parse(const char *body, size_t len, local_mode_req_t *out, const char **why)
{
    int st = parse_inner(body, len, out, why);
    if (st != 0 && out != NULL) {
        memset(out, 0, sizeof(*out)); /* a refused request applies nothing */
    }
    return st;
}

static const char *b(bool v)
{
    return v ? "true" : "false";
}

int local_mode_status_json(const local_mode_status_t *st, char *out, size_t cap)
{
    if (st == NULL || out == NULL || cap == 0) {
        return -1;
    }
    char keys[200];
    if (key_setup_status_json(st->key_bits, keys, sizeof(keys)) < 0) {
        return -1;
    }
    char ip[16] = "";
    if (st->tailnet_ip != 0) {
        tailnet_ip_str(st->tailnet_ip, ip, sizeof(ip));
    }
    /* LDH labels and dots only once checked, so it needs no escaping. */
    char name[LOCAL_TAILNET_NAME_MAX];
    if (!ml_dns_name_normalize(st->tailnet_name, name, sizeof(name))) {
        name[0] = '\0';
    }
    const char *vt = st->voice_test != NULL ? st->voice_test : "idle";
    char qs[8] = "";
    char qe[8] = "";
    (void)push_hhmm_format(st->quiet_start_min, qs, sizeof(qs));
    (void)push_hhmm_format(st->quiet_end_min, qe, sizeof(qe));
    const char *ota = st->ota_image != NULL ? st->ota_image : "unknown";
    int n = snprintf(out, cap,
                     "{\"notes_local\":%s,"
                     "\"grokbot_route\":\"%s\",\"grokbot_why\":\"%s\","
                     "\"voice_route\":\"%s\",\"voice_why\":\"%s\","
                     "\"tailnet_ip\":\"%s\",\"tailnet_name\":\"%s\",\"compiled_speak_token\":%s,"
                     "\"keys\":%s,"
                     "\"grokbot_test_status\":%d,"
                     "\"voice_test\":{\"state\":\"%s\",\"deltas\":%u,\"bytes\":%u},"
                     "\"quiet_hours\":{\"on\":%s,\"start\":\"%s\",\"end\":\"%s\",\"now\":%s},"
                     "\"pushes_waiting\":%d,\"ota_image\":\"%s\"}",
                     b(st->settings.notes_local),
                     st->grokbot_route == LOCAL_ROUTE_DIRECT ? "direct" : "none",
                     local_mode_why_name(st->grokbot_why),
                     st->voice_route == LOCAL_ROUTE_DIRECT ? "direct" : "none",
                     local_mode_why_name(st->voice_why), ip, name, b(st->compiled_speak_token), keys,
                     st->grokbot_test_status, vt, st->voice_test_deltas, st->voice_test_bytes, b(st->quiet_on), qs,
                     qe, b(st->quiet_now), st->pushes_waiting, ota);
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

/* ---- Grok Bot webhook ------------------------------------------------- */

int local_mode_callback_url(uint32_t ip, int port, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (ip == 0 || port <= 0 || port > 65535) {
        return -1;
    }
    char ips[16];
    tailnet_ip_str(ip, ips, sizeof(ips));
    int n = port == 80 ? snprintf(out, cap, "http://%s%s", ips, LOCAL_CALLBACK_PATH)
                       : snprintf(out, cap, "http://%s:%d%s", ips, port, LOCAL_CALLBACK_PATH);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

int local_mode_callback_url_for(const char *dns_name, uint32_t ip, int port, char *out, size_t cap,
                                bool *by_name)
{
    if (by_name != NULL) {
        *by_name = false;
    }
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    char name[LOCAL_TAILNET_NAME_MAX];
    if (!ml_dns_name_normalize(dns_name, name, sizeof(name))) {
        return local_mode_callback_url(ip, port, out, cap); /* no usable name: the IP, as before */
    }
    if (port <= 0 || port > 65535) {
        return -1;
    }
    int n = port == 80 ? snprintf(out, cap, "http://%s%s", name, LOCAL_CALLBACK_PATH)
                       : snprintf(out, cap, "http://%s:%d%s", name, port, LOCAL_CALLBACK_PATH);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    if (by_name != NULL) {
        *by_name = true;
    }
    return n;
}

static bool put_str(char *out, size_t cap, size_t *n, const char *s)
{
    size_t l = strlen(s);
    if (*n + l >= cap) {
        return false;
    }
    memcpy(out + *n, s, l);
    *n += l;
    out[*n] = '\0';
    return true;
}

static bool put_json_str(char *out, size_t cap, size_t *n, const char *s)
{
    if (!put_str(out, cap, n, "\"")) {
        return false;
    }
    int w = tool_json_escape(s, out + *n, cap - *n);
    if (w < 0) {
        return false;
    }
    *n += (size_t)w;
    return put_str(out, cap, n, "\"");
}

int local_mode_grokbot_body(const char *request_id, const char *text, const char *callback_url, char *out,
                            size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (request_id == NULL || text == NULL || callback_url == NULL || text[0] == '\0' ||
        callback_url[0] == '\0') {
        return -1;
    }
    size_t n = 0;
    bool ok = put_str(out, cap, &n, "{\"request_id\":") && put_json_str(out, cap, &n, request_id) &&
              put_str(out, cap, &n, ",\"text\":") && put_json_str(out, cap, &n, text) &&
              put_str(out, cap, &n, ",\"context\":{\"source\":\"groky\"},\"callback_url\":") &&
              put_json_str(out, cap, &n, callback_url) && put_str(out, cap, &n, "}");
    if (!ok) {
        out[0] = '\0';
        return -1;
    }
    return (int)n;
}

int local_mode_grokbot_body_ctx(const char *request_id, const char *text, const char *callback_url,
                                const local_grokbot_ctx_t *ctx, char *out, size_t cap)
{
    if (ctx == NULL) {
        return local_mode_grokbot_body(request_id, text, callback_url, out, cap);
    }
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    bool followup = ctx->kind != NULL && ctx->kind[0] != '\0';
    if (request_id == NULL || text == NULL || callback_url == NULL || callback_url[0] == '\0' ||
        (text[0] == '\0' && !followup)) {
        return -1;
    }
    const char *hist = ctx->history_json;
    bool hist_ok = hist != NULL && hist[0] == '[' && hist[strlen(hist) - 1] == ']';
    size_t n = 0;
    bool ok = put_str(out, cap, &n, "{\"request_id\":") && put_json_str(out, cap, &n, request_id) &&
              put_str(out, cap, &n, ",\"text\":") && put_json_str(out, cap, &n, text);
    if (ok && followup) {
        ok = put_str(out, cap, &n, ",\"kind\":") && put_json_str(out, cap, &n, ctx->kind);
    }
    if (ok && ctx->status != NULL && ctx->status[0] != '\0') {
        ok = put_str(out, cap, &n, ",\"status\":") && put_json_str(out, cap, &n, ctx->status);
    }
    ok = ok && put_str(out, cap, &n, ",\"context\":{\"source\":\"groky\"");
    if (ok && ctx->device != NULL && ctx->device[0] != '\0') {
        ok = put_str(out, cap, &n, ",\"device\":") && put_json_str(out, cap, &n, ctx->device);
    }
    if (ok && ctx->transcript != NULL && ctx->transcript[0] != '\0') {
        ok = put_str(out, cap, &n, ",\"transcript\":") && put_json_str(out, cap, &n, ctx->transcript);
    }
    if (ok && hist_ok) {
        ok = put_str(out, cap, &n, ",\"history\":") && put_str(out, cap, &n, hist);
    }
    ok = ok && put_str(out, cap, &n, "},\"callback_url\":") && put_json_str(out, cap, &n, callback_url) &&
         put_str(out, cap, &n, "}");
    if (!ok) {
        out[0] = '\0';
        return -1;
    }
    return (int)n;
}

#define ASK_ACK VOICE_PERSONA_ASK_ACK

int local_mode_ask_ack(const char *request_id, int webhook_status, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (request_id == NULL || webhook_status < 200 || webhook_status >= 300) {
        return -1;
    }
    size_t n = 0;
    bool ok = put_str(out, cap, &n, "{\"request_id\":") && put_json_str(out, cap, &n, request_id) &&
              put_str(out, cap, &n, ",\"status\":\"pending\",\"function_call_output\":\"") &&
              put_str(out, cap, &n, ASK_ACK) && put_str(out, cap, &n, "\"}");
    if (!ok) {
        out[0] = '\0';
        return -1;
    }
    return (int)n;
}

int local_mode_sig_header(const uint8_t mac[32], char *out, size_t cap)
{
    static const char hex[] = "0123456789abcdef";
    if (mac == NULL || out == NULL || cap < 7 + 64 + 1) {
        return -1;
    }
    memcpy(out, "sha256=", 7);
    for (int i = 0; i < 32; i++) {
        out[7 + i * 2] = hex[mac[i] >> 4];
        out[7 + i * 2 + 1] = hex[mac[i] & 15];
    }
    out[71] = '\0';
    return 71;
}

#define SAY_PREFIX "GROKY_SAY:"
#define SAY_FAILED VOICE_PERSONA_CALLBACK_FAILED

bool local_mode_callback_line(const char *text, const char *status, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return false;
    }
    out[0] = '\0';
    const char *t = text != NULL ? text : "";
    while (*t == ' ' || *t == '\n' || *t == '\r' || *t == '\t') {
        t++;
    }
    if (*t == '\0') {
        bool fine = status == NULL || status[0] == '\0' || strcmp(status, "ok") == 0 ||
                    strcmp(status, "done") == 0;
        if (fine) {
            return false;
        }
        snprintf(out, cap, "%s", SAY_FAILED);
        return true;
    }
    int n = strncmp(t, SAY_PREFIX, strlen(SAY_PREFIX)) == 0 ? snprintf(out, cap, "%s", t)
                                                             : snprintf(out, cap, SAY_PREFIX " %s", t);
    /* A long answer is clipped (the voice path clips at its own limit too). */
    return n > 0;
}

/* ---- direct xAI voice ------------------------------------------------- */

int local_mode_xai_ws_url(const char *model, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (model == NULL || model[0] == '\0') {
        return -1;
    }
    for (const char *p = model; *p != '\0'; p++) {
        char c = *p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
                  c == '_' || c == '-';
        if (!ok) {
            return -1;
        }
    }
    int n = snprintf(out, cap, "wss://api.grok.com/v1/realtime?model=%s", model);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}
