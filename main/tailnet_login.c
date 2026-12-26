#include "tailnet_login.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

const char *tailnet_phase_name(tailnet_phase_t phase)
{
    switch (phase) {
    case TAILNET_OFF:
        return "off";
    case TAILNET_STARTING:
        return "starting";
    case TAILNET_REGISTERING:
        return "registering";
    case TAILNET_NEEDS_LOGIN:
        return "login needed";
    case TAILNET_CONNECTED:
        return "connected";
    case TAILNET_RECONNECTING:
        return "reconnecting";
    case TAILNET_AUTH_FAILED:
        return "login rejected";
    case TAILNET_ERROR:
        return "error";
    }
    return "unknown";
}

bool tailnet_url_ok(const char *url)
{
    static const char prefix[] = "https://";
    if (url == NULL) {
        return false;
    }
    size_t n = strnlen(url, TAILNET_URL_MAX);
    if (n < TAILNET_URL_MIN || n >= TAILNET_URL_MAX) {
        return false;
    }
    if (strncmp(url, prefix, sizeof(prefix) - 1) != 0) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)url[i];
        if (c <= 0x20 || c >= 0x7f) {
            return false;
        }
        if (c == '"' || c == '\'' || c == '<' || c == '>' || c == '\\' || c == '`') {
            return false;
        }
    }
    /* A host must follow the scheme. */
    char first = url[sizeof(prefix) - 1];
    return first != '/' && first != '?' && first != '#' && first != '@' && first != ':';
}

bool tailnet_show_url(tailnet_phase_t phase, const char *url)
{
    return phase == TAILNET_NEEDS_LOGIN && tailnet_url_ok(url);
}

int tailnet_html_escape(const char *in, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (in == NULL) {
        return 0;
    }
    size_t o = 0;
    for (const char *p = in; *p != '\0'; p++) {
        const char *rep = NULL;
        switch (*p) {
        case '&':
            rep = "&amp;";
            break;
        case '<':
            rep = "&lt;";
            break;
        case '>':
            rep = "&gt;";
            break;
        case '"':
            rep = "&quot;";
            break;
        case '\'':
            rep = "&#39;";
            break;
        default:
            break;
        }
        size_t len = rep != NULL ? strlen(rep) : 1;
        if (o + len >= cap) {
            out[0] = '\0';
            return -1;
        }
        if (rep != NULL) {
            memcpy(out + o, rep, len);
        } else {
            out[o] = *p;
        }
        o += len;
    }
    out[o] = '\0';
    return (int)o;
}

void tailnet_ip_str(uint32_t ip, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    snprintf(out, cap, "%u.%u.%u.%u", (unsigned)((ip >> 24) & 0xff), (unsigned)((ip >> 16) & 0xff),
             (unsigned)((ip >> 8) & 0xff), (unsigned)(ip & 0xff));
}

int tailnet_status_line(tailnet_phase_t phase, uint32_t ip, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    int n;
    if (phase == TAILNET_CONNECTED && ip != 0) {
        char ips[16];
        tailnet_ip_str(ip, ips, sizeof(ips));
        n = snprintf(out, cap, "Tailscale: connected %s", ips);
    } else {
        n = snprintf(out, cap, "Tailscale: %s", tailnet_phase_name(phase));
    }
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

/* ---- LAN check -------------------------------------------------------- */

bool tailnet_ipv4_is_private(uint32_t ip)
{
    return (ip & 0xFF000000u) == 0x0A000000u      /* 10.0.0.0/8 */
        || (ip & 0xFFF00000u) == 0xAC100000u      /* 172.16.0.0/12 */
        || (ip & 0xFFFF0000u) == 0xC0A80000u;     /* 192.168.0.0/16 */
}

bool tailnet_ipv4_is_tailnet(uint32_t ip)
{
    return (ip & 0xFFC00000u) == 0x64400000u;     /* 100.64.0.0/10 */
}

bool tailnet_ipv4_from_mapped(const uint8_t v6[16], uint32_t *out)
{
    if (v6 == NULL || out == NULL) {
        return false;
    }
    for (int i = 0; i < 10; i++) {
        if (v6[i] != 0) {
            return false;
        }
    }
    if (v6[10] != 0xff || v6[11] != 0xff) {
        return false;
    }
    *out = ((uint32_t)v6[12] << 24) | ((uint32_t)v6[13] << 16) | ((uint32_t)v6[14] << 8) | v6[15];
    return true;
}

bool tailnet_lan_client_ok(uint32_t peer, uint32_t local, uint32_t sta_ip)
{
    if (sta_ip == 0 || local != sta_ip) {
        return false;
    }
    if (tailnet_ipv4_is_tailnet(peer) || tailnet_ipv4_is_tailnet(local)) {
        return false;
    }
    return tailnet_ipv4_is_private(peer) && tailnet_ipv4_is_private(sta_ip);
}

/* ---- page ------------------------------------------------------------- */

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    bool overflow;
} page_t;

