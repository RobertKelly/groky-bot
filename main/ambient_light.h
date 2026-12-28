#pragma once

#include <stddef.h>
#include <stdint.h>

/* VEML7700 ambient light sensor: register values, range choice, lux and
 * JSON. No ESP-IDF code, tested by tests/test_ambient_light.c. The I2C
 * task is in ambient_light_esp.c. Numbers are from Vishay's datasheet
 * (84286) and application note (84323). */

#define VEML7700_ADDR 0x10 /* 7-bit, fixed */
#define VEML7700_REG_CONF 0x00
#define VEML7700_REG_ALS 0x04
#define VEML7700_IT_MS 100 /* integration time, the same on every range */

/* Gain x1/8, x1/4, x1, x2: least to most sensitive. */
#define AMBIENT_RANGES 4
#define AMBIENT_LIGHT_JSON_MAX 48

typedef enum {
    AMBIENT_LIGHT_STARTING = 0, /* no reading yet */
    AMBIENT_LIGHT_NONE,         /* nothing answered at 0x10, or turned off */
    AMBIENT_LIGHT_OK,
    AMBIENT_LIGHT_ERROR, /* found at boot, now failing to answer */
} ambient_light_state_t;

typedef struct {
    ambient_light_state_t state;
    uint32_t lux_x10; /* tenths of a lux at the sensor, valid only in AMBIENT_LIGHT_OK */
} ambient_light_t;

/* ALS_CONF for a range: powered on, 100 ms, interrupt off. */
uint16_t ambient_light_conf(int range);

/* The range to use after this count. The same range means the count is
 * good to report; another one means switch, wait and read again. */
int ambient_light_next_range(int range, uint16_t counts);

/* Tenths of a lux, with Vishay's correction for bright light. */
uint32_t ambient_light_lux_x10(int range, uint16_t counts);

/* {"sensor":"ok","lux":123.4}. lux is null unless sensor is "ok".
 * Returns the length, or -1 when it does not fit. */
int ambient_light_json(const ambient_light_t *light, char *out, size_t cap);
