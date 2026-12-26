#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OTA_PIPE_BYTES 65536
#define OTA_PIPE_PUSH_WAIT_MS 40
#define OTA_PIPE_PUSH_BUDGET_MS 20000
#define OTA_PIPE_POP_WAIT_MS 40

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t head;
    size_t count;
    size_t expect;
    size_t received;
    int closed;
    int failed;
} ota_pipe_t;

void ota_pipe_init(ota_pipe_t *p, uint8_t *buf, size_t cap, size_t expect);
size_t ota_pipe_space(const ota_pipe_t *p);
size_t ota_pipe_count(const ota_pipe_t *p);
size_t ota_pipe_push(ota_pipe_t *p, const uint8_t *src, size_t n);
size_t ota_pipe_pop(ota_pipe_t *p, uint8_t *dst, size_t n);
void ota_pipe_close(ota_pipe_t *p);
void ota_pipe_fail(ota_pipe_t *p);
bool ota_pipe_closed(const ota_pipe_t *p);
bool ota_pipe_failed(const ota_pipe_t *p);
bool ota_pipe_input_done(const ota_pipe_t *p);
bool ota_pipe_drained(const ota_pipe_t *p);

typedef struct {
    ota_pipe_t pipe;
    uint8_t *image;
    size_t image_cap;
    size_t wrote;
    int write_limit;
} ota_pump_t;

void ota_pump_init(ota_pump_t *pump, uint8_t *ring, size_t ring_cap, uint8_t *image, size_t image_cap, size_t expect);
size_t ota_pump_push(ota_pump_t *pump, const uint8_t *src, size_t n);
size_t ota_pump_step(ota_pump_t *pump, size_t max_chunk);
void ota_pump_close(ota_pump_t *pump);
void ota_pump_fail(ota_pump_t *pump);
bool ota_pump_complete(const ota_pump_t *pump);
