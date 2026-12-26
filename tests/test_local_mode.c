/* Host test for main/local_mode.c (local mode: tailnet answers, direct
 * Grok Bot webhook, direct xAI voice, the timers_local switch).
 * gcc -Wall -Werror -Wextra -I main -I components/microlink/include tests/test_local_mode.c \
 *     main/local_mode.c main/key_setup.c main/tailnet_login.c main/tool_plan.c main/voice_turn.c \
 *     components/microlink/src/ml_dns_name.c */
#include "local_mode.h"
#include "key_setup.h"
#include "voice_turn.h"

#include <stdio.h>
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

static const uint32_t TS_PEER = IP4(100, 101, 2, 3);
static const uint32_t TS_GROKY = IP4(100, 90, 8, 9);
static const uint32_t LAN_PEER = IP4(192, 168, 1, 20);
static const uint32_t LAN_GROKY = IP4(192, 168, 1, 50);

static local_auth_in_t in_of(uint32_t peer, uint32_t local)
{
    local_auth_in_t in;
    memset(&in, 0, sizeof(in));
    in.peer = peer;
    in.local = local;
    return in;
}

static void test_speak_auth(void)
{
    local_auth_in_t in = in_of(LAN_PEER, LAN_GROKY);
    CHECK(local_mode_speak_auth(NULL) == LOCAL_AUTH_NONE);
    CHECK(local_mode_speak_auth(&in) == LOCAL_AUTH_NONE);
    /* The compiled token keeps working from anywhere (unchanged path). */
    in.compiled_ok = true;
    CHECK(local_mode_speak_auth(&in) == LOCAL_AUTH_COMPILED);
    in.compiled_ok = false;
    /* The stored speak_token works from the LAN and the tailnet. */
    in.stored_ok = true;
    CHECK(local_mode_speak_auth(&in) == LOCAL_AUTH_STORED);
    in = in_of(TS_PEER, TS_GROKY);
    in.stored_ok = true;
    CHECK(local_mode_speak_auth(&in) == LOCAL_AUTH_STORED);
    /* The setup token: tailnet client on the tailnet address only. */
    in = in_of(TS_PEER, TS_GROKY);
    in.setup_ok = true;
    CHECK(local_mode_speak_auth(&in) == LOCAL_AUTH_SETUP);
    in = in_of(LAN_PEER, LAN_GROKY);
    in.setup_ok = true;
    CHECK(local_mode_speak_auth(&in) == LOCAL_AUTH_NONE);
    in = in_of(TS_PEER, LAN_GROKY); /* tailnet peer that reached the LAN address */
    in.setup_ok = true;
    CHECK(local_mode_speak_auth(&in) == LOCAL_AUTH_NONE);
    in = in_of(LAN_PEER, TS_GROKY);
    in.setup_ok = true;
    CHECK(local_mode_speak_auth(&in) == LOCAL_AUTH_NONE);
    in = in_of(0, TS_GROKY); /* native IPv6 */
    in.setup_ok = true;
    CHECK(local_mode_speak_auth(&in) == LOCAL_AUTH_NONE);
    in = in_of(IP4(127, 0, 0, 1), IP4(127, 0, 0, 1));
    in.setup_ok = true;
    CHECK(local_mode_speak_auth(&in) == LOCAL_AUTH_NONE);
    /* The webhook secret is not a /speak credential. */
    in = in_of(TS_PEER, TS_GROKY);
    in.webhook_ok = true;
    CHECK(local_mode_speak_auth(&in) == LOCAL_AUTH_NONE);
}

static void test_callback_auth(void)
{
    local_auth_t how = LOCAL_AUTH_COMPILED;
    local_auth_in_t in = in_of(TS_PEER, TS_GROKY);
    CHECK(local_mode_callback_auth(&in, &how) == 401 && how == LOCAL_AUTH_NONE);
    in.webhook_ok = true;
    CHECK(local_mode_callback_auth(&in, &how) == 0 && how == LOCAL_AUTH_WEBHOOK);
    in = in_of(TS_PEER, TS_GROKY);
    in.stored_ok = true;
    CHECK(local_mode_callback_auth(&in, &how) == 0 && how == LOCAL_AUTH_STORED);
    in = in_of(TS_PEER, TS_GROKY);
    in.setup_ok = true;
    CHECK(local_mode_callback_auth(&in, &how) == 0 && how == LOCAL_AUTH_SETUP);
    /* The compiled token alone is not a callback credential. */
    in = in_of(TS_PEER, TS_GROKY);
    in.compiled_ok = true;
    CHECK(local_mode_callback_auth(&in, &how) == 401);
    /* Source first: a LAN caller with every secret is still 403. */
    in = in_of(LAN_PEER, LAN_GROKY);
    in.webhook_ok = in.stored_ok = in.setup_ok = in.compiled_ok = true;
    CHECK(local_mode_callback_auth(&in, &how) == 403 && how == LOCAL_AUTH_NONE);
    in = in_of(TS_PEER, LAN_GROKY);
    in.webhook_ok = true;
    CHECK(local_mode_callback_auth(&in, &how) == 403);
    CHECK(local_mode_callback_auth(NULL, &how) == 403);
    CHECK(strcmp(local_mode_auth_name(LOCAL_AUTH_WEBHOOK), "webhook secret") == 0);
}

