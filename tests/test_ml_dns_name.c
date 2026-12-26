/* Host test for components/microlink/src/ml_dns_name.c: the self node's
 * MagicDNS name (Node.Name) as MicroLink keeps it.
 * gcc -Wall -Werror -Wextra -I components/microlink/include tests/test_ml_dns_name.c \
 *     components/microlink/src/ml_dns_name.c */
#include "ml_dns_name.h"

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

static bool norm(const char *in, char *out)
{
    return ml_dns_name_normalize(in, out, ML_DNS_NAME_MAX);
}

static void test_good(void)
{
    char out[ML_DNS_NAME_MAX];
    /* Node.Name as the coordination server sends it: trailing dot dropped. */
    CHECK(norm("groky.example-tailnet.ts.net.", out) && strcmp(out, "groky.example-tailnet.ts.net") == 0);
    CHECK(norm("groky.example-tailnet.ts.net", out) && strcmp(out, "groky.example-tailnet.ts.net") == 0);
    /* Lowercased. */
    CHECK(norm("Groky.Example-Tailnet.TS.NET.", out) && strcmp(out, "groky.example-tailnet.ts.net") == 0);
    CHECK(norm("groky-2.tail0a1b2.ts.net.", out) && strcmp(out, "groky-2.tail0a1b2.ts.net") == 0);
    CHECK(norm("a.b", out) && strcmp(out, "a.b") == 0);
    CHECK(norm("1groky.example.com", out));
    /* 63-character label is fine, 64 is not. */
    char name[300];
    memset(name, 'a', 63);
    strcpy(name + 63, ".ts.net");
    CHECK(norm(name, out));
    memset(name, 'a', 64);
    strcpy(name + 64, ".ts.net");
    CHECK(!norm(name, out) && out[0] == '\0');
    /* 253 characters is fine (254 with the trailing dot), 254 is not. */
    memset(name, 0, sizeof(name));
    for (int i = 0; i < 253; i++) {
        name[i] = (i % 62 == 61) ? '.' : 'a';
    }
    CHECK(strlen(name) == 253 && norm(name, out) && strlen(out) == 253);
    name[253] = '.';
    CHECK(norm(name, out) && strlen(out) == 253);
    name[253] = 'a';
    CHECK(!norm(name, out));
}

static void test_bad(void)
{
    char out[ML_DNS_NAME_MAX];
    const char *bad[] = {
        NULL, "", ".", "..", "groky", "groky.", ".groky.ts.net", "groky..ts.net", "groky.ts.net..",
        "-groky.ts.net", "groky-.ts.net", "groky.ts.net-", "groky.-ts.net",
        "http://groky.ts.net", "groky.ts.net:80", "groky.ts.net/v1", "groky.ts.net?x", "user@groky.ts.net",
        "gro ky.ts.net", "groky_1.ts.net", "groky.ts.net\n", "gr\xc3\xb6ky.ts.net",
        "100.64.0.1", "100.64.0.1.", "[fd7a::1]", "fd7a::1",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        strcpy(out, "junk");
        bool ok = norm(bad[i], out);
        CHECK(!ok && out[0] == '\0');
        if (ok) {
            fprintf(stderr, "  accepted: %s\n", bad[i] ? bad[i] : "(null)");
        }
    }
}

static void test_cap(void)
{
    char out[ML_DNS_NAME_MAX];
    const char *n = "groky.example-tailnet.ts.net.";
    size_t want = strlen("groky.example-tailnet.ts.net");
    CHECK(!ml_dns_name_normalize(n, out, want));
    CHECK(ml_dns_name_normalize(n, out, want + 1) && strlen(out) == want);
    CHECK(!ml_dns_name_normalize(n, NULL, 64));
    CHECK(!ml_dns_name_normalize(n, out, 0));
}

int main(void)
{
    test_good();
    test_bad();
    test_cap();
    if (g_fail != 0) {
        fprintf(stderr, "test_ml_dns_name: %d of %d checks failed\n", g_fail, g_checks);
        return 1;
    }
    printf("test_ml_dns_name: %d checks passed\n", g_checks);
    return 0;
}