static void put(page_t *p, const char *fmt, ...)
{
    if (p->overflow) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(p->buf + p->len, p->cap - p->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= p->cap - p->len) {
        p->overflow = true;
        return;
    }
    p->len += (size_t)n;
}

int tailnet_page_html(const tailnet_view_t *view, char *out, size_t cap)
{
    if (view == NULL || out == NULL || cap == 0) {
        return -1;
    }
    page_t p = {.buf = out, .cap = cap};
    bool connected = view->phase == TAILNET_CONNECTED;
    put(&p, "<!doctype html><html><head><meta charset=\"utf-8\">"
            "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">");
    if (!connected) {
        /* Follow the login live: the page changes once it completes. */
        put(&p, "<meta http-equiv=\"refresh\" content=\"10\">");
    }
    put(&p, "<title>Groky Tailscale</title></head>"
            "<body style=\"font-family:sans-serif;max-width:34em;margin:2em auto;padding:0 1em\">"
            "<h1>Groky on Tailscale</h1>"
            "<p>Status: <b>%s</b></p>",
        tailnet_phase_name(view->phase));
    if (connected && view->ip != 0) {
        char ips[16];
        tailnet_ip_str(view->ip, ips, sizeof(ips));
        put(&p, "<p>Tailnet IP: <b>%s</b></p>", ips);
    }
    if (tailnet_show_url(view->phase, view->url)) {
        char esc[TAILNET_URL_MAX * 6];
        if (tailnet_html_escape(view->url, esc, sizeof(esc)) < 0) {
            return -1;
        }
        put(&p, "<p>Open this link and log in to add Groky to your tailnet:</p>"
                "<p style=\"word-break:break-all\"><a href=\"%s\" rel=\"noreferrer\">%s</a></p>"
                "<p>You can also scan the QR code on Groky's screen.</p>",
            esc, esc);
    } else if (view->phase == TAILNET_NEEDS_LOGIN) {
        put(&p, "<p>Waiting for a login link from Tailscale...</p>");
    } else if (view->phase == TAILNET_AUTH_FAILED) {
        put(&p, "<p>Tailscale rejected this device. Check the admin console.</p>");
    }
    if (view->note != NULL && view->note[0] != '\0') {
        char esc[256];
        if (tailnet_html_escape(view->note, esc, sizeof(esc)) >= 0) {
            put(&p, "<p>%s</p>", esc);
        }
    }
    put(&p, "</body></html>\n");
    if (p.overflow) {
        out[0] = '\0';
        return -1;
    }
    return (int)p.len;
}

/* ---- QR policy -------------------------------------------------------- */

void tailnet_qr_init(tailnet_qr_t *qr)
{
    if (qr != NULL) {
        memset(qr, 0, sizeof(*qr));
    }
}

bool tailnet_qr_update(tailnet_qr_t *qr, tailnet_phase_t phase, const char *url, int64_t now_ms)
{
    if (qr == NULL) {
        return false;
    }
    if (!tailnet_show_url(phase, url)) {
        /* Login done (or not pending): forget, so the next login shows again. */
        tailnet_qr_init(qr);
        return false;
    }
    if (strcmp(qr->url, url) != 0) {
        snprintf(qr->url, sizeof(qr->url), "%s", url);
        qr->since_ms = now_ms;
        qr->dismissed = false;
    }
    if (qr->dismissed) {
        return false;
    }
    return now_ms - qr->since_ms < TAILNET_QR_TIMEOUT_MS;
}

void tailnet_qr_dismiss(tailnet_qr_t *qr)
{
    if (qr != NULL) {
        qr->dismissed = true;
    }
}

bool tailnet_mem_can_start(size_t internal_free, size_t internal_largest)
{
    return internal_free >= TAILNET_START_MIN_FREE && internal_largest >= TAILNET_START_MIN_LARGEST;
}
