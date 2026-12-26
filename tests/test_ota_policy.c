#include "ota_policy.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

static ota_url_why_t why(const char *url)
{
    ota_url_t u;
    return ota_url_parse(url, &u);
}

static void test_tailnet_ip_urls(void)
{
    ota_url_t u;
    expect("http tailnet address", ota_url_parse("http://100.64.0.7:8000/groky.bin", &u) == OTA_URL_OK &&
                                       !u.https && u.host_is_ip && u.ip == 0x64400007u && u.port == 8000 &&
                                       strcmp(u.path, "/groky.bin") == 0);
    expect("top of the range", why("http://100.127.255.254/a.bin") == OTA_URL_OK);
    expect("default ports", ota_url_parse("https://100.100.1.2/x.bin", &u) == OTA_URL_OK && u.port == 443 &&
                                ota_url_parse("http://100.100.1.2/x.bin", &u) == OTA_URL_OK && u.port == 80);
    expect("query kept", ota_url_parse("http://100.100.1.2/fw?v=2", &u) == OTA_URL_OK &&
                             strcmp(u.path, "/fw?v=2") == 0);
    expect("below the range refused", why("http://100.63.255.255/a.bin") == OTA_URL_HOST);
    expect("above the range refused", why("http://100.128.0.1/a.bin") == OTA_URL_HOST);
    expect("LAN address refused", why("http://192.168.1.20/a.bin") == OTA_URL_HOST);
    expect("loopback refused", why("http://127.0.0.1/a.bin") == OTA_URL_HOST);
    expect("public address refused", why("https://203.0.113.5/a.bin") == OTA_URL_HOST);
    expect("leading zeros refused", why("http://100.064.0.1/a.bin") == OTA_URL_HOST);
    expect("short address refused", why("http://100.64.1/a.bin") == OTA_URL_HOST);
    expect("octet over 255 refused", why("http://100.64.0.256/a.bin") == OTA_URL_HOST);
}

static void test_names(void)
{
    ota_url_t u;
    expect("MagicDNS name", ota_url_parse("https://example-host.example-tailnet.ts.net/groky.bin", &u) == OTA_URL_OK &&
                                u.https && !u.host_is_ip && strcmp(u.host, "example-host.example-tailnet.ts.net") == 0);
    expect("name lowercased", ota_url_parse("http://Example-Host.Example-Tailnet.TS.NET/g.bin", &u) == OTA_URL_OK &&
                                  strcmp(u.host, "example-host.example-tailnet.ts.net") == 0);
    expect("short tailnet name", ota_url_parse("http://example-host:8080/g.bin", &u) == OTA_URL_OK &&
                                     strcmp(u.host, "example-host") == 0 && u.port == 8080);
    expect("public name refused", why("https://example.com/groky.bin") == OTA_URL_HOST);
    expect("ts.net look-alike refused", why("https://evil.ts.net.example.com/g.bin") == OTA_URL_HOST);
    expect("bare ts.net refused", why("https://ts.net/g.bin") == OTA_URL_HOST);
    expect("too few labels refused", why("https://example.ts.net/g.bin") == OTA_URL_HOST);
    expect("trailing dot refused", why("https://a.example-tailnet.ts.net./g.bin") == OTA_URL_HOST);
    expect("underscore refused", why("http://example_host/g.bin") == OTA_URL_HOST);
    expect("name check", ota_tailnet_name_ok("a.b.ts.net") && !ota_tailnet_name_ok("a.b.ts.org") &&
                             !ota_tailnet_name_ok("") && !ota_tailnet_name_ok("-a"));
}

static void test_shape(void)
{
    expect("no scheme refused", why("100.64.0.7/a.bin") == OTA_URL_SCHEME);
    expect("ftp refused", why("ftp://100.64.0.7/a.bin") == OTA_URL_SCHEME);
    expect("userinfo refused", why("http://user@100.64.0.7/a.bin") == OTA_URL_HOST);
    expect("userinfo trick refused", why("http://100.64.0.7@example.com/a.bin") == OTA_URL_HOST);
    expect("ipv6 refused", why("http://[fd7a::1]/a.bin") == OTA_URL_HOST);
    expect("no path refused", why("http://100.64.0.7") == OTA_URL_PATH);
    expect("bare slash refused", why("http://100.64.0.7/") == OTA_URL_PATH);
    expect("space refused", why("http://100.64.0.7/a b.bin") == OTA_URL_PATH);
    expect("fragment refused", why("http://100.64.0.7/a.bin#x") == OTA_URL_PATH);
    expect("bad port refused", why("http://100.64.0.7:0/a.bin") == OTA_URL_PORT &&
                                   why("http://100.64.0.7:70000/a.bin") == OTA_URL_PORT &&
                                   why("http://100.64.0.7:/a.bin") == OTA_URL_PORT &&
                                   why("http://100.64.0.7:8x/a.bin") == OTA_URL_PORT);
    char longest[OTA_URL_MAX + 8];
    snprintf(longest, sizeof(longest), "http://100.64.0.7/");
    size_t n = strlen(longest);
    memset(longest + n, 'a', sizeof(longest) - n - 1);
    longest[sizeof(longest) - 1] = '\0';
    expect("too long refused", why(longest) == OTA_URL_LONG);
    expect("NULL refused", why(NULL) == OTA_URL_SCHEME);
    expect("why names", strcmp(ota_url_why_name(OTA_URL_HOST), "not_tailnet") == 0);
}

