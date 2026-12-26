/* Host test for main/key_setup.c (tailnet-only API key setup).
 * gcc -Wall -Werror -Wextra -I main -I tests tests/test_key_setup.c tests/soft_crypto.c \
 *     main/key_setup.c main/tailnet_login.c
 * Crypto runs on tests/soft_crypto.c, checked here against published
 * vectors (NIST GCM test case 16, FIPS 180 SHA-256, RFC 4231 HMAC). */
#include "key_setup.h"
#include "soft_crypto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail;
static int g_checks;

#define CHECK(cond)                                                         \
    do {                                                                    \
        g_checks++;                                                         \
        if (!(cond)) {                                                      \
            fprintf(stderr, "%s:%d: FAIL %s\n", __FILE__, __LINE__, #cond); \
            g_fail++;                                                       \
        }                                                                   \
    } while (0)

#define IP4(a, b, c, d) (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

/* ---- crypto glue ------------------------------------------------------ */

static uint32_t g_rng = 0x12345678u;

static int t_random(void *ctx, uint8_t *out, size_t len)
{
    (void)ctx;
    for (size_t i = 0; i < len; i++) {
        g_rng ^= g_rng << 13;
        g_rng ^= g_rng >> 17;
        g_rng ^= g_rng << 5;
        out[i] = (uint8_t)g_rng;
    }
    return 0;
}

static int t_sha256(void *ctx, const uint8_t *in, size_t len, uint8_t out[32])
{
    (void)ctx;
    soft_sha256(in, len, out);
    return 0;
}

static int t_enc(void *ctx, const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad, size_t aad_len,
                 const uint8_t *in, size_t len, uint8_t *out, uint8_t tag[16])
{
    (void)ctx;
    soft_gcm_encrypt(key, iv, aad, aad_len, in, len, out, tag);
    return 0;
}

static int t_dec(void *ctx, const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad, size_t aad_len,
                 const uint8_t *in, size_t len, const uint8_t tag[16], uint8_t *out)
{
    (void)ctx;
    return soft_gcm_decrypt(key, iv, aad, aad_len, in, len, tag, out);
}

static const key_setup_crypto_t C = {
    .ctx = NULL,
    .gcm_encrypt = t_enc,
    .gcm_decrypt = t_dec,
    .sha256 = t_sha256,
    .random = t_random,
};

static size_t unhex(const char *s, uint8_t *out)
{
    size_t n = strlen(s) / 2;
    for (size_t i = 0; i < n; i++) {
        unsigned v;
        sscanf(s + 2 * i, "%2x", &v);
        out[i] = (uint8_t)v;
    }
    return n;
}

static bool eq_hex(const uint8_t *b, size_t n, const char *hex)
{
    uint8_t want[256];
    return unhex(hex, want) == n && memcmp(b, want, n) == 0;
}

static bool contains(const uint8_t *hay, size_t n, const char *needle, size_t m)
{
    for (size_t i = 0; i + m <= n; i++) {
        if (memcmp(hay + i, needle, m) == 0) {
            return true;
        }
    }
    return false;
}

/* ---- vectors for the host crypto itself ------------------------------- */

static void test_soft_crypto_vectors(void)
{
    uint8_t d[32];
    soft_sha256((const uint8_t *)"abc", 3, d);
    CHECK(eq_hex(d, 32, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    const char *m56 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    soft_sha256((const uint8_t *)m56, strlen(m56), d);
    CHECK(eq_hex(d, 32, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    uint8_t a1000[1000];
    memset(a1000, 'a', sizeof(a1000));
    soft_sha256(a1000, sizeof(a1000), d);
    CHECK(eq_hex(d, 32, "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3"));

    /* GCM spec test case 16 (AES-256, 60-byte text, 20-byte AAD). */
    uint8_t key[32], iv[12], p[64], a[20], ct[64], tag[16], back[64];
    unhex("feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308", key);
    unhex("cafebabefacedbaddecaf888", iv);
    size_t pl = unhex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                      "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39", p);
    unhex("feedfacedeadbeeffeedfacedeadbeefabaddad2", a);
    soft_gcm_encrypt(key, iv, a, 20, p, pl, ct, tag);
    CHECK(eq_hex(ct, pl, "522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa"
                         "8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662"));
    CHECK(eq_hex(tag, 16, "76fc6ece0f4e1768cddf8853bb2d551b"));
    CHECK(soft_gcm_decrypt(key, iv, a, 20, ct, pl, tag, back) == 0);
    CHECK(memcmp(back, p, pl) == 0);

    uint8_t zk[32] = {0}, zi[12] = {0};
    soft_gcm_encrypt(zk, zi, NULL, 0, NULL, 0, NULL, tag);
    CHECK(eq_hex(tag, 16, "530f8afbc74536b9a963b4f1c4cb738b"));
}

static void test_hmac_kdf(void)
{
    uint8_t out[32];
    const char *msg = "what do ya want for nothing?";
    CHECK(key_setup_hmac_sha256(&C, (const uint8_t *)"Jefe", 4, (const uint8_t *)msg, strlen(msg), out) == 0);
    CHECK(eq_hex(out, 32, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
    uint8_t longkey[131];
    memset(longkey, 0xaa, sizeof(longkey));
    const char *m2 = "Test Using Larger Than Block-Size Key - Hash Key First";
    CHECK(key_setup_hmac_sha256(&C, longkey, sizeof(longkey), (const uint8_t *)m2, strlen(m2), out) == 0);
    CHECK(eq_hex(out, 32, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));
    uint8_t big[129] = {0};
    CHECK(key_setup_hmac_sha256(&C, longkey, 4, big, sizeof(big), out) != 0);

    uint8_t secret[32], mac[6], k1[32], k2[32];
    for (int i = 0; i < 32; i++) {
        secret[i] = (uint8_t)i;
    }
    unhex("02000000aa01", mac);   /* made-up MAC */
    CHECK(key_setup_derive_key(&C, secret, mac, 6, k1) == 0);
    CHECK(eq_hex(k1, 32, "d1e228eadd2ba5eb1ba29b692ded6e410a5bbf075b58cba419b55ee2ad593885"));
    mac[5] ^= 1;
    CHECK(key_setup_derive_key(&C, secret, mac, 6, k2) == 0);
    CHECK(memcmp(k1, k2, 32) != 0);
    mac[5] ^= 1;
    secret[0] ^= 1;
    CHECK(key_setup_derive_key(&C, secret, mac, 6, k2) == 0);
    CHECK(memcmp(k1, k2, 32) != 0);
    CHECK(key_setup_derive_key(&C, secret, mac, 0, k2) != 0);
}

/* ---- names ------------------------------------------------------------ */

static void test_names(void)
{
    static const char *ok[] = {"xai_api_key", "grokbot_webhook_url",
                               "grokbot_webhook_auth", "speak_token"};
    CHECK(KEY_SETUP_COUNT == 4);
    for (int i = 0; i < 4; i++) {
        CHECK(key_setup_id(ok[i]) == i);
        CHECK(strcmp(key_setup_name(i), ok[i]) == 0);
    }
    CHECK(key_setup_name(-1) == NULL);
    CHECK(key_setup_name(KEY_SETUP_COUNT) == NULL);
    static const char *bad[] = {"", "XAI_API_KEY", "xai_api_key ", " xai_api_key",
                                "xai_api", "xai_api_key2", "gemini_api_key", "speak", "test",
                                "test_dummy", "grokbot_webhook", "openai_api_key", "relay_url",
                                "wifi_password", "_secret", "setup_token"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(key_setup_id(bad[i]) == -1);
    }
    CHECK(key_setup_id(NULL) == -1);
    CHECK(key_setup_is_url(KEY_SETUP_GROKBOT_WEBHOOK_URL));
    CHECK(!key_setup_is_url(KEY_SETUP_GROKBOT_WEBHOOK_AUTH));
    CHECK(!key_setup_is_url(KEY_SETUP_XAI_API_KEY));
}

/* ---- source ----------------------------------------------------------- */

static void test_source(void)
{
    const uint32_t ts_local = IP4(100, 100, 7, 9);   /* made-up tailnet address */
    const uint32_t ts_peer = IP4(100, 90, 1, 2);
    const uint32_t lan_local = IP4(192, 168, 1, 50);

    CHECK(key_setup_source_ok(ts_peer, ts_local));
    /* LAN peer, either local address */
    CHECK(!key_setup_source_ok(IP4(192, 168, 1, 20), lan_local));
    CHECK(!key_setup_source_ok(IP4(192, 168, 1, 20), ts_local));
    CHECK(!key_setup_source_ok(IP4(10, 0, 0, 5), ts_local));
    CHECK(!key_setup_source_ok(IP4(172, 16, 0, 5), ts_local));
    /* tailnet peer that reached the LAN address */
    CHECK(!key_setup_source_ok(ts_peer, lan_local));
    /* loopback, public, unknown/IPv6 (0) */
    CHECK(!key_setup_source_ok(IP4(127, 0, 0, 1), ts_local));
    CHECK(!key_setup_source_ok(IP4(127, 0, 0, 1), IP4(127, 0, 0, 1)));
    CHECK(!key_setup_source_ok(IP4(8, 8, 8, 8), ts_local));
    CHECK(!key_setup_source_ok(IP4(203, 0, 113, 7), ts_local));
    CHECK(!key_setup_source_ok(0, ts_local));
    CHECK(!key_setup_source_ok(ts_peer, 0));
    CHECK(!key_setup_source_ok(0, 0));
    /* 100.64.0.0/10 boundaries, peer and local */
    CHECK(!key_setup_source_ok(IP4(100, 63, 255, 255), ts_local));
    CHECK(key_setup_source_ok(IP4(100, 64, 0, 0), ts_local));
    CHECK(key_setup_source_ok(IP4(100, 127, 255, 255), ts_local));
    CHECK(!key_setup_source_ok(IP4(100, 128, 0, 0), ts_local));
    CHECK(!key_setup_source_ok(ts_peer, IP4(100, 63, 255, 255)));
    CHECK(key_setup_source_ok(ts_peer, IP4(100, 64, 0, 0)));
    CHECK(key_setup_source_ok(ts_peer, IP4(100, 127, 255, 255)));
    CHECK(!key_setup_source_ok(ts_peer, IP4(100, 128, 0, 0)));
    CHECK(!key_setup_source_ok(0xFFFFFFFFu, ts_local));
}

/* ---- token ------------------------------------------------------------ */

static void test_token(void)
{
    const char *tok = "0123456789abcdef0123456789abcdef";
    CHECK(key_setup_token_eq(tok, tok));
    CHECK(key_setup_token_eq("0123456789abcdef0123456789abcdef", tok));
    CHECK(!key_setup_token_eq("0123456789abcdef0123456789abcdeF", tok));
    CHECK(!key_setup_token_eq("0123456789abcdef0123456789abcde", tok));
    CHECK(!key_setup_token_eq("0123456789abcdef0123456789abcdef0", tok));
    CHECK(!key_setup_token_eq("", tok));
    CHECK(!key_setup_token_eq(NULL, tok));
    CHECK(!key_setup_token_eq("", ""));
    CHECK(!key_setup_token_eq("x", ""));
    CHECK(!key_setup_token_eq("x", NULL));

    char t1[KEY_SETUP_TOKEN_HEX + 1], t2[KEY_SETUP_TOKEN_HEX + 1];
    CHECK(key_setup_new_token(&C, t1, sizeof(t1)) == 0);
    CHECK(key_setup_new_token(&C, t2, sizeof(t2)) == 0);
    CHECK(strlen(t1) == KEY_SETUP_TOKEN_HEX);
    CHECK(strspn(t1, "0123456789abcdef") == KEY_SETUP_TOKEN_HEX);
    CHECK(strcmp(t1, t2) != 0);
    CHECK(key_setup_new_token(&C, t1, KEY_SETUP_TOKEN_HEX) != 0);
}

static void fill_token(char *out, size_t n, char ch)
{
    memset(out, ch, n);
    out[n] = '\0';
}

static void test_token_set(void)
{
    char stored[KEY_SETUP_TOKEN_MAX + 1];
    char oldtok[KEY_SETUP_TOKEN_HEX + 1];
    char neu[KEY_SETUP_TOKEN_MAX + 1];
    char min_ok[KEY_SETUP_TOKEN_MIN + 1];
    char max_ok[KEY_SETUP_TOKEN_MAX + 1];
    char too_short[KEY_SETUP_TOKEN_MIN];
    char too_long[KEY_SETUP_TOKEN_MAX + 2];
    char with_space[KEY_SETUP_TOKEN_MIN + 1];
    char with_tab[KEY_SETUP_TOKEN_MIN + 1];
    char with_nl[KEY_SETUP_TOKEN_MIN + 1];
    char non_ascii[KEY_SETUP_TOKEN_MIN + 1];
    char punct[KEY_SETUP_TOKEN_MIN + 1];

    CHECK(key_setup_new_token(&C, oldtok, sizeof(oldtok)) == 0);
    CHECK(key_setup_token_valid(oldtok));
    CHECK(key_setup_token_replace(stored, sizeof(stored), oldtok) == 0);
    CHECK(key_setup_token_eq(oldtok, stored));

    fill_token(min_ok, KEY_SETUP_TOKEN_MIN, 'A');
    fill_token(max_ok, KEY_SETUP_TOKEN_MAX, 'B');
    fill_token(too_short, KEY_SETUP_TOKEN_MIN - 1, 'C');
    fill_token(too_long, KEY_SETUP_TOKEN_MAX + 1, 'D');
    fill_token(with_space, KEY_SETUP_TOKEN_MIN, 'E');
    with_space[4] = ' ';
    fill_token(with_tab, KEY_SETUP_TOKEN_MIN, 'F');
    with_tab[4] = '\t';
    fill_token(with_nl, KEY_SETUP_TOKEN_MIN, 'G');
    with_nl[4] = '\n';
    fill_token(non_ascii, KEY_SETUP_TOKEN_MIN, 'H');
    non_ascii[4] = (char)0x80;
    fill_token(punct, KEY_SETUP_TOKEN_MIN, '!');
    punct[0] = '~';
    punct[1] = '/';
    punct[2] = '+';
    punct[3] = '=';

    CHECK(key_setup_token_valid(min_ok));
    CHECK(key_setup_token_valid(max_ok));
    CHECK(key_setup_token_valid(punct));
    CHECK(!key_setup_token_valid(too_short));
    CHECK(!key_setup_token_valid(too_long));
    CHECK(!key_setup_token_valid(with_space));
    CHECK(!key_setup_token_valid(with_tab));
    CHECK(!key_setup_token_valid(with_nl));
    CHECK(!key_setup_token_valid(non_ascii));
    CHECK(!key_setup_token_valid(""));
    CHECK(!key_setup_token_valid(NULL));
    CHECK(!key_setup_token_valid("short"));

    fill_token(neu, 40, 'Z');
    neu[0] = 'V';
    neu[1] = 'a';
    neu[2] = 'u';
    neu[3] = 'l';
    neu[4] = 't';
    CHECK(key_setup_token_valid(neu));
    CHECK(key_setup_token_replace(stored, sizeof(stored), neu) == 0);
    CHECK(key_setup_token_eq(neu, stored));
    CHECK(!key_setup_token_eq(oldtok, stored));

    CHECK(key_setup_token_replace(stored, sizeof(stored), too_short) != 0);
    CHECK(key_setup_token_eq(neu, stored));
    CHECK(key_setup_token_replace(stored, sizeof(stored), with_space) != 0);
    CHECK(key_setup_token_eq(neu, stored));
    CHECK(key_setup_token_replace(stored, KEY_SETUP_TOKEN_MAX, neu) != 0);
    CHECK(key_setup_token_eq(neu, stored));

    CHECK(key_setup_token_replace(stored, sizeof(stored), max_ok) == 0);
    CHECK(key_setup_token_eq(max_ok, stored));
    CHECK(!key_setup_token_eq(neu, stored));
    CHECK(!key_setup_token_eq(oldtok, stored));
}

/* ---- values ----------------------------------------------------------- */

static void test_values(void)
{
    const int k = KEY_SETUP_XAI_API_KEY;
    const int u = KEY_SETUP_GROKBOT_WEBHOOK_URL;
    char big[KEY_SETUP_VALUE_MAX + 2];
    memset(big, 'a', sizeof(big));
    CHECK(key_setup_value_ok(k, "x", 1));
    CHECK(key_setup_value_ok(k, "sk-test 0123 ~!@#$%^&*()", 24));
    CHECK(key_setup_value_ok(k, big, KEY_SETUP_VALUE_MAX));
    CHECK(!key_setup_value_ok(k, big, KEY_SETUP_VALUE_MAX + 1));
    CHECK(!key_setup_value_ok(k, "", 0));
    CHECK(!key_setup_value_ok(k, NULL, 3));
    CHECK(!key_setup_value_ok(k, "a\nb", 3));
    CHECK(!key_setup_value_ok(k, "a\tb", 3));
    CHECK(!key_setup_value_ok(k, "a\rb", 3));
    CHECK(!key_setup_value_ok(k, "a\x7f" "b", 3));
    CHECK(!key_setup_value_ok(k, "a\x1b" "b", 3));
    CHECK(!key_setup_value_ok(k, "caf\xc3\xa9", 5));
    CHECK(!key_setup_value_ok(k, "a\0b", 3));
    CHECK(!key_setup_value_ok(-1, "x", 1));
    CHECK(!key_setup_value_ok(KEY_SETUP_COUNT, "x", 1));

    CHECK(key_setup_value_ok(u, "https://hooks.example.com/x", 27));
    CHECK(key_setup_value_ok(u, "https://a", 9));
    CHECK(!key_setup_value_ok(u, "http://hooks.example.com/x", 26));
    CHECK(!key_setup_value_ok(u, "HTTPS://hooks.example.com/x", 27));
    CHECK(!key_setup_value_ok(u, "https://", 8));
    CHECK(!key_setup_value_ok(u, "https:///x", 10));
    CHECK(!key_setup_value_ok(u, "https://@evil.example", 21));
    CHECK(!key_setup_value_ok(u, "https://a b", 11));
    CHECK(!key_setup_value_ok(u, "ftp://hooks.example.com", 23));
    CHECK(!key_setup_value_ok(u, "hooks.example.com", 17));
    /* not a URL key: anything printable is fine */
    CHECK(key_setup_value_ok(KEY_SETUP_GROKBOT_WEBHOOK_AUTH, "Bearer abc", 10));
}

/* ---- parsing ---------------------------------------------------------- */

static int parse(const char *json, key_setup_req_t *req, const char **why)
{
    size_t n = strlen(json);
    char *buf = malloc(n + 1);
    memcpy(buf, json, n + 1);
    static char keep[8192];
    int st = key_setup_parse(buf, n, req, why);
    /* values point into buf: keep a copy alive for the checks */
    memcpy(keep, buf, n + 1);
    for (int i = 0; i < req->count; i++) {
        if (req->items[i].value != NULL) {
            req->items[i].value = keep + (req->items[i].value - buf);
        }
    }
    free(buf);
    return st;
}

static void test_parse(void)
{
    key_setup_req_t r;
    const char *why = NULL;

    CHECK(parse("{\"xai_api_key\":\"abc\"}", &r, &why) == 0);
    CHECK(r.count == 1 && r.items[0].id == KEY_SETUP_XAI_API_KEY && !r.items[0].clear);
    CHECK(r.items[0].len == 3 && strcmp(r.items[0].value, "abc") == 0);

    CHECK(parse(" {\n \"xai_api_key\" : \"g-1\" , \"speak_token\" : null }\n", &r, &why) == 0);
    CHECK(r.count == 2);
    CHECK(r.items[0].id == KEY_SETUP_XAI_API_KEY && strcmp(r.items[0].value, "g-1") == 0);
    CHECK(r.items[1].id == KEY_SETUP_SPEAK_TOKEN && r.items[1].clear && r.items[1].value == NULL);

    CHECK(parse("{\"xai_api_key\":\"a\\\"b\\\\c\\/d\\u0041\"}", &r, &why) == 0);
    CHECK(strcmp(r.items[0].value, "a\"b\\c/dA") == 0 && r.items[0].len == 8);

    CHECK(parse("{\"grokbot_webhook_url\":\"https://hooks.example.com/h\","
                "\"grokbot_webhook_auth\":\"Bearer x\",\"speak_token\":\"s\","
                "\"xai_api_key\":\"x\"}", &r, &why) == 0);
    CHECK(r.count == 4);

    /* unknown names refuse the whole request */
    CHECK(parse("{\"xai_api_key\":\"abc\",\"evil\":\"x\"}", &r, &why) == 400 && strcmp(why, "name") == 0);
    CHECK(r.count == 0);
    CHECK(parse("{\"XAI_API_KEY\":\"abc\"}", &r, &why) == 400 && strcmp(why, "name") == 0);
    CHECK(parse("{\"xai_api_key \":\"abc\"}", &r, &why) == 400 && strcmp(why, "name") == 0);
    CHECK(parse("{\"xai_api_ke\\u0079\":\"abc\"}", &r, &why) == 0);   /* escaped but equal */
    CHECK(parse("{\"xai\\u0000_api_key\":\"abc\"}", &r, &why) == 400);
    CHECK(parse("{\"xai_api_key\":\"a\",\"xai_api_key\":\"b\"}", &r, &why) == 400 &&
          strcmp(why, "duplicate") == 0);
    CHECK(r.count == 0);

    /* values */
    CHECK(parse("{\"xai_api_key\":\"\"}", &r, &why) == 400 && strcmp(why, "value") == 0);
    CHECK(parse("{\"xai_api_key\":\"a\\nb\"}", &r, &why) == 400 && strcmp(why, "value") == 0);
    CHECK(parse("{\"xai_api_key\":\"a\\u001bb\"}", &r, &why) == 400 && strcmp(why, "value") == 0);
    CHECK(parse("{\"xai_api_key\":\"caf\\u00e9\"}", &r, &why) == 400);
    CHECK(parse("{\"xai_api_key\":\"caf\xc3\xa9\"}", &r, &why) == 400 && strcmp(why, "value") == 0);
    CHECK(parse("{\"grokbot_webhook_url\":\"http://hooks.example.com\"}", &r, &why) == 400 &&
          strcmp(why, "value") == 0);
    CHECK(parse("{\"xai_api_key\":\"ok\",\"grokbot_webhook_url\":\"nope\"}", &r, &why) == 400);
    CHECK(r.count == 0);

    /* syntax */
    static const char *broken[] = {
        "", " ", "null", "[]", "\"x\"", "{", "}", "{\"xai_api_key\"}", "{\"xai_api_key\":}",
        "{\"xai_api_key\":\"a\"", "{\"xai_api_key\":\"a\",}", "{\"xai_api_key\":1}",
        "{\"xai_api_key\":true}", "{\"xai_api_key\":{}}", "{\"xai_api_key\":[\"a\"]}",
        "{\"xai_api_key\":\"a\"}x", "{\"xai_api_key\":\"a\"}{}", "{'xai_api_key':'a'}",
        "{\"xai_api_key\":\"a\\x\"}", "{\"xai_api_key\":\"a\\u12\"}", "{\"xai_api_key\":\"a\nb\"}",
        "{\"xai_api_key\":nul}", "{\"xai_api_key\" \"a\"}", "{xai_api_key:\"a\"}",
    };
    for (size_t i = 0; i < sizeof(broken) / sizeof(broken[0]); i++) {
        int st = parse(broken[i], &r, &why);
        if (st != 400) {
            fprintf(stderr, "accepted broken body #%zu\n", i);
        }
        CHECK(st == 400);
        CHECK(r.count == 0);
    }
    CHECK(parse("{}", &r, &why) == 400 && strcmp(why, "empty") == 0);
    CHECK(parse(" { } ", &r, &why) == 400 && strcmp(why, "empty") == 0);

    /* embedded NUL in the body is refused */
    char nul[] = "{\"xai_api_key\":\"a\0b\"}";
    CHECK(key_setup_parse(nul, sizeof(nul) - 1, &r, &why) == 400);

    /* a 1024-byte value fits, 1025 does not */
    char *body = malloc(KEY_SETUP_BODY_MAX + 1);
    int n = snprintf(body, KEY_SETUP_BODY_MAX + 1, "{\"xai_api_key\":\"%0*d\"}", KEY_SETUP_VALUE_MAX, 0);
    CHECK(parse(body, &r, &why) == 0 && r.items[0].len == KEY_SETUP_VALUE_MAX);
    n = snprintf(body, KEY_SETUP_BODY_MAX + 1, "{\"xai_api_key\":\"%0*d\"}", KEY_SETUP_VALUE_MAX + 1, 0);
    CHECK(parse(body, &r, &why) == 400 && strcmp(why, "value") == 0);
    (void)n;
    free(body);
}

/* ---- authorization and the whole decision ----------------------------- */

static void test_decide(void)
{
    const char *setup = "00112233445566778899aabbccddeeff";
    key_setup_auth_t a = {
        .peer = IP4(100, 90, 1, 2),
        .local = IP4(100, 100, 7, 9),
        .got_token = setup,
        .setup_token = setup,
    };
    key_setup_req_t r;
    const char *why = NULL;
    char body[64];

    CHECK(key_setup_authorize(&a) == 0);
    CHECK(key_setup_authorize(NULL) == 403);

    strcpy(body, "{\"speak_token\":\"x\"}");
    CHECK(key_setup_decide(&a, (long)strlen(body), body, &r, &why) == 0 && r.count == 1);

    /* source first: a LAN client with the right token is still 403 */
    key_setup_auth_t lan = a;
    lan.peer = IP4(192, 168, 1, 20);
    lan.local = IP4(192, 168, 1, 50);
    CHECK(key_setup_authorize(&lan) == 403);
    strcpy(body, "{\"speak_token\":\"x\"}");
    CHECK(key_setup_decide(&lan, (long)strlen(body), body, &r, &why) == 403 && strcmp(why, "forbidden") == 0);
    /* ... even with a bad token and a bad body */
    lan.got_token = "nope";
    strcpy(body, "{\"evil\":1}");
    CHECK(key_setup_decide(&lan, (long)strlen(body), body, &r, &why) == 403);
    CHECK(key_setup_decide(&lan, 999999, NULL, &r, &why) == 403);

    /* tailnet peer on the LAN address: 403 */
    key_setup_auth_t mixed = a;
    mixed.local = IP4(192, 168, 1, 50);
    CHECK(key_setup_authorize(&mixed) == 403);

    /* then the token */
    key_setup_auth_t bad = a;
    bad.got_token = "00112233445566778899aabbccddeefe";
    CHECK(key_setup_authorize(&bad) == 401);
    strcpy(body, "{\"evil\":1}");
    CHECK(key_setup_decide(&bad, (long)strlen(body), body, &r, &why) == 401 && strcmp(why, "unauthorized") == 0);
    bad.got_token = NULL;
    CHECK(key_setup_authorize(&bad) == 401);
    bad.got_token = "";
    CHECK(key_setup_authorize(&bad) == 401);
    /* an unset setup token never authorizes */
    key_setup_auth_t unset = a;
    unset.setup_token = "";
    unset.got_token = "";
    CHECK(key_setup_authorize(&unset) == 401);
    unset.setup_token = NULL;
    CHECK(key_setup_authorize(&unset) == 401);

    /* then size, then body */
    CHECK(key_setup_decide(&a, 0, NULL, &r, &why) == 400 && strcmp(why, "size") == 0);
    CHECK(key_setup_decide(&a, -1, NULL, &r, &why) == 400 && strcmp(why, "size") == 0);
    CHECK(key_setup_decide(&a, KEY_SETUP_BODY_MAX + 1, NULL, &r, &why) == 400 && strcmp(why, "size") == 0);
    strcpy(body, "{\"evil\":\"x\"}");
    CHECK(key_setup_decide(&a, (long)strlen(body), body, &r, &why) == 400 && strcmp(why, "name") == 0);
    strcpy(body, "not json");
    CHECK(key_setup_decide(&a, (long)strlen(body), body, &r, &why) == 400 && strcmp(why, "json") == 0);
}

/* ---- seal / open ------------------------------------------------------ */

static void test_seal_open(void)
{
    uint8_t key[32], key2[32];
    t_random(NULL, key, 32);
    t_random(NULL, key2, 32);
    const char *secret = "sk-test-not-a-real-key-0123456789";
    size_t sl = strlen(secret);
    uint8_t blob[KEY_SETUP_BLOB_MAX], blob2[KEY_SETUP_BLOB_MAX], out[KEY_SETUP_VALUE_MAX];
    size_t bl = 0, bl2 = 0, ol = 0;
    const int id = KEY_SETUP_XAI_API_KEY;

    CHECK(key_setup_seal(&C, key, id, (const uint8_t *)secret, sl, blob, sizeof(blob), &bl) == 0);
    CHECK(bl == sl + KEY_SETUP_BLOB_OVERHEAD);
    CHECK(blob[0] == KEY_SETUP_BLOB_VERSION);
    CHECK(!contains(blob, bl, secret, sl));   /* not stored in the clear */
    CHECK(key_setup_open(&C, key, id, blob, bl, out, sizeof(out), &ol) == 0);
    CHECK(ol == sl && memcmp(out, secret, sl) == 0);

    /* fresh nonce every time */
    CHECK(key_setup_seal(&C, key, id, (const uint8_t *)secret, sl, blob2, sizeof(blob2), &bl2) == 0);
    CHECK(bl2 == bl && memcmp(blob + 1, blob2 + 1, KEY_SETUP_NONCE_LEN) != 0);
    CHECK(memcmp(blob, blob2, bl) != 0);

    /* every single-bit flip anywhere fails: version, nonce, ciphertext, tag */
    int flips_ok = 0;
    for (size_t i = 0; i < bl; i++) {
        for (int bit = 0; bit < 8; bit++) {
            uint8_t t[KEY_SETUP_BLOB_MAX];
            memcpy(t, blob, bl);
            t[i] ^= (uint8_t)(1u << bit);
            if (key_setup_open(&C, key, id, t, bl, out, sizeof(out), &ol) == 0) {
                flips_ok++;
            }
        }
    }
    CHECK(flips_ok == 0);
    {
        uint8_t t[KEY_SETUP_BLOB_MAX];
        memcpy(t, blob, bl);
        t[1] ^= 0x01; /* nonce */
        CHECK(key_setup_open(&C, key, id, t, bl, out, sizeof(out), &ol) != 0);
        memcpy(t, blob, bl);
        t[1 + KEY_SETUP_NONCE_LEN + 3] ^= 0x10; /* ciphertext */
        CHECK(key_setup_open(&C, key, id, t, bl, out, sizeof(out), &ol) != 0);
        memcpy(t, blob, bl);
        t[bl - 1] ^= 0x80; /* tag */
        CHECK(key_setup_open(&C, key, id, t, bl, out, sizeof(out), &ol) != 0);
    }
    /* truncated / extended */
    CHECK(key_setup_open(&C, key, id, blob, bl - 1, out, sizeof(out), &ol) != 0);
    CHECK(key_setup_open(&C, key, id, blob, KEY_SETUP_BLOB_OVERHEAD, out, sizeof(out), &ol) != 0);
    /* wrong key */
    CHECK(key_setup_open(&C, key2, id, blob, bl, out, sizeof(out), &ol) != 0);
    /* swapped name (AAD) */
    for (int other = 0; other < KEY_SETUP_COUNT; other++) {
        if (other != id) {
            CHECK(key_setup_open(&C, key, other, blob, bl, out, sizeof(out), &ol) != 0);
        }
    }
    CHECK(key_setup_open(&C, key, -1, blob, bl, out, sizeof(out), &ol) != 0);
    /* small out buffer */
    CHECK(key_setup_open(&C, key, id, blob, bl, out, sl - 1, &ol) != 0);

    /* limits */
    uint8_t big[KEY_SETUP_VALUE_MAX + 1];
    memset(big, 'k', sizeof(big));
    CHECK(key_setup_seal(&C, key, id, big, KEY_SETUP_VALUE_MAX, blob, sizeof(blob), &bl) == 0);
    CHECK(key_setup_open(&C, key, id, blob, bl, out, sizeof(out), &ol) == 0 && ol == KEY_SETUP_VALUE_MAX);
    CHECK(key_setup_seal(&C, key, id, big, KEY_SETUP_VALUE_MAX + 1, blob, sizeof(blob), &bl) != 0);
    CHECK(key_setup_seal(&C, key, id, big, 0, blob, sizeof(blob), &bl) != 0);
    CHECK(key_setup_seal(&C, key, id, big, 10, blob, 10 + KEY_SETUP_BLOB_OVERHEAD - 1, &bl) != 0);
    CHECK(key_setup_seal(&C, key, KEY_SETUP_COUNT, big, 10, blob, sizeof(blob), &bl) != 0);
}

static void test_status_json(void)
{
    char out[256];
    int n = key_setup_status_json(0, out, sizeof(out));
    CHECK(n > 0 && (size_t)n == strlen(out));
    CHECK(strcmp(out, "{\"xai_api_key\":false,\"grokbot_webhook_url\":false,"
                      "\"grokbot_webhook_auth\":false,\"speak_token\":false}") == 0);
    n = key_setup_status_json((1u << KEY_SETUP_XAI_API_KEY) | (1u << KEY_SETUP_SPEAK_TOKEN), out, sizeof(out));
    CHECK(strcmp(out, "{\"xai_api_key\":true,\"grokbot_webhook_url\":false,"
                      "\"grokbot_webhook_auth\":false,\"speak_token\":true}") == 0);
    CHECK(key_setup_status_json(0x0f, out, 20) == -1);
    int full = key_setup_status_json(0x0f, out, sizeof(out));
    CHECK(key_setup_status_json(0x0f, out, (size_t)full) == -1);
    CHECK(key_setup_status_json(0x0f, out, (size_t)full + 1) == full);
}

int main(void)
{
    test_status_json();
    test_soft_crypto_vectors();
    test_hmac_kdf();
    test_names();
    test_source();
    test_token();
    test_token_set();
    test_values();
    test_parse();
    test_decide();
    test_seal_open();
    if (g_fail) {
        fprintf(stderr, "test_key_setup: %d of %d checks failed\n", g_fail, g_checks);
        return 1;
    }
    printf("test_key_setup: all %d checks passed\n", g_checks);
    return 0;
}
