#include "ambient_light.h"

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

static int near_x10(uint32_t got, double lux, double tolerance)
{
    double diff = (double)got / 10.0 - lux;
    return diff <= tolerance && diff >= -tolerance;
}

/* The range the task ends on when it starts at the bottom in steady light. */
static int settle(double raw_lux, uint16_t *counts)
{
    static const double LUX_PER_COUNT[AMBIENT_RANGES] = {0.5376, 0.2688, 0.0672, 0.0336};
    int range = 0;
    for (int i = 0; i < 8; i++) {
        double c = raw_lux / LUX_PER_COUNT[range];
        *counts = c > 65535.0 ? 65535 : (uint16_t)(c + 0.5);
        int next = ambient_light_next_range(range, *counts);
        if (next == range) {
            return range;
        }
        range = next;
    }
    return -1;
}

static void test_registers(void)
{
    expect("gain x1/8 is 10b in bits 12:11", ambient_light_conf(0) == 0x1000);
    expect("gain x1/4 is 11b", ambient_light_conf(1) == 0x1800);
    expect("gain x1 is 00b", ambient_light_conf(2) == 0x0000);
    expect("gain x2 is 01b", ambient_light_conf(3) == 0x0800);
}

static void test_ranges(void)
{
    expect("a good count keeps the range", ambient_light_next_range(1, 5000) == 1);
    expect("a low count goes more sensitive", ambient_light_next_range(1, 100) == 2);
    expect("a high count goes less sensitive", ambient_light_next_range(1, 10001) == 0);
    expect("darkness stays on the most sensitive range", ambient_light_next_range(3, 0) == 3);
    expect("saturation stays on the least sensitive range", ambient_light_next_range(0, 65535) == 0);

    int settled = 1;
    int close = 1;
    for (double lux = 0.0; lux < 100.0; lux += 0.1) {
        uint16_t counts = 0;
        int range = settle(lux, &counts);
        settled = settled && range >= 0;
        close = close && range >= 0 && near_x10(ambient_light_lux_x10(range, counts), lux, 0.35);
    }
    for (double lux = 100.0; lux < 40000.0; lux += 7.0) {
        uint16_t counts = 0;
        settled = settled && settle(lux, &counts) >= 0;
    }
    expect("steady light always settles on one range", settled);
    expect("room light reads back right after settling", close);
}

static void test_lux(void)
{
    expect("no light is 0 lx", ambient_light_lux_x10(3, 0) == 0);
    expect("1000 counts at gain x1 is 67.2 lx", ambient_light_lux_x10(2, 1000) == 672);
    /* Vishay's worked example: 1500 lx before correction is about 1658. */
    expect("bright light is corrected", near_x10(ambient_light_lux_x10(0, 2790), 1658.0, 3.0));

    int rising = 1;
    for (int range = 0; range < AMBIENT_RANGES; range++) {
        uint32_t last = 0;
        for (uint32_t c = 0; c <= 65535; c++) {
            uint32_t lux = ambient_light_lux_x10(range, (uint16_t)c);
            rising = rising && lux >= last;
            last = lux;
        }
    }
    expect("more counts never read as less light", rising);
    expect("direct sun is capped", near_x10(ambient_light_lux_x10(0, 65535), 14793.0, 20.0));
}

static void test_json(void)
{
    char body[AMBIENT_LIGHT_JSON_MAX];
    ambient_light_t light = {AMBIENT_LIGHT_OK, 1234};
    expect("json length", ambient_light_json(&light, body, sizeof(body)) == (int)strlen(body));
    expect("json has the lux", strcmp(body, "{\"sensor\":\"ok\",\"lux\":123.4}") == 0);
    light.lux_x10 = UINT32_MAX;
    expect("the longest number fits", ambient_light_json(&light, body, sizeof(body)) > 0);
    light.state = AMBIENT_LIGHT_NONE;
    expect("no sensor has no lux", ambient_light_json(&light, body, sizeof(body)) > 0 &&
                                       strcmp(body, "{\"sensor\":\"none\",\"lux\":null}") == 0);
    light.state = AMBIENT_LIGHT_ERROR;
    expect("a lost sensor has no lux", ambient_light_json(&light, body, sizeof(body)) > 0 &&
                                           strcmp(body, "{\"sensor\":\"error\",\"lux\":null}") == 0);
    light.state = AMBIENT_LIGHT_STARTING;
    expect("before the first reading there is no lux",
           ambient_light_json(&light, body, sizeof(body)) > 0 &&
               strcmp(body, "{\"sensor\":\"starting\",\"lux\":null}") == 0);
    expect("a short buffer is refused", ambient_light_json(&light, body, 8) < 0);
}

int main(void)
{
    test_registers();
    test_ranges();
    test_lux();
    test_json();
    if (g_failed) {
        fprintf(stderr, "%d ambient light checks failed\n", g_failed);
        return 1;
    }
    printf("ambient light checks passed\n");
    return 0;
}