static void test_with_ip(void)
{
    ota_url_t u;
    char out[OTA_URL_MAX + 32];
    (void)ota_url_parse("https://example-host.example-tailnet.ts.net/fw/groky.bin", &u);
    expect("name rewritten to the resolved tailnet address",
           ota_url_with_ip(&u, 0x64650203u, out, sizeof(out)) > 0 &&
               strcmp(out, "https://100.101.2.3:443/fw/groky.bin") == 0);
    expect("a resolved address off the tailnet is refused", ota_url_with_ip(&u, 0xC0A80101u, out, sizeof(out)) < 0 &&
                                                               out[0] == '\0');
    expect("short buffer refused", ota_url_with_ip(&u, 0x64650203u, out, 10) < 0);
}

static void test_health(void)
{
    ota_health_t h;
    ota_health_init(&h);
    ota_health_in_t up = {.wifi_up = true, .http_up = true, .tailnet_up = true, .need_tailnet = true};
    ota_health_in_t no_tn = {.wifi_up = true, .http_up = true, .tailnet_up = false, .need_tailnet = true};
    ota_health_in_t down = {0};
    expect("healthy needs wifi and http", ota_health_ok(&up) && !ota_health_ok(&down));
    expect("tailnet needed after a tailnet update", !ota_health_ok(&no_tn));
    no_tn.need_tailnet = false;
    expect("tailnet not needed otherwise", ota_health_ok(&no_tn));
    no_tn.need_tailnet = true;
    expect("wait at boot", ota_health_step(&h, &down, 1000) == OTA_HEALTH_WAIT);
    expect("healthy but not long enough", ota_health_step(&h, &up, 10000) == OTA_HEALTH_WAIT);
    expect("a dip restarts the clock", ota_health_step(&h, &no_tn, 40000) == OTA_HEALTH_WAIT &&
                                           ota_health_step(&h, &up, 50000) == OTA_HEALTH_WAIT &&
                                           ota_health_step(&h, &up, 50000 + OTA_HEALTH_STABLE_MS - 1) ==
                                               OTA_HEALTH_WAIT);
    expect("valid after a full stable minute", ota_health_step(&h, &up, 50000 + OTA_HEALTH_STABLE_MS) ==
                                                   OTA_HEALTH_VALID);
    ota_health_init(&h);
    expect("never healthy: rollback at the deadline",
           ota_health_step(&h, &no_tn, OTA_HEALTH_DEADLINE_MS - 1) == OTA_HEALTH_WAIT &&
               ota_health_step(&h, &no_tn, OTA_HEALTH_DEADLINE_MS) == OTA_HEALTH_ROLLBACK);
    ota_health_init(&h);
    expect("healthy just before the deadline gets its full minute",
           ota_health_step(&h, &up, OTA_HEALTH_DEADLINE_MS - 1000) == OTA_HEALTH_WAIT &&
               ota_health_step(&h, &up, OTA_HEALTH_DEADLINE_MS + 1000) == OTA_HEALTH_WAIT &&
               ota_health_step(&h, &up, OTA_HEALTH_DEADLINE_MS - 1000 + OTA_HEALTH_STABLE_MS) == OTA_HEALTH_VALID);
    ota_health_init(&h);
    expect("unhealthy after the deadline rolls back",
           ota_health_step(&h, &up, OTA_HEALTH_DEADLINE_MS - 1000) == OTA_HEALTH_WAIT &&
               ota_health_step(&h, &down, OTA_HEALTH_DEADLINE_MS + 1000) == OTA_HEALTH_ROLLBACK);
}