static void test_bearer(void)
{
    char out[64];
    CHECK(local_mode_bearer("Bearer abc123", out, sizeof(out)) && strcmp(out, "abc123") == 0);
    CHECK(local_mode_bearer("bearer   x-y_z  ", out, sizeof(out)) && strcmp(out, "x-y_z") == 0);
    CHECK(local_mode_bearer("BEARER t", out, sizeof(out)) && strcmp(out, "t") == 0);
    CHECK(!local_mode_bearer("Basic abc", out, sizeof(out)) && out[0] == '\0');
    CHECK(!local_mode_bearer("Bearerabc", out, sizeof(out)));
    CHECK(!local_mode_bearer("Bearer ", out, sizeof(out)));
    CHECK(!local_mode_bearer("Bearer    ", out, sizeof(out)));
    CHECK(!local_mode_bearer("", out, sizeof(out)));
    CHECK(!local_mode_bearer(NULL, out, sizeof(out)));
    char tiny[4];
    CHECK(!local_mode_bearer("Bearer abcd", tiny, sizeof(tiny)) && tiny[0] == '\0');
    CHECK(local_mode_bearer("Bearer abc", tiny, sizeof(tiny)) && strcmp(tiny, "abc") == 0);
}

static void test_routes(void)
{
    local_why_t why = LOCAL_WHY_OK;
    CHECK(local_mode_grokbot_route(true, true, TS_GROKY, &why) == LOCAL_ROUTE_DIRECT && why == LOCAL_WHY_OK);
    CHECK(local_mode_grokbot_route(false, true, TS_GROKY, &why) == LOCAL_ROUTE_NONE &&
          why == LOCAL_WHY_NO_URL);
    CHECK(local_mode_grokbot_route(true, false, TS_GROKY, &why) == LOCAL_ROUTE_NONE &&
          why == LOCAL_WHY_NO_AUTH);
    CHECK(local_mode_grokbot_route(true, true, 0, &why) == LOCAL_ROUTE_NONE &&
          why == LOCAL_WHY_NO_TAILNET);
    CHECK(local_mode_grokbot_route(true, true, LAN_GROKY, &why) == LOCAL_ROUTE_NONE &&
          why == LOCAL_WHY_NO_TAILNET);
    CHECK(local_mode_grokbot_route(true, true, TS_GROKY, NULL) == LOCAL_ROUTE_DIRECT);

    CHECK(local_mode_voice_route(false, &why) == LOCAL_ROUTE_NONE && why == LOCAL_WHY_NO_KEY);
    CHECK(local_mode_voice_route(true, &why) == LOCAL_ROUTE_DIRECT && why == LOCAL_WHY_OK);
    CHECK(strcmp(local_mode_why_name(LOCAL_WHY_NO_TAILNET), "no_tailnet") == 0);
}

static int parse(const char *s, local_mode_req_t *r, const char **why)
{
    return local_mode_parse(s, strlen(s), r, why);
}

