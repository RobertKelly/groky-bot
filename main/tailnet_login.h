#pragma once

/* Tailnet (MicroLink): the pure parts of the interactive login.
 *
 * No ESP-IDF, LVGL or MicroLink headers here, so tests/test_tailnet_login.c
 * builds it with plain gcc. tailnet.c maps MicroLink's state onto
 * tailnet_phase_t; speak_server.c and tailnet_ui.c only ever see the
 * phase, the tailnet IP and (while a login is pending) the login URL. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* MICROLINK_AUTH_URL_MAX: the longest URL plus its NUL. */
#define TAILNET_URL_MAX 256
/* "https://" plus a host of at least "a.bc". */
#define TAILNET_URL_MIN 12

/* The QR leaves the glass after this long even if nobody taps it. A new
 * login URL brings it back; GET /tailscale keeps working meanwhile. */
#define TAILNET_QR_TIMEOUT_MS (10 * 60 * 1000)

/* MicroLink's four tasks take 42 KiB of internal stack (8 + 14 + 12 + 8).
 * Start only with that much plus a margin free, and a block big enough for
 * the largest (14 KiB) stack. */
#define TAILNET_START_MIN_FREE (64u * 1024u)
#define TAILNET_START_MIN_LARGEST (16u * 1024u)

typedef enum {
    TAILNET_OFF = 0,        /* not started: no Wi-Fi yet, low memory, or failed */
    TAILNET_STARTING,       /* MicroLink idle, waiting for Wi-Fi or connecting */
    TAILNET_REGISTERING,    /* talking to the control plane */
    TAILNET_NEEDS_LOGIN,    /* waiting for someone to open the login URL */
    TAILNET_CONNECTED,
    TAILNET_RECONNECTING,
    TAILNET_AUTH_FAILED,    /* the control plane rejected the node */
    TAILNET_ERROR,
} tailnet_phase_t;

/* Short lower-case name for logs, the page and the settings line. */
const char *tailnet_phase_name(tailnet_phase_t phase);

/* A login URL we are willing to show: https://, TAILNET_URL_MIN..
 * TAILNET_URL_MAX-1 bytes, printable ASCII without space, quotes, angle
 * brackets, backslash or backtick. */
bool tailnet_url_ok(const char *url);

/* The URL is shown (page, QR, serial) only while a login is pending. */
bool tailnet_show_url(tailnet_phase_t phase, const char *url);

/* HTML-escape & < > " ' into out. Returns the escaped length, or -1 if it
 * does not fit (out is then an empty string when cap > 0). */
int tailnet_html_escape(const char *in, char *out, size_t cap);

/* "a.b.c.d" from a host-order IPv4 address; out holds at least 16 bytes. */
void tailnet_ip_str(uint32_t ip, char *out, size_t cap);

/* "Tailscale: connected 100.x.y.z", "Tailscale: login needed", ... */
int tailnet_status_line(tailnet_phase_t phase, uint32_t ip, char *out, size_t cap);

/* ---- LAN-only access to GET /tailscale (host-order IPv4) ------------- */

bool tailnet_ipv4_is_private(uint32_t ip); /* 10/8, 172.16/12, 192.168/16 */
bool tailnet_ipv4_is_tailnet(uint32_t ip); /* 100.64/10 (CGNAT, Tailscale) */
/* An IPv4-mapped IPv6 address (::ffff:a.b.c.d) to host-order IPv4. */
bool tailnet_ipv4_from_mapped(const uint8_t v6[16], uint32_t *out);
/* Answer only a private-LAN client that reached the station's own address:
 * peer RFC 1918, local == sta_ip, sta_ip a private address. Anything over
 * the tailnet (100.64/10 on either end) is refused. */
bool tailnet_lan_client_ok(uint32_t peer, uint32_t local, uint32_t sta_ip);

/* ---- GET /tailscale page --------------------------------------------- */

typedef struct {
    tailnet_phase_t phase;
    uint32_t ip;        /* tailnet IP, host order, 0 if none */
    const char *url;    /* login URL or NULL; shown only while pending */
    const char *note;   /* optional plain-text note (escaped), e.g. why it is off */
} tailnet_view_t;

/* Whole HTML page into out. Returns its length, or -1 if cap is too small. */
int tailnet_page_html(const tailnet_view_t *view, char *out, size_t cap);

/* ---- QR on the glass -------------------------------------------------- */

typedef struct {
    char url[TAILNET_URL_MAX]; /* the URL the QR was last decided for */
    int64_t since_ms;          /* when that URL first appeared */
    bool dismissed;            /* tapped away (for this URL) */
} tailnet_qr_t;

void tailnet_qr_init(tailnet_qr_t *qr);
/* Feed the current phase and URL; true while the QR should be on screen:
 * login pending, URL valid, not dismissed and not timed out. A different
 * URL starts over (shown again, new timeout). */
bool tailnet_qr_update(tailnet_qr_t *qr, tailnet_phase_t phase, const char *url, int64_t now_ms);
/* A tap on the QR: hidden until the URL changes. */
void tailnet_qr_dismiss(tailnet_qr_t *qr);

/* ---- memory gate ------------------------------------------------------ */

bool tailnet_mem_can_start(size_t internal_free, size_t internal_largest);
