#include "ota_policy.h"

#include <stdio.h>
#include <string.h>

static bool tailnet_ip(uint32_t ip)
{
    return (ip & 0xFFC00000u) == 0x64400000u;
}

static bool ldh(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
}

static bool label_ok(const char *s, size_t n)
{
    if (n == 0 || n > 63 || s[0] == '-' || s[n - 1] == '-') {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (!ldh(s[i])) {
            return false;
        }
    }
    return true;
}

bool ota_tailnet_name_ok(const char *host)
{
    if (host == NULL || host[0] == '\0') {
        return false;
    }
    size_t n = strlen(host);
    if (n >= OTA_HOST_MAX) {
        return false;
    }
    const char *dot = strchr(host, '.');
    if (dot == NULL) {
        return label_ok(host, n);
    }
    static const char suffix[] = ".ts.net";
    size_t sl = sizeof(suffix) - 1;
    if (n <= sl || strcmp(host + n - sl, suffix) != 0) {
        return false;
    }
    const char *p = host;
    const char *end = host + n;
    int labels = 0;
    while (p < end) {
        const char *q = memchr(p, '.', (size_t)(end - p));
        size_t len = q == NULL ? (size_t)(end - p) : (size_t)(q - p);
        if (!label_ok(p, len)) {
            return false;
        }
        labels++;
        p += len + (q == NULL ? 0 : 1);
        if (q != NULL && p == end) {
            return false;
        }
    }
    return labels >= 4;
}

static bool parse_ipv4(const char *s, uint32_t *out)
{
    uint32_t ip = 0;
    int parts = 0;
    const char *p = s;
    while (parts < 4) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        int v = 0;
        int digits = 0;
        const char *start = p;
        while (*p >= '0' && *p <= '9') {
            v = v * 10 + (*p - '0');
            digits++;
            p++;
            if (digits > 3) {
                return false;
            }
        }
        if (v > 255 || (digits > 1 && *start == '0')) {
            return false;
        }
        ip = (ip << 8) | (uint32_t)v;
        parts++;
        if (parts < 4) {
            if (*p != '.') {
                return false;
            }
            p++;
        }
    }
    if (*p != '\0') {
        return false;
    }
    *out = ip;
    return true;
}

static bool all_ip_chars(const char *s)
{
    for (; *s != '\0'; s++) {
        if (!((*s >= '0' && *s <= '9') || *s == '.')) {
            return false;
        }
    }
    return true;
}

ota_url_why_t ota_url_parse(const char *url, ota_url_t *out)
{
    if (out == NULL) {
        return OTA_URL_SCHEME;
    }
    memset(out, 0, sizeof(*out));
    if (url == NULL) {
        return OTA_URL_SCHEME;
    }
    if (strlen(url) >= OTA_URL_MAX) {
        return OTA_URL_LONG;
    }
    const char *p = NULL;
    if (strncmp(url, "https://", 8) == 0) {
        out->https = true;
        p = url + 8;
    } else if (strncmp(url, "http://", 7) == 0) {
        p = url + 7;
    } else {
        return OTA_URL_SCHEME;
    }
    for (const char *c = url; *c != '\0'; c++) {
        unsigned char ch = (unsigned char)*c;
        if (ch <= 0x20 || ch >= 0x7f || ch == '\\' || ch == '#') {
            return OTA_URL_PATH;
        }
    }
    const char *slash = strchr(p, '/');
    if (slash == NULL) {
        return OTA_URL_PATH;
    }
    size_t alen = (size_t)(slash - p);
    if (alen == 0 || alen >= OTA_HOST_MAX + 6) {
        return OTA_URL_HOST;
    }
    char auth[OTA_HOST_MAX + 6];
    memcpy(auth, p, alen);
    auth[alen] = '\0';
    if (strpbrk(auth, "@[]?%") != NULL) {
        return OTA_URL_HOST;
    }
    char *colon = strchr(auth, ':');
    out->port = out->https ? 443 : 80;
    if (colon != NULL) {
        *colon = '\0';
        const char *ps = colon + 1;
        if (*ps == '\0' || strlen(ps) > 5) {
            return OTA_URL_PORT;
        }
        int port = 0;
        for (const char *d = ps; *d != '\0'; d++) {
            if (*d < '0' || *d > '9') {
                return OTA_URL_PORT;
            }
            port = port * 10 + (*d - '0');
        }
        if (port <= 0 || port > 65535) {
            return OTA_URL_PORT;
        }
        out->port = port;
    }
    for (char *c = auth; *c != '\0'; c++) {
        if (*c >= 'A' && *c <= 'Z') {
            *c = (char)(*c - 'A' + 'a');
        }
    }
    if (auth[0] == '\0' || strlen(auth) >= OTA_HOST_MAX) {
        return OTA_URL_HOST;
    }
    if (all_ip_chars(auth)) {
        uint32_t ip = 0;
        if (!parse_ipv4(auth, &ip) || !tailnet_ip(ip)) {
            return OTA_URL_HOST;
        }
        out->host_is_ip = true;
        out->ip = ip;
    } else if (!ota_tailnet_name_ok(auth)) {
        return OTA_URL_HOST;
    }
    memcpy(out->host, auth, strlen(auth) + 1);
    if (strlen(slash) < 2) {
        return OTA_URL_PATH;
    }
    snprintf(out->path, sizeof(out->path), "%s", slash);
    return OTA_URL_OK;
}

