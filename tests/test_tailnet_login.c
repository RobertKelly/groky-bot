/* Host test for main/tailnet_login.c (tailnet: login URL, page,
 * LAN-only check, QR policy, memory gate).
 * gcc -Wall -Werror -Wextra -I main tests/test_tailnet_login.c main/tailnet_login.c */
#include "tailnet_login.h"

#include <stdio.h>
#include <string.h>

static int g_fail;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: FAIL %s\n", __FILE__, __LINE__, #cond); \
            g_fail++;                                                  \
        }                                                              \
    } while (0)

#define IP4(a, b, c, d) (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

/* A made-up login link shaped like the control plane's. */
static const char *URL = "https://login.example.com/a/0123456789abcdef";

static void test_url_ok(void)
{
    CHECK(tailnet_url_ok(URL));
    CHECK(tailnet_url_ok("https://a.bc"));
    CHECK(tailnet_url_ok("https://login.example.com/a/x?y=1&z=2"));
    CHECK(!tailnet_url_ok(NULL));
    CHECK(!tailnet_url_ok(""));
    CHECK(!tailnet_url_ok("http://login.example.com/a/1234"));
    CHECK(!tailnet_url_ok("HTTPS://login.example.com/a/1234"));
    CHECK(!tailnet_url_ok("javascript:alert(1)//aaaaaaa"));
    CHECK(!tailnet_url_ok("ftp://login.example.com/a/1234"));
    CHECK(!tailnet_url_ok("https://"));
    CHECK(!tailnet_url_ok("https://a.b"));            /* under TAILNET_URL_MIN */
    CHECK(!tailnet_url_ok("https:///path/only/x"));
    CHECK(!tailnet_url_ok("https://@evil.example/x"));
    CHECK(!tailnet_url_ok("https://login.example.com/a b"));
    CHECK(!tailnet_url_ok("https://login.example.com/\"onx=1"));
    CHECK(!tailnet_url_ok("https://login.example.com/'x"));
    CHECK(!tailnet_url_ok("https://login.example.com/<script>"));
    CHECK(!tailnet_url_ok("https://login.example.com/a\\b"));
    CHECK(!tailnet_url_ok("https://login.example.com/`x`"));
    CHECK(!tailnet_url_ok("https://login.example.com/\x01"));
    CHECK(!tailnet_url_ok("https://login.example.com/\xc3\xa9"));
    CHECK(!tailnet_url_ok("https://login.example.com/a\nb"));

    /* Length bounds: 255 bytes is the longest MicroLink can hand over. */
    char buf[TAILNET_URL_MAX + 8];
    strcpy(buf, "https://h.example/");
    size_t n = strlen(buf);
    memset(buf + n, 'a', TAILNET_URL_MAX - 1 - n);
    buf[TAILNET_URL_MAX - 1] = '\0';
    CHECK(strlen(buf) == TAILNET_URL_MAX - 1);
    CHECK(tailnet_url_ok(buf));
    memset(buf + n, 'a', TAILNET_URL_MAX - n);
    buf[TAILNET_URL_MAX] = '\0';
    CHECK(strlen(buf) == TAILNET_URL_MAX);
    CHECK(!tailnet_url_ok(buf));
}

static void test_show_url_only_while_pending(void)
{
    CHECK(tailnet_show_url(TAILNET_NEEDS_LOGIN, URL));
    CHECK(!tailnet_show_url(TAILNET_NEEDS_LOGIN, NULL));
    CHECK(!tailnet_show_url(TAILNET_NEEDS_LOGIN, "http://x.example/a"));
    const tailnet_phase_t others[] = {TAILNET_OFF, TAILNET_STARTING, TAILNET_REGISTERING, TAILNET_CONNECTED,
                                      TAILNET_RECONNECTING, TAILNET_AUTH_FAILED, TAILNET_ERROR};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        CHECK(!tailnet_show_url(others[i], URL));
    }
}