static void test_parse(void)
{
    local_mode_req_t r;
    const char *why = NULL;
    CHECK(parse("{\"grokbot_direct\":true}", &r, &why) == 400 && strcmp(why, "name") == 0);
    CHECK(parse("{\"voice_direct\":false}", &r, &why) == 400 && strcmp(why, "name") == 0);
    CHECK(parse("{\"timers_local\":true}", &r, &why) == 400 && strcmp(why, "name") == 0);
    CHECK(parse("{\"action\":\"grokbot_test\"}", &r, &why) == 0 && r.action == LOCAL_ACTION_GROKBOT_TEST);
    CHECK(parse("{\"notes_local\":true,\"action\":\"voice_test\"}", &r, &why) == 0 &&
          r.action == LOCAL_ACTION_VOICE_TEST && r.notes_local);

    CHECK(parse("{}", &r, &why) == 400 && strcmp(why, "empty") == 0);
    CHECK(parse("", &r, &why) == 400);
    CHECK(parse("[]", &r, &why) == 400 && strcmp(why, "json") == 0);
    CHECK(parse("{\"xai_api_key\":\"k\"}", &r, &why) == 400 && strcmp(why, "name") == 0);
    CHECK(parse("{\"action\":\"reboot\"}", &r, &why) == 400 && strcmp(why, "value") == 0);
    CHECK(parse("{\"action\":true}", &r, &why) == 400 && strcmp(why, "value") == 0);
    CHECK(parse("{\"action\":\"voice_test\",\"action\":\"voice_test\"}", &r, &why) == 400 &&
          strcmp(why, "duplicate") == 0);
    CHECK(parse("{\"notes_local\":true,\"bogus\":1}", &r, &why) == 400 && !r.has_notes_local);
    CHECK(parse("{\"notes_local\":true} trailing", &r, &why) == 400 && !r.has_notes_local);
    CHECK(parse("{\"notes_local\":true", &r, &why) == 400);
    CHECK(parse("{\"notes_local\":true,}", &r, &why) == 400);
    CHECK(parse("{\"notes\\u005flocal\":true}", &r, &why) == 400);
    CHECK(parse("{\"notes_local\":truex}", &r, &why) == 400);
    char big[LOCAL_BODY_MAX + 8];
    memset(big, ' ', sizeof(big));
    memcpy(big, "{\"notes_local\":true}", 20);
    CHECK(local_mode_parse(big, LOCAL_BODY_MAX, &r, &why) == 0);
    CHECK(local_mode_parse(big, LOCAL_BODY_MAX + 1, &r, &why) == 400);
    const char cut[] = "{\"notes_local\":true}XYZ";
    CHECK(local_mode_parse(cut, 20, &r, &why) == 0 && r.notes_local);
    CHECK(local_mode_parse(NULL, 4, &r, &why) == 400);

    memset(&r, 0, sizeof(r));
    CHECK(parse("{\"notes_local\":true}", &r, &why) == 0);
    CHECK(r.has_notes_local && r.notes_local);
    CHECK(parse("{\"notes_local\":false}", &r, &why) == 0);
    CHECK(r.has_notes_local && !r.notes_local);
    CHECK(parse("{\"notes_local\":\"on\"}", &r, &why) == 400 && strcmp(why, "value") == 0 &&
          !r.has_notes_local);
    CHECK(parse("{\"notes_local\":1}", &r, &why) == 400 && strcmp(why, "value") == 0);
    CHECK(parse("{\"notes_local\":true,\"notes_local\":false}", &r, &why) == 400 &&
          strcmp(why, "duplicate") == 0);
    CHECK(parse("{\"notes\":true}", &r, &why) == 400 && strcmp(why, "name") == 0);
    CHECK(parse("{\"action\":\"voice_test\"}", &r, &why) == 0 && !r.has_notes_local);

    memset(&r, 0, sizeof(r));
    CHECK(parse("{\"settings_local\":true}", &r, &why) == 400 && strcmp(why, "name") == 0);
    CHECK(parse("{\"settings\":true}", &r, &why) == 400 && strcmp(why, "name") == 0);
}

