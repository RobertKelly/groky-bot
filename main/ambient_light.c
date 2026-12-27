#include "ambient_light.h"

#include <stdio.h>

#define COUNTS_LOW 100
#define COUNTS_HIGH 10000

/* The correction polynomial climbs without limit past this, so brighter
 * light (direct sun) reads as the value here, about 14,800 lx. */
#define RAW_LUX_MAX 10000.0f
/* Below this the correction is under 1 %. */
#define RAW_LUX_LINEAR 100.0f

static const struct {
    uint8_t gain_bits; /* ALS_CONF bits 12:11 */
    float lux_per_count;
} RANGES[AMBIENT_RANGES] = {
    {2, 0.5376f}, /* x1/8 */
    {3, 0.2688f}, /* x1/4 */
    {0, 0.0672f}, /* x1 */
    {1, 0.0336f}, /* x2 */
};

static int clamp_range(int range)
{
    if (range < 0) {
        return 0;
    }
    return range < AMBIENT_RANGES ? range : AMBIENT_RANGES - 1;
}

uint16_t ambient_light_conf(int range)
{
    return (uint16_t)(RANGES[clamp_range(range)].gain_bits << 11);
}

int ambient_light_next_range(int range, uint16_t counts)
{
    range = clamp_range(range);
    if (counts <= COUNTS_LOW) {
        return clamp_range(range + 1);
    }
    if (counts > COUNTS_HIGH) {
        return clamp_range(range - 1);
    }
    return range;
}

uint32_t ambient_light_lux_x10(int range, uint16_t counts)
{
    float x = (float)counts * RANGES[clamp_range(range)].lux_per_count;
    if (x > RAW_LUX_MAX) {
        x = RAW_LUX_MAX;
    }
    if (x > RAW_LUX_LINEAR) {
        x = (((6.0135e-13f * x - 9.3924e-9f) * x + 8.1488e-5f) * x + 1.0023f) * x;
    }
    return (uint32_t)(x * 10.0f + 0.5f);
}

int ambient_light_json(const ambient_light_t *light, char *out, size_t cap)
{
    static const char *const NAMES[] = {"starting", "none", "ok", "error"};
    int n;
    if (light == NULL || out == NULL || cap == 0) {
        return -1;
    }
    if (light->state == AMBIENT_LIGHT_OK) {
        n = snprintf(out, cap, "{\"sensor\":\"ok\",\"lux\":%lu.%lu}", (unsigned long)(light->lux_x10 / 10),
                     (unsigned long)(light->lux_x10 % 10));
    } else {
        n = snprintf(out, cap, "{\"sensor\":\"%s\",\"lux\":null}", NAMES[light->state]);
    }
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}
