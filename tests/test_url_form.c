/* SoftAP form parsing. gcc -Wall -Werror -I main tests/test_url_form.c main/url_form.c */
#include "url_form.h"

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

int main(void)
{
    char buf[128];
    snprintf(buf, sizeof(buf), "My+Home%%20Wi%%2DFi");
    url_form_decode(buf);
    expect("plus and %XX decode", strcmp(buf, "My Home Wi-Fi") == 0);
    snprintf(buf, sizeof(buf), "a%%zzb%%4");
    url_form_decode(buf);
    expect("broken escapes are kept", strcmp(buf, "a%zzb%4") == 0);
    snprintf(buf, sizeof(buf), "%%");
    url_form_decode(buf);
    expect("a lone percent is kept", strcmp(buf, "%") == 0);
    snprintf(buf, sizeof(buf), "p%%40ss%%26word%%3D1");
    url_form_decode(buf);
    expect("@ & = decode inside a value", strcmp(buf, "p@ss&word=1") == 0);
    snprintf(buf, sizeof(buf), "%%E2%%9C%%93");
    url_form_decode(buf);
    expect("UTF-8 bytes decode", strcmp(buf, "\xE2\x9C\x93") == 0);
    url_form_decode(NULL);

    const char *body = "pop=abc&pick=Cafe&pickle=no&ssid=My+Net&password=p%40ss%26x&url=http%3A%2F%2Fgroky.local%3A8787";
    char out[64];
    expect("ssid", url_form_value(body, "ssid", out, sizeof(out)) && strcmp(out, "My Net") == 0);
    expect("password keeps & and @", url_form_value(body, "password", out, sizeof(out)) && strcmp(out, "p@ss&x") == 0);
    expect("pick is not confused with pickle", url_form_value(body, "pick", out, sizeof(out)) && strcmp(out, "Cafe") == 0);
    expect("pickle", url_form_value(body, "pickle", out, sizeof(out)) && strcmp(out, "no") == 0);
    expect("URL decodes", url_form_value(body, "url", out, sizeof(out)) &&
                              strcmp(out, "http://groky.local:8787") == 0);
    expect("first field", url_form_value(body, "pop", out, sizeof(out)) && strcmp(out, "abc") == 0);
    expect("missing key", !url_form_value(body, "nope", out, sizeof(out)) && out[0] == '\0');
    expect("key must be a whole field name", !url_form_value("xssid=1", "ssid", out, sizeof(out)));
    expect("key inside a value is not a field", !url_form_value("a=ssid=1", "ssid", out, sizeof(out)));
    expect("empty value", url_form_value("ssid=&b=2", "ssid", out, sizeof(out)) && out[0] == '\0');
    char tiny[5];
    expect("long value is cut", url_form_value("ssid=abcdefgh", "ssid", tiny, sizeof(tiny)) && strcmp(tiny, "abcd") == 0);
    expect("NULL body is safe", !url_form_value(NULL, "ssid", out, sizeof(out)));
    expect("empty key is rejected", !url_form_value(body, "", out, sizeof(out)));

    char esc[64];
    url_form_html_escape("<a href=\"x\">'&'</a>", esc, sizeof(esc));
    expect("html escape", strcmp(esc, "&lt;a href=&quot;x&quot;&gt;&#39;&amp;&#39;&lt;/a&gt;") == 0);
    char small[8];
    url_form_html_escape("ab&cd", small, sizeof(small));
    expect("escape never splits an entity", strcmp(small, "ab&amp;") == 0);
    url_form_html_escape("abcdefghijk", small, sizeof(small));
    expect("escape truncates and terminates", strlen(small) == sizeof(small) - 1);
    url_form_html_escape(NULL, small, sizeof(small));
    expect("NULL escapes to empty", small[0] == '\0');
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("url_form ok\n");
    return 0;
}