static void test_escape(void)
{
    char out[128];
    CHECK(tailnet_html_escape("a&b<c>d\"e'f", out, sizeof(out)) == (int)strlen(out));
    CHECK(strcmp(out, "a&amp;b&lt;c&gt;d&quot;e&#39;f") == 0);
    CHECK(tailnet_html_escape("", out, sizeof(out)) == 0 && out[0] == '\0');
    CHECK(tailnet_html_escape(NULL, out, sizeof(out)) == 0 && out[0] == '\0');
    /* Exactly fits: "&amp;" + NUL = 6. */
    CHECK(tailnet_html_escape("&", out, 6) == 5 && strcmp(out, "&amp;") == 0);
    CHECK(tailnet_html_escape("&", out, 5) == -1 && out[0] == '\0');
    CHECK(tailnet_html_escape("abc", out, 3) == -1 && out[0] == '\0');
    CHECK(tailnet_html_escape("abc", NULL, 0) == -1);
}

static void test_status_line(void)
{
    char line[64];
    CHECK(tailnet_status_line(TAILNET_CONNECTED, IP4(100, 101, 102, 103), line, sizeof(line)) > 0);
    CHECK(strcmp(line, "Tailscale: connected 100.101.102.103") == 0);
    CHECK(tailnet_status_line(TAILNET_NEEDS_LOGIN, 0, line, sizeof(line)) > 0);
    CHECK(strcmp(line, "Tailscale: login needed") == 0);
    CHECK(tailnet_status_line(TAILNET_OFF, 0, line, sizeof(line)) > 0);
    CHECK(strcmp(line, "Tailscale: off") == 0);
    CHECK(tailnet_status_line(TAILNET_CONNECTED, 0, line, sizeof(line)) > 0);
    CHECK(strcmp(line, "Tailscale: connected") == 0);
    CHECK(tailnet_status_line(TAILNET_CONNECTED, IP4(100, 101, 102, 103), line, 10) == -1);
    char ip[16];
    tailnet_ip_str(IP4(255, 255, 255, 255), ip, sizeof(ip));
    CHECK(strcmp(ip, "255.255.255.255") == 0);
}

static void test_lan_classification(void)
{
    CHECK(tailnet_ipv4_is_private(IP4(10, 0, 0, 1)));
    CHECK(tailnet_ipv4_is_private(IP4(10, 255, 255, 255)));
    CHECK(tailnet_ipv4_is_private(IP4(172, 16, 0, 1)));
    CHECK(tailnet_ipv4_is_private(IP4(172, 31, 255, 254)));
    CHECK(!tailnet_ipv4_is_private(IP4(172, 15, 255, 255)));
    CHECK(!tailnet_ipv4_is_private(IP4(172, 32, 0, 1)));
    CHECK(tailnet_ipv4_is_private(IP4(192, 168, 1, 20)));
    CHECK(!tailnet_ipv4_is_private(IP4(192, 169, 1, 20)));
    CHECK(!tailnet_ipv4_is_private(IP4(8, 8, 8, 8)));
    CHECK(!tailnet_ipv4_is_private(IP4(127, 0, 0, 1)));
    CHECK(!tailnet_ipv4_is_private(IP4(169, 254, 1, 1)));
    CHECK(!tailnet_ipv4_is_private(IP4(100, 64, 0, 1)));

    CHECK(tailnet_ipv4_is_tailnet(IP4(100, 64, 0, 0)));
    CHECK(tailnet_ipv4_is_tailnet(IP4(100, 100, 100, 100)));
    CHECK(tailnet_ipv4_is_tailnet(IP4(100, 127, 255, 255)));
    CHECK(!tailnet_ipv4_is_tailnet(IP4(100, 63, 255, 255)));
    CHECK(!tailnet_ipv4_is_tailnet(IP4(100, 128, 0, 0)));

    uint32_t sta = IP4(192, 168, 1, 50);
    CHECK(tailnet_lan_client_ok(IP4(192, 168, 1, 20), sta, sta));
    CHECK(tailnet_lan_client_ok(IP4(10, 0, 0, 7), sta, sta));        /* routed private LAN */
    CHECK(!tailnet_lan_client_ok(IP4(100, 90, 1, 2), sta, sta));     /* tailnet peer */
    CHECK(!tailnet_lan_client_ok(IP4(100, 90, 1, 2), IP4(100, 90, 9, 9), sta)); /* to tailnet IP */
    CHECK(!tailnet_lan_client_ok(IP4(192, 168, 1, 20), IP4(100, 90, 9, 9), sta));
    CHECK(!tailnet_lan_client_ok(IP4(192, 168, 4, 2), IP4(192, 168, 4, 1), sta)); /* SoftAP side */
    CHECK(!tailnet_lan_client_ok(IP4(203, 0, 113, 9), sta, sta));    /* public source */
    CHECK(!tailnet_lan_client_ok(IP4(127, 0, 0, 1), sta, sta));
    CHECK(!tailnet_lan_client_ok(IP4(192, 168, 1, 20), sta, 0));     /* no station IP */
    CHECK(!tailnet_lan_client_ok(IP4(192, 168, 1, 20), 0, 0));
    /* A station that itself sits behind CGNAT is not a private LAN. */
    uint32_t cg = IP4(100, 70, 0, 5);
    CHECK(!tailnet_lan_client_ok(IP4(192, 168, 1, 20), cg, cg));
    uint32_t pub = IP4(198, 51, 100, 5);
    CHECK(!tailnet_lan_client_ok(IP4(192, 168, 1, 20), pub, pub));

    uint8_t mapped[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 192, 168, 1, 20};
    uint32_t v4 = 0;
    CHECK(tailnet_ipv4_from_mapped(mapped, &v4) && v4 == IP4(192, 168, 1, 20));
    uint8_t native[16] = {0xfe, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 192, 168, 1, 20};
    CHECK(!tailnet_ipv4_from_mapped(native, &v4));
    uint8_t compat[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 192, 168, 1, 20};
    CHECK(!tailnet_ipv4_from_mapped(compat, &v4));
    CHECK(!tailnet_ipv4_from_mapped(NULL, &v4));
}