static void test_health_fail_reason(void)
{
    char why[64];
    ota_health_in_t up = {.wifi_up = true, .http_up = true, .tailnet_up = true, .need_tailnet = true};
    ota_health_in_t no_tn = {.wifi_up = true, .http_up = true, .tailnet_up = false, .need_tailnet = true};
    ota_health_in_t no_http = {.wifi_up = true, .http_up = false, .tailnet_up = true, .need_tailnet = true};
    ota_health_in_t no_wifi = {.wifi_up = false, .http_up = true, .tailnet_up = true, .need_tailnet = true};
    ota_health_in_t lan_only = {.wifi_up = true, .http_up = true, .tailnet_up = false, .need_tailnet = false};
    ota_health_in_t down = {.need_tailnet = true};

    expect("a healthy image reports ok", ota_health_fail_reason(&up, why, sizeof(why)) > 0 && strcmp(why, "ok") == 0);
    expect("a missing tailnet is named",
           ota_health_fail_reason(&no_tn, why, sizeof(why)) > 0 && strcmp(why, "tailnet") == 0);
    no_tn.tailnet_gave_up = true;
    no_tn.tailnet_attempts = 5;
    expect("a gave up tailnet names the attempt count",
           ota_health_fail_reason(&no_tn, why, sizeof(why)) > 0 &&
               strcmp(why, "tailnet gave up after 5 attempts") == 0);
    no_tn.tailnet_gave_up = false;
    no_tn.tailnet_attempts = 0;
    expect("a missing http server is named",
           ota_health_fail_reason(&no_http, why, sizeof(why)) > 0 && strcmp(why, "http") == 0);
    expect("missing wifi is named", ota_health_fail_reason(&no_wifi, why, sizeof(why)) > 0 && strcmp(why, "wifi") == 0);
    expect("every failed condition is listed",
           ota_health_fail_reason(&down, why, sizeof(why)) > 0 && strcmp(why, "wifi,http,tailnet") == 0);
    down.need_tailnet = false;
    expect("tailnet is omitted when the update did not need it",
           ota_health_fail_reason(&down, why, sizeof(why)) > 0 && strcmp(why, "wifi,http") == 0);
    expect("lan health without a required tailnet is ok",
           ota_health_fail_reason(&lan_only, why, sizeof(why)) > 0 && strcmp(why, "ok") == 0);
    expect("a short reason buffer is refused", ota_health_fail_reason(&no_tn, why, 4) < 0);
    expect("a null reason buffer is refused", ota_health_fail_reason(&no_tn, NULL, 32) < 0);
    expect("a null input is unknown", ota_health_fail_reason(NULL, why, sizeof(why)) > 0 && strcmp(why, "unknown") == 0);
}

static void test_upload_policy(void)
{
    uint8_t digest[32];
    uint8_t other[32];
    const char *hex = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    expect("slot size accepts a fitting image", ota_image_size_ok(1) && ota_image_size_ok(OTA_SLOT_BYTES));
    expect("oversize image is rejected", !ota_image_size_ok(0) && !ota_image_size_ok((size_t)OTA_SLOT_BYTES + 1));
    expect("runtime slot accepts a fitting image",
           ota_image_fits_slot(1, OTA_SLOT_BYTES) && ota_image_fits_slot(OTA_SLOT_BYTES, OTA_SLOT_BYTES));
    expect("runtime slot rejects empty and oversized images",
           !ota_image_fits_slot(0, OTA_SLOT_BYTES) && !ota_image_fits_slot((size_t)OTA_SLOT_BYTES + 1, OTA_SLOT_BYTES) &&
               !ota_image_fits_slot(1, 0));
    expect("legacy slot is rejected as a layout",
           !ota_layout_slot_ok(OTA_LEGACY_SLOT_BYTES) && ota_layout_slot_ok(OTA_SLOT_BYTES) &&
               ota_image_fits_slot(OTA_LEGACY_SLOT_BYTES, OTA_LEGACY_SLOT_BYTES));
    expect("sha256 hex parses", ota_sha256_hex_parse(hex, digest) && digest[0] == 0x01 && digest[31] == 0xef);
    expect("uppercase sha256 hex parses",
           ota_sha256_hex_parse("0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF", other) &&
               ota_sha256_eq(digest, other));
    expect("short sha256 hex is rejected", !ota_sha256_hex_parse("abcd", digest));
    expect("non-hex sha256 is rejected",
           !ota_sha256_hex_parse("g123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", digest));
    memset(other, 0, sizeof(other));
    expect("sha mismatch is detected", ota_sha256_hex_parse(hex, digest) && !ota_sha256_eq(digest, other));
    expect("matching sha256 is accepted", ota_sha256_eq(digest, digest));
    expect("octet-stream is an upload", ota_upload_type("application/octet-stream") &&
                                           ota_upload_type("application/octet-stream; charset=binary"));
    expect("json is not an upload", !ota_upload_type("application/json") && !ota_upload_type(NULL));
}

static void test_image_state(void)
{
    expect("factory image is named factory", strcmp(ota_image_state_name(OTA_IMAGE_FACTORY, false), "factory") == 0);
    expect("pending image is pending until watched",
           strcmp(ota_image_state_name(OTA_IMAGE_PENDING, false), "pending") == 0);
    expect("watched pending image is pending_verify",
           strcmp(ota_image_state_name(OTA_IMAGE_PENDING, true), "pending_verify") == 0);
    expect("valid image is named valid", strcmp(ota_image_state_name(OTA_IMAGE_VALID, false), "valid") == 0);
    expect("unknown image is named unknown", strcmp(ota_image_state_name(OTA_IMAGE_UNKNOWN, true), "unknown") == 0);
    expect("pending image needs verify", ota_image_pending_verify(OTA_IMAGE_PENDING));
    expect("valid image does not need verify", !ota_image_pending_verify(OTA_IMAGE_VALID));
    expect("factory image does not need verify", !ota_image_pending_verify(OTA_IMAGE_FACTORY));
}

int main(void)
{
    test_tailnet_ip_urls();
    test_names();
    test_shape();
    test_with_ip();
    test_health();
    test_health_fail_reason();
    test_upload_policy();
    test_image_state();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("all ota_policy tests passed\n");
    return 0;
}