static void test_status(void)
{
    local_mode_status_t st;
    memset(&st, 0, sizeof(st));
    st.key_bits = (1u << KEY_SETUP_XAI_API_KEY) | (1u << KEY_SETUP_GROKBOT_WEBHOOK_URL);
    st.tailnet_ip = TS_GROKY;
    st.voice_route = LOCAL_ROUTE_DIRECT;
    st.voice_why = LOCAL_WHY_OK;
    st.grokbot_route = LOCAL_ROUTE_NONE;
    st.grokbot_why = LOCAL_WHY_NO_URL;
    st.grokbot_test_status = 202;
    st.voice_test = "pass";
    st.voice_test_deltas = 7;
    st.voice_test_bytes = 48000;
    snprintf(st.tailnet_name, sizeof(st.tailnet_name), "groky.example-tailnet.ts.net");
    char out[LOCAL_STATUS_JSON_MAX];
    int n = local_mode_status_json(&st, out, sizeof(out));
    CHECK(n > 0 && (size_t)n == strlen(out));
    CHECK(strstr(out, "\"notes_local\":false,\"grokbot_route\"") != NULL);
    CHECK(strstr(out, "grokbot_direct") == NULL && strstr(out, "voice_direct") == NULL &&
          strstr(out, "timers_local") == NULL);
    CHECK(strstr(out, "\"tailnet_name\":\"groky.example-tailnet.ts.net\"") != NULL);
    CHECK(strstr(out, "\"voice_route\":\"direct\"") != NULL);
    CHECK(strstr(out, "\"grokbot_route\":\"none\",\"grokbot_why\":\"no_webhook_url\"") != NULL);
    CHECK(strstr(out, "\"tailnet_ip\":\"100.90.8.9\"") != NULL);
    CHECK(strstr(out, "\"keys\":{\"xai_api_key\":true,") != NULL);
    CHECK(strstr(out, "\"grokbot_test_status\":202") != NULL);
    CHECK(strstr(out, "\"voice_test\":{\"state\":\"pass\",\"deltas\":7,\"bytes\":48000}") != NULL);
    CHECK(out[0] == '{' && out[n - 1] == '}');
    st.tailnet_ip = 0;
    st.voice_test = NULL;
    st.tailnet_name[0] = '\0';
    n = local_mode_status_json(&st, out, sizeof(out));
    CHECK(n > 0 && strstr(out, "\"tailnet_ip\":\"\"") != NULL && strstr(out, "\"state\":\"idle\"") != NULL);
    CHECK(strstr(out, "\"tailnet_name\":\"\"") != NULL && strstr(out, "\"notes_local\":false") != NULL);
    st.settings.notes_local = true;
    n = local_mode_status_json(&st, out, sizeof(out));
    CHECK(n > 0 && strstr(out, "\"notes_local\":true") != NULL);
    st.settings.notes_local = false;
    /* A name that is not a clean hostname is never echoed into the JSON. */
    snprintf(st.tailnet_name, sizeof(st.tailnet_name), "a\"b.ts.net");
    n = local_mode_status_json(&st, out, sizeof(out));
    CHECK(n > 0 && strstr(out, "\"tailnet_name\":\"\"") != NULL);
    /* The longest valid name still fits LOCAL_STATUS_JSON_MAX, with every
     * other field at its widest. */
    memset(st.tailnet_name, 0, sizeof(st.tailnet_name));
    for (int i = 0; i < 253; i++) {
        st.tailnet_name[i] = (i % 62 == 61) ? '.' : 'a';
    }
    st.tailnet_ip = IP4(100, 127, 255, 255);
    st.key_bits = 0xffffffffu;
    st.grokbot_why = LOCAL_WHY_NO_AUTH;
    st.voice_why = LOCAL_WHY_NO_TAILNET;
    st.grokbot_test_status = -2147483647 - 1;
    st.voice_test = "running";
    st.voice_test_deltas = 4294967295u;
    st.voice_test_bytes = 4294967295u;
    st.compiled_speak_token = true;
    st.settings.notes_local = true;
    n = local_mode_status_json(&st, out, sizeof(out));
    CHECK(n > 0 && strstr(out, st.tailnet_name) != NULL && strstr(out, "\"notes_local\":true") != NULL);
    CHECK(local_mode_status_json(&st, out, 40) == -1);
    CHECK(local_mode_status_json(NULL, out, sizeof(out)) == -1);
}

static void test_callback_url(void)
{
    char out[LOCAL_CALLBACK_URL_MAX];
    CHECK(local_mode_callback_url(TS_GROKY, 80, out, sizeof(out)) > 0 &&
          strcmp(out, "http://100.90.8.9/v1/grokbot/callback") == 0);
    CHECK(local_mode_callback_url(TS_GROKY, 8080, out, sizeof(out)) > 0 &&
          strcmp(out, "http://100.90.8.9:8080/v1/grokbot/callback") == 0);
    CHECK(local_mode_callback_url(IP4(100, 127, 255, 255), 65535, out, sizeof(out)) > 0);
    CHECK(local_mode_callback_url(0, 80, out, sizeof(out)) == -1 && out[0] == '\0');
    CHECK(local_mode_callback_url(TS_GROKY, 0, out, sizeof(out)) == -1);
    CHECK(local_mode_callback_url(TS_GROKY, 80, out, 10) == -1 && out[0] == '\0');
}

/* The callback URL names Groky by its MagicDNS name when known,
 * because the Grok Bot routine only calls back to *.ts.net names. */