static void test_page(void)
{
    char page[4096];
    tailnet_view_t v = {.phase = TAILNET_NEEDS_LOGIN, .url = URL};
    int n = tailnet_page_html(&v, page, sizeof(page));
    CHECK(n > 0 && (size_t)n == strlen(page));
    CHECK(strstr(page, "login needed") != NULL);
    CHECK(strstr(page, "<a href=\"https://login.example.com/a/0123456789abcdef\"") != NULL);
    CHECK(strstr(page, "http-equiv=\"refresh\"") != NULL);

    /* & in a query is escaped in both the href and the text. */
    v.url = "https://login.example.com/a/x?y=1&z=2";
    CHECK(tailnet_page_html(&v, page, sizeof(page)) > 0);
    CHECK(strstr(page, "x?y=1&amp;z=2\"") != NULL);
    CHECK(strstr(page, "y=1&z") == NULL);

    /* An unsafe URL is never echoed, even while pending. */
    v.url = "https://login.example.com/\"><script>x</script>";
    CHECK(tailnet_page_html(&v, page, sizeof(page)) > 0);
    CHECK(strstr(page, "<script>") == NULL && strstr(page, "href") == NULL);
    CHECK(strstr(page, "Waiting for a login link") != NULL);

    /* Connected: IP shown, no URL even if a stale one is passed. */
    v.phase = TAILNET_CONNECTED;
    v.ip = IP4(100, 101, 102, 103);
    v.url = URL;
    CHECK(tailnet_page_html(&v, page, sizeof(page)) > 0);
    CHECK(strstr(page, "connected") != NULL);
    CHECK(strstr(page, "100.101.102.103") != NULL);
    CHECK(strstr(page, "login.example.com") == NULL);
    CHECK(strstr(page, "href") == NULL);
    CHECK(strstr(page, "http-equiv=\"refresh\"") == NULL);

    /* Every other phase: no URL. */
    const tailnet_phase_t others[] = {TAILNET_OFF, TAILNET_STARTING, TAILNET_REGISTERING, TAILNET_RECONNECTING,
                                      TAILNET_AUTH_FAILED, TAILNET_ERROR};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        tailnet_view_t o = {.phase = others[i], .url = URL};
        CHECK(tailnet_page_html(&o, page, sizeof(page)) > 0);
        CHECK(strstr(page, "login.example.com") == NULL);
        CHECK(strstr(page, tailnet_phase_name(others[i])) != NULL);
    }

    /* The note is escaped. */
    tailnet_view_t noted = {.phase = TAILNET_OFF, .note = "low <memory> & more"};
    CHECK(tailnet_page_html(&noted, page, sizeof(page)) > 0);
    CHECK(strstr(page, "low &lt;memory&gt; &amp; more") != NULL);

    /* Too small a buffer fails cleanly. */
    v.phase = TAILNET_NEEDS_LOGIN;
    CHECK(tailnet_page_html(&v, page, 64) == -1 && page[0] == '\0');
    CHECK(tailnet_page_html(NULL, page, sizeof(page)) == -1);
}