const char *ota_url_why_name(ota_url_why_t why)
{
    switch (why) {
    case OTA_URL_OK:
        return "ok";
    case OTA_URL_SCHEME:
        return "scheme";
    case OTA_URL_HOST:
        return "not_tailnet";
    case OTA_URL_PORT:
        return "port";
    case OTA_URL_PATH:
        return "path";
    case OTA_URL_LONG:
        return "long";
    default:
        return "unknown";
    }
}

int ota_url_with_ip(const ota_url_t *u, uint32_t ip, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (u == NULL || !tailnet_ip(ip) || u->path[0] != '/') {
        return -1;
    }
    int n = snprintf(out, cap, "%s://%u.%u.%u.%u:%d%s", u->https ? "https" : "http", (unsigned)(ip >> 24),
                     (unsigned)((ip >> 16) & 255), (unsigned)((ip >> 8) & 255), (unsigned)(ip & 255), u->port,
                     u->path);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

void ota_health_init(ota_health_t *h)
{
    if (h != NULL) {
        h->healthy_since_ms = -1;
    }
}

bool ota_health_ok(const ota_health_in_t *in)
{
    return in != NULL && in->wifi_up && in->http_up && (!in->need_tailnet || in->tailnet_up);
}

int ota_health_fail_reason(const ota_health_in_t *in, char *out, size_t cap)
{
    int n;
    const char *wifi;
    const char *http;
    const char *tailnet;
    const char *sep1;
    const char *sep2;

    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (in == NULL) {
        n = snprintf(out, cap, "unknown");
        return n < 0 || (size_t)n >= cap ? -1 : n;
    }
    if (ota_health_ok(in)) {
        n = snprintf(out, cap, "ok");
        return n < 0 || (size_t)n >= cap ? -1 : n;
    }
    wifi = in->wifi_up ? "" : "wifi";
    http = in->http_up ? "" : "http";
    tailnet = (!in->need_tailnet || in->tailnet_up) ? "" : "tailnet";
    sep1 = (wifi[0] != '\0' && (http[0] != '\0' || tailnet[0] != '\0')) ? "," : "";
    sep2 = (http[0] != '\0' && tailnet[0] != '\0') ? "," : "";
    if (tailnet[0] != '\0' && in->tailnet_gave_up) {
        int attempts = in->tailnet_attempts > 0 ? in->tailnet_attempts : 5;
        n = snprintf(out, cap, "%s%s%s%stailnet gave up after %d attempts", wifi, sep1, http, sep2, attempts);
    } else {
        n = snprintf(out, cap, "%s%s%s%s%s", wifi, sep1, http, sep2, tailnet);
    }
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

ota_health_act_t ota_health_step(ota_health_t *h, const ota_health_in_t *in, int64_t uptime_ms)
{
    if (h == NULL || in == NULL) {
        return OTA_HEALTH_WAIT;
    }
    if (ota_health_ok(in)) {
        if (h->healthy_since_ms < 0) {
            h->healthy_since_ms = uptime_ms;
        }
        if (uptime_ms - h->healthy_since_ms >= OTA_HEALTH_STABLE_MS) {
            return OTA_HEALTH_VALID;
        }
        if (uptime_ms < OTA_HEALTH_DEADLINE_MS + OTA_HEALTH_STABLE_MS) {
            return OTA_HEALTH_WAIT;
        }
    } else {
        h->healthy_since_ms = -1;
    }
    if (uptime_ms >= OTA_HEALTH_DEADLINE_MS) {
        return OTA_HEALTH_ROLLBACK;
    }
    return OTA_HEALTH_WAIT;
}

bool ota_image_fits_slot(size_t n, size_t slot_bytes)
{
    return n > 0 && slot_bytes > 0 && n <= slot_bytes;
}

bool ota_image_size_ok(size_t n)
{
    return ota_image_fits_slot(n, (size_t)OTA_SLOT_BYTES);
}

bool ota_layout_slot_ok(size_t slot_bytes)
{
    return slot_bytes >= (size_t)OTA_SLOT_BYTES;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

bool ota_sha256_hex_parse(const char *hex, uint8_t out[32])
{
    if (hex == NULL || out == NULL || strlen(hex) != OTA_SHA256_HEX_LEN) {
        return false;
    }
    for (int i = 0; i < 32; i++) {
        int hi = hex_nibble(hex[i * 2]);
        int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

void ota_sha256_hex(const uint8_t digest[32], char out[65])
{
    static const char hex[] = "0123456789abcdef";
    int i;

    if (out == NULL) {
        return;
    }
    if (digest == NULL) {
        out[0] = '\0';
        return;
    }
    for (i = 0; i < 32; i++) {
        out[i * 2] = hex[digest[i] >> 4];
        out[i * 2 + 1] = hex[digest[i] & 0x0f];
    }
    out[64] = '\0';
}

bool ota_sha256_eq(const uint8_t a[32], const uint8_t b[32])
{
    if (a == NULL || b == NULL) {
        return false;
    }
    uint8_t diff = 0;
    for (int i = 0; i < 32; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
}

bool ota_auto_apply_text(const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return false;
    }
    if (strcmp(text, "1") == 0 || strcmp(text, "true") == 0 || strcmp(text, "TRUE") == 0 ||
        strcmp(text, "yes") == 0 || strcmp(text, "on") == 0) {
        return true;
    }
    return false;
}

bool ota_image_app_version(const uint8_t *img, size_t n, char *out, size_t cap)
{
    size_t i;
    const uint8_t magic[4] = {0x32, 0x54, 0xcd, 0xab};

    if (out == NULL || cap == 0) {
        return false;
    }
    out[0] = '\0';
    if (img == NULL || n < 80) {
        return false;
    }
    for (i = 0; i + 48 < n && i < 4096; i++) {
        size_t v;
        if (img[i] != magic[0] || img[i + 1] != magic[1] || img[i + 2] != magic[2] || img[i + 3] != magic[3]) {
            continue;
        }
        for (v = 0; v + 1 < cap && v < 32; v++) {
            char c = (char)img[i + 16 + v];
            if (c == '\0') {
                break;
            }
            if (c < 0x20 || c > 0x7e) {
                out[0] = '\0';
                return false;
            }
            out[v] = c;
        }
        out[v] = '\0';
        return out[0] != '\0';
    }
    return false;
}

bool ota_upload_type(const char *content_type)
{
    static const char want[] = "application/octet-stream";
    size_t n = sizeof(want) - 1;
    if (content_type == NULL || strncmp(content_type, want, n) != 0) {
        return false;
    }
    char c = content_type[n];
    return c == '\0' || c == ';' || c == ' ' || c == '\t';
}

const char *ota_image_state_name(ota_image_kind_t kind, bool watching)
{
    switch (kind) {
    case OTA_IMAGE_FACTORY:
        return "factory";
    case OTA_IMAGE_NEW:
        return "new";
    case OTA_IMAGE_PENDING:
        return watching ? "pending_verify" : "pending";
    case OTA_IMAGE_VALID:
        return "valid";
    case OTA_IMAGE_INVALID:
        return "invalid";
    case OTA_IMAGE_ABORTED:
        return "aborted";
    case OTA_IMAGE_UNDEFINED:
        return "undefined";
    case OTA_IMAGE_UNKNOWN:
    default:
        return "unknown";
    }
}

bool ota_image_pending_verify(ota_image_kind_t kind)
{
    return kind == OTA_IMAGE_PENDING;
}