static void test_callback_url_for(void)
{
    char out[LOCAL_CALLBACK_URL_MAX];
    bool by_name = true;
    /* Name known: the name (trailing dot dropped, lowercased). */
    CHECK(local_mode_callback_url_for("groky.example-tailnet.ts.net.", TS_GROKY, 80, out, sizeof(out), &by_name) > 0 &&
          by_name && strcmp(out, "http://groky.example-tailnet.ts.net/v1/grokbot/callback") == 0);
    CHECK(local_mode_callback_url_for("Groky.Example-Tailnet.TS.net", TS_GROKY, 80, out, sizeof(out), &by_name) > 0 &&
          by_name && strcmp(out, "http://groky.example-tailnet.ts.net/v1/grokbot/callback") == 0);
    /* Port only when not 80. */
    CHECK(local_mode_callback_url_for("groky.example-tailnet.ts.net", TS_GROKY, 8080, out, sizeof(out), &by_name) > 0 &&
          by_name && strcmp(out, "http://groky.example-tailnet.ts.net:8080/v1/grokbot/callback") == 0);
    /* The name does not need the tailnet IP. */
    CHECK(local_mode_callback_url_for("groky.example-tailnet.ts.net", 0, 80, out, sizeof(out), &by_name) > 0 &&
          by_name);
    /* Unknown or invalid name: the IP, exactly as before. */
    const char *bad[] = {NULL, "", ".", "groky", "http://groky.example-tailnet.ts.net",
                         "groky.example-tailnet.ts.net:80", "groky.example-tailnet.ts.net/x", "100.90.8.9",
                         "-groky.ts.net", "groky..ts.net", "gro ky.ts.net", "groky_1.ts.net"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        by_name = true;
        CHECK(local_mode_callback_url_for(bad[i], TS_GROKY, 80, out, sizeof(out), &by_name) > 0 && !by_name &&
              strcmp(out, "http://100.90.8.9/v1/grokbot/callback") == 0);
    }
    CHECK(local_mode_callback_url_for(NULL, TS_GROKY, 8080, out, sizeof(out), NULL) > 0 &&
          strcmp(out, "http://100.90.8.9:8080/v1/grokbot/callback") == 0);
    /* Neither name nor IP. */
    CHECK(local_mode_callback_url_for("", 0, 80, out, sizeof(out), &by_name) == -1 && out[0] == '\0' && !by_name);
    /* Bad port, buffer too small: -1 and "" (no silent fallback to the IP). */
    CHECK(local_mode_callback_url_for("groky.example-tailnet.ts.net", TS_GROKY, 0, out, sizeof(out), &by_name) == -1 &&
          !by_name);
    CHECK(local_mode_callback_url_for("groky.example-tailnet.ts.net", TS_GROKY, 70000, out, sizeof(out), &by_name) ==
          -1);
    CHECK(local_mode_callback_url_for("groky.example-tailnet.ts.net", TS_GROKY, 80, out, 20, &by_name) == -1 &&
          out[0] == '\0' && !by_name);
    const char *exact = "http://groky.example-tailnet.ts.net/v1/grokbot/callback";
    CHECK(local_mode_callback_url_for("groky.example-tailnet.ts.net", TS_GROKY, 80, out, strlen(exact), NULL) == -1);
    CHECK(local_mode_callback_url_for("groky.example-tailnet.ts.net", TS_GROKY, 80, out, strlen(exact) + 1, NULL) ==
          (int)strlen(exact));
    CHECK(local_mode_callback_url_for("groky.example-tailnet.ts.net", TS_GROKY, 80, NULL, 64, NULL) == -1);
    /* The longest valid name with the longest port fits LOCAL_CALLBACK_URL_MAX. */
    char longest[254];
    memset(longest, 0, sizeof(longest));
    for (int i = 0; i < 253; i++) {
        longest[i] = (i % 62 == 61) ? '.' : 'a';
    }
    CHECK(local_mode_callback_url_for(longest, TS_GROKY, 65535, out, sizeof(out), &by_name) > 0 && by_name);
    /* And the webhook body carries it. */
    char body[1024];
    CHECK(local_mode_callback_url_for("groky.example-tailnet.ts.net.", TS_GROKY, 80, out, sizeof(out), NULL) > 0);
    CHECK(local_mode_grokbot_body("call_1", "hi", out, body, sizeof(body)) > 0 &&
          strstr(body, "\"callback_url\":\"http://groky.example-tailnet.ts.net/v1/grokbot/callback\"") != NULL);
}