static void test_qr_policy(void)
{
    tailnet_qr_t qr;
    tailnet_qr_init(&qr);
    CHECK(!tailnet_qr_update(&qr, TAILNET_STARTING, NULL, 0));
    CHECK(!tailnet_qr_update(&qr, TAILNET_REGISTERING, URL, 0));
    CHECK(tailnet_qr_update(&qr, TAILNET_NEEDS_LOGIN, URL, 1000));
    CHECK(tailnet_qr_update(&qr, TAILNET_NEEDS_LOGIN, URL, 1000 + TAILNET_QR_TIMEOUT_MS - 1));
    CHECK(!tailnet_qr_update(&qr, TAILNET_NEEDS_LOGIN, URL, 1000 + TAILNET_QR_TIMEOUT_MS));
    /* A new URL shows again with a new timeout. */
    const char *url2 = "https://login.example.com/a/fedcba9876543210";
    CHECK(tailnet_qr_update(&qr, TAILNET_NEEDS_LOGIN, url2, 2000 + TAILNET_QR_TIMEOUT_MS));
    /* Tapped away: stays hidden for that URL. */
    tailnet_qr_dismiss(&qr);
    CHECK(!tailnet_qr_update(&qr, TAILNET_NEEDS_LOGIN, url2, 3000 + TAILNET_QR_TIMEOUT_MS));
    CHECK(tailnet_qr_update(&qr, TAILNET_NEEDS_LOGIN, URL, 4000 + TAILNET_QR_TIMEOUT_MS));
    /* Login done: hidden at once, and a later login shows again. */
    CHECK(!tailnet_qr_update(&qr, TAILNET_CONNECTED, URL, 5000 + TAILNET_QR_TIMEOUT_MS));
    CHECK(qr.url[0] == '\0');
    CHECK(tailnet_qr_update(&qr, TAILNET_NEEDS_LOGIN, URL, 6000 + TAILNET_QR_TIMEOUT_MS));
    /* An invalid URL never shows. */
    tailnet_qr_init(&qr);
    CHECK(!tailnet_qr_update(&qr, TAILNET_NEEDS_LOGIN, "http://x.example/aaaa", 0));
    CHECK(!tailnet_qr_update(NULL, TAILNET_NEEDS_LOGIN, URL, 0));
}

static void test_mem_gate(void)
{
    CHECK(tailnet_mem_can_start(TAILNET_START_MIN_FREE, TAILNET_START_MIN_LARGEST));
    CHECK(tailnet_mem_can_start(200 * 1024, 64 * 1024));
    CHECK(!tailnet_mem_can_start(TAILNET_START_MIN_FREE - 1, 64 * 1024));
    CHECK(!tailnet_mem_can_start(200 * 1024, TAILNET_START_MIN_LARGEST - 1));
    /* The gate covers MicroLink's 42 KiB of task stacks and its 14 KiB one. */
    CHECK(TAILNET_START_MIN_FREE >= 42u * 1024u);
    CHECK(TAILNET_START_MIN_LARGEST >= 14u * 1024u);
}

static void test_names(void)
{
    CHECK(strcmp(tailnet_phase_name(TAILNET_NEEDS_LOGIN), "login needed") == 0);
    CHECK(strcmp(tailnet_phase_name(TAILNET_CONNECTED), "connected") == 0);
    CHECK(strcmp(tailnet_phase_name((tailnet_phase_t)99), "unknown") == 0);
}

int main(void)
{
    test_url_ok();
    test_show_url_only_while_pending();
    test_escape();
    test_status_line();
    test_lan_classification();
    test_page();
    test_qr_policy();
    test_mem_gate();
    test_names();
    if (g_fail != 0) {
        fprintf(stderr, "test_tailnet_login: %d failure(s)\n", g_fail);
        return 1;
    }
    printf("test_tailnet_login: all passed\n");
    return 0;
}