static void test_grokbot_body(void)
{
    char out[512];
    int n = local_mode_grokbot_body("call_1", "what's \"up\"\nnext", "http://100.90.8.9/v1/grokbot/callback",
                                    out, sizeof(out));
    CHECK(n > 0 && (size_t)n == strlen(out));
    CHECK(strcmp(out, "{\"request_id\":\"call_1\",\"text\":\"what's \\\"up\\\"\\nnext\","
                      "\"context\":{\"source\":\"groky\"},"
                      "\"callback_url\":\"http://100.90.8.9/v1/grokbot/callback\"}") == 0);
    CHECK(local_mode_grokbot_body("c", "", "http://x/", out, sizeof(out)) == -1);
    CHECK(local_mode_grokbot_body("c", "t", "", out, sizeof(out)) == -1);
    CHECK(local_mode_grokbot_body(NULL, "t", "u", out, sizeof(out)) == -1);
    CHECK(local_mode_grokbot_body("c", "t", "u", out, 20) == -1 && out[0] == '\0');
}

static void test_ack(void)
{
    char out[300];
    CHECK(local_mode_ask_ack("call_9", 202, out, sizeof(out)) > 0);
    /* The same contract as any accepted ask: no extra reply. */
    CHECK(voice_turn_ask_accepted(202, out));
    CHECK(!voice_turn_tool_wants_reply("ask_grok_bot", voice_turn_ask_accepted(202, out)));
    CHECK(strstr(out, "\"request_id\":\"call_9\"") != NULL);
    CHECK(strstr(out, "\"function_call_output\":\"") != NULL);
    CHECK(local_mode_ask_ack("call_9", 200, out, sizeof(out)) > 0);
    CHECK(local_mode_ask_ack("call_9", 401, out, sizeof(out)) == -1 && out[0] == '\0');
    CHECK(local_mode_ask_ack("call_9", 500, out, sizeof(out)) == -1);
    CHECK(local_mode_ask_ack("call_9", 0, out, sizeof(out)) == -1);
    CHECK(local_mode_ask_ack("call_9", -1, out, sizeof(out)) == -1);
    CHECK(local_mode_ask_ack("call_9", 200, out, 30) == -1);
}

static void test_sig(void)
{
    /* RFC 4231 test case 2 HMAC-SHA-256 ("Jefe", "what do ya want for nothing?"). */
    static const uint8_t mac[32] = {0x5b, 0xdc, 0xc1, 0x46, 0xbf, 0x60, 0x75, 0x4e, 0x6a, 0x04, 0x24,
                                    0x26, 0x08, 0x95, 0x75, 0xc7, 0x5a, 0x00, 0x3f, 0x08, 0x9d, 0x27,
                                    0x39, 0x83, 0x9d, 0xec, 0x58, 0xb9, 0x64, 0xec, 0x38, 0x43};
    char out[80];
    CHECK(local_mode_sig_header(mac, out, sizeof(out)) == 71);
    CHECK(strcmp(out, "sha256=5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843") == 0);
    CHECK(local_mode_sig_header(mac, out, 71) == -1);
}

static void test_callback_line(void)
{
    char out[128];
    CHECK(local_mode_callback_line("It is sunny.", "ok", out, sizeof(out)) &&
          strcmp(out, "GROKY_SAY: It is sunny.") == 0);
    CHECK(voice_turn_classify_speak(out) == VOICE_SPEAK_FORCE);
    CHECK(local_mode_callback_line("  Hi", NULL, out, sizeof(out)) && strcmp(out, "GROKY_SAY: Hi") == 0);
    CHECK(local_mode_callback_line("GROKY_SAY: Already.", "done", out, sizeof(out)) &&
          strcmp(out, "GROKY_SAY: Already.") == 0);
    CHECK(!local_mode_callback_line("", "ok", out, sizeof(out)) && out[0] == '\0');
    CHECK(!local_mode_callback_line(NULL, NULL, out, sizeof(out)));
    CHECK(!local_mode_callback_line(" \n", "", out, sizeof(out)));
    CHECK(local_mode_callback_line("", "error", out, sizeof(out)) &&
          voice_turn_classify_speak(out) == VOICE_SPEAK_FORCE);
    CHECK(local_mode_callback_line(NULL, "timeout", out, sizeof(out)));
    char small[16];
    CHECK(local_mode_callback_line("A long answer here", "ok", small, sizeof(small)) &&
          strlen(small) == sizeof(small) - 1);
}

static void test_xai_url(void)
{
    char out[128];
    CHECK(local_mode_xai_ws_url("grok-voice-latest", out, sizeof(out)) > 0 &&
          strcmp(out, "wss://api.grok.com/v1/realtime?model=grok-voice-latest") == 0);
    CHECK(local_mode_xai_ws_url("grok-voice-3.0", out, sizeof(out)) > 0);
    CHECK(local_mode_xai_ws_url("a&b=c", out, sizeof(out)) == -1 && out[0] == '\0');
    CHECK(local_mode_xai_ws_url("a b", out, sizeof(out)) == -1);
    CHECK(local_mode_xai_ws_url("", out, sizeof(out)) == -1);
    CHECK(local_mode_xai_ws_url(NULL, out, sizeof(out)) == -1);
    CHECK(local_mode_xai_ws_url("grok-voice-latest", out, 20) == -1);
    CHECK(strcmp(LOCAL_XAI_SECRET_URL, "https://api.grok.com/v1/realtime/client_secrets") == 0);
    CHECK(strcmp(LOCAL_XAI_SECRET_BODY, "{\"expires_after\":{\"seconds\":300}}") == 0);
}

static void test_admin_auth(void)
{
    local_auth_in_t in = in_of(TS_PEER, TS_GROKY);
    CHECK(local_mode_admin_auth(NULL) == LOCAL_AUTH_NONE);
    CHECK(local_mode_admin_auth(&in) == LOCAL_AUTH_NONE);
    in.compiled_ok = true;
    CHECK(local_mode_admin_auth(&in) == LOCAL_AUTH_COMPILED);
    in = in_of(LAN_PEER, LAN_GROKY);
    in.compiled_ok = true;
    CHECK(local_mode_admin_auth(&in) == LOCAL_AUTH_NONE);
    in = in_of(TS_PEER, TS_GROKY);
    in.setup_ok = true;
    CHECK(local_mode_admin_auth(&in) == LOCAL_AUTH_SETUP);
    in = in_of(LAN_PEER, LAN_GROKY);
    in.setup_ok = true;
    CHECK(local_mode_admin_auth(&in) == LOCAL_AUTH_NONE);
    in = in_of(LAN_PEER, TS_GROKY);
    in.setup_ok = true;
    CHECK(local_mode_admin_auth(&in) == LOCAL_AUTH_NONE);
    in = in_of(TS_PEER, LAN_GROKY);
    in.setup_ok = true;
    CHECK(local_mode_admin_auth(&in) == LOCAL_AUTH_NONE);
    in = in_of(IP4(203, 0, 113, 5), TS_GROKY);
    in.setup_ok = true;
    CHECK(local_mode_admin_auth(&in) == LOCAL_AUTH_NONE);
    in = in_of(TS_PEER, TS_GROKY);
    in.stored_ok = true;
    CHECK(local_mode_admin_auth(&in) == LOCAL_AUTH_NONE);
    in.webhook_ok = true;
    CHECK(local_mode_admin_auth(&in) == LOCAL_AUTH_NONE);
    in = in_of(LAN_PEER, LAN_GROKY);
    in.stored_ok = true;
    CHECK(local_mode_admin_auth(&in) == LOCAL_AUTH_NONE);
}

static void test_grokbot_body_ctx(void)
{
    char out[1024];
    const char *cb = "http://100.90.8.9/v1/grokbot/callback";
    local_grokbot_ctx_t ctx = {
        .device = "Groky",
        .transcript = "is the \"pool\" open",
        .history_json = "[{\"role\":\"user\",\"text\":\"hi\"}]",
    };
    int n = local_mode_grokbot_body_ctx("call_1", "Is the pool open?", cb, &ctx, out, sizeof(out));
    CHECK(n > 0 && (size_t)n == strlen(out));
    CHECK(strcmp(out, "{\"request_id\":\"call_1\",\"text\":\"Is the pool open?\","
                      "\"context\":{\"source\":\"groky\",\"device\":\"Groky\","
                      "\"transcript\":\"is the \\\"pool\\\" open\","
                      "\"history\":[{\"role\":\"user\",\"text\":\"hi\"}]},"
                      "\"callback_url\":\"http://100.90.8.9/v1/grokbot/callback\"}") == 0);
    CHECK(strstr(out, "\"kind\"") == NULL);
    local_grokbot_ctx_t follow = {
        .kind = "followup",
        .device = "Groky",
    };
    n = local_mode_grokbot_body_ctx("call_1", "the blue one", cb, &follow, out, sizeof(out));
    CHECK(n > 0 && strstr(out, "{\"request_id\":\"call_1\",\"text\":\"the blue one\",\"kind\":\"followup\","
                               "\"context\":{\"source\":\"groky\",\"device\":\"Groky\"},") == out);
    follow.status = "no_reply";
    n = local_mode_grokbot_body_ctx("call_1", "", cb, &follow, out, sizeof(out));
    CHECK(n > 0 && strstr(out, "\"text\":\"\",\"kind\":\"followup\",\"status\":\"no_reply\",") != NULL);
    local_grokbot_ctx_t bad_hist = {
        .history_json = "{\"not\":\"a list\"}",
    };
    n = local_mode_grokbot_body_ctx("c", "t", cb, &bad_hist, out, sizeof(out));
    CHECK(n > 0 && strstr(out, "history") == NULL && strstr(out, "\"context\":{\"source\":\"groky\"}") != NULL);
    CHECK(local_mode_grokbot_body_ctx("c", "", cb, &ctx, out, sizeof(out)) == -1 && out[0] == '\0');
    CHECK(local_mode_grokbot_body_ctx("c", "t", "", &ctx, out, sizeof(out)) == -1);
    CHECK(local_mode_grokbot_body_ctx(NULL, "t", cb, &ctx, out, sizeof(out)) == -1);
    CHECK(local_mode_grokbot_body_ctx("c", "t", cb, &ctx, out, 60) == -1 && out[0] == '\0');
    char plain[512];
    char same[512];
    CHECK(local_mode_grokbot_body_ctx("c", "t", cb, NULL, plain, sizeof(plain)) > 0 &&
          local_mode_grokbot_body("c", "t", cb, same, sizeof(same)) > 0 && strcmp(plain, same) == 0);
}

static void test_parse_quiet(void)
{
    local_mode_req_t r;
    const char *why = NULL;
    CHECK(parse("{\"quiet_hours\":false}", &r, &why) == 0 && r.has_quiet_hours && !r.quiet_hours &&
          !r.has_quiet_start && !r.has_quiet_end);
    CHECK(parse("{\"quiet_hours\":true,\"quiet_start\":\"21:30\",\"quiet_end\":\"6:45\"}", &r, &why) == 0 &&
          r.quiet_hours && r.has_quiet_start && r.quiet_start_min == 21 * 60 + 30 && r.has_quiet_end &&
          r.quiet_end_min == 6 * 60 + 45);
    CHECK(parse("{\"quiet_start\":\"25:00\"}", &r, &why) == 400 && strcmp(why, "value") == 0 &&
          !r.has_quiet_start);
    CHECK(parse("{\"quiet_start\":2200}", &r, &why) == 400 && strcmp(why, "value") == 0);
    CHECK(parse("{\"quiet_end\":\"07:00\",\"quiet_end\":\"08:00\"}", &r, &why) == 400 &&
          strcmp(why, "duplicate") == 0);
    CHECK(parse("{\"quiet_hours\":\"yes\"}", &r, &why) == 400 && strcmp(why, "value") == 0);
}

static void test_status_quiet(void)
{
    local_mode_status_t st;
    memset(&st, 0, sizeof(st));
    st.quiet_on = true;
    st.quiet_start_min = 22 * 60;
    st.quiet_end_min = 7 * 60;
    st.quiet_now = true;
    st.pushes_waiting = 2;
    st.ota_image = "pending_verify";
    char out[LOCAL_STATUS_JSON_MAX];
    int n = local_mode_status_json(&st, out, sizeof(out));
    CHECK(n > 0 && strstr(out, "\"quiet_hours\":{\"on\":true,\"start\":\"22:00\",\"end\":\"07:00\",\"now\":true}") != NULL);
    CHECK(strstr(out, "\"pushes_waiting\":2,\"ota_image\":\"pending_verify\"}") != NULL);
    st.ota_image = NULL;
    n = local_mode_status_json(&st, out, sizeof(out));
    CHECK(n > 0 && strstr(out, "\"ota_image\":\"unknown\"") != NULL);
}

int main(void)
{
    test_speak_auth();
    test_callback_auth();
    test_bearer();
    test_routes();
    test_parse();
    test_status();
    test_callback_url();
    test_callback_url_for();
    test_grokbot_body();
    test_ack();
    test_sig();
    test_callback_line();
    test_xai_url();
    test_admin_auth();
    test_grokbot_body_ctx();
    test_parse_quiet();
    test_status_quiet();
    if (g_fail != 0) {
        fprintf(stderr, "test_local_mode: %d of %d checks failed\n", g_fail, g_checks);
        return 1;
    }
    printf("test_local_mode: %d checks passed\n", g_checks);
    return 0;
}
