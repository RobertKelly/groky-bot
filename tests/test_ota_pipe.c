#include "ota_pipe.h"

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

static void fill_seq(uint8_t *dst, size_t n, uint8_t start)
{
    size_t i;
    for (i = 0; i < n; i++) {
        dst[i] = (uint8_t)(start + i);
    }
}

static int match_seq(const uint8_t *got, size_t n, uint8_t start)
{
    size_t i;
    for (i = 0; i < n; i++) {
        if (got[i] != (uint8_t)(start + i)) {
            return 0;
        }
    }
    return 1;
}

int main(void)
{
    uint8_t ring[16];
    uint8_t src[32];
    uint8_t dst[32];
    ota_pipe_t pipe;
    size_t n;

    ota_pipe_init(&pipe, ring, sizeof(ring), 20);
    expect("a fresh pipe is empty", ota_pipe_count(&pipe) == 0 && ota_pipe_space(&pipe) == 16);
    fill_seq(src, 10, 1);
    n = ota_pipe_push(&pipe, src, 10);
    expect("push stores a short chunk", n == 10 && ota_pipe_count(&pipe) == 10 && pipe.received == 10);
    n = ota_pipe_pop(&pipe, dst, 4);
    expect("pop returns bytes in order", n == 4 && match_seq(dst, 4, 1) && ota_pipe_count(&pipe) == 6);

    fill_seq(src, 12, 11);
    n = ota_pipe_push(&pipe, src, 12);
    expect("push fills the remaining space and wraps", n == 10 && ota_pipe_count(&pipe) == 16);
    expect("a full pipe reports no space", ota_pipe_space(&pipe) == 0);
    n = ota_pipe_push(&pipe, src, 1);
    expect("push on a full pipe accepts nothing", n == 0);

    n = ota_pipe_pop(&pipe, dst, 16);
    expect("pop drains a wrapped pipe in order", n == 16 && match_seq(dst, 6, 5) && match_seq(dst + 6, 10, 11));
    expect("the pipe is empty after a full drain", ota_pipe_count(&pipe) == 0 && pipe.received == 20);

    fill_seq(src, 8, 40);
    n = ota_pipe_push(&pipe, src, 8);
    expect("push refuses bytes past the expected size", n == 0 && pipe.received == 20);

    ota_pipe_init(&pipe, ring, sizeof(ring), 20);
    fill_seq(src, 8, 1);
    expect("a partial body can be pushed", ota_pipe_push(&pipe, src, 8) == 8);
    ota_pipe_close(&pipe);
    expect("close without a full body is not input-done", !ota_pipe_input_done(&pipe) && ota_pipe_closed(&pipe));
    n = ota_pipe_push(&pipe, src, 1);
    expect("push after close accepts nothing", n == 0);

    ota_pipe_init(&pipe, ring, sizeof(ring), 8);
    fill_seq(src, 8, 7);
    expect("a complete body can be pushed", ota_pipe_push(&pipe, src, 8) == 8);
    ota_pipe_close(&pipe);
    expect("close after the expected size is input-done", ota_pipe_input_done(&pipe) && !ota_pipe_drained(&pipe));
    expect("pop of the last bytes drains the pipe", ota_pipe_pop(&pipe, dst, 8) == 8 && ota_pipe_drained(&pipe));
    expect("drained bytes match the producer", match_seq(dst, 8, 7));

    ota_pipe_init(&pipe, ring, sizeof(ring), 8);
    ota_pipe_fail(&pipe);
    expect("fail marks the pipe closed and failed", ota_pipe_failed(&pipe) && ota_pipe_closed(&pipe));
    expect("a failed pipe is not input-done", !ota_pipe_input_done(&pipe) && !ota_pipe_drained(&pipe));
    expect("null pipe helpers stay safe", ota_pipe_space(NULL) == 0 && ota_pipe_count(NULL) == 0 &&
                                            ota_pipe_push(NULL, src, 1) == 0 && ota_pipe_pop(NULL, dst, 1) == 0);

    {
        uint8_t pump_ring[32];
        uint8_t image[64];
        uint8_t body[48];
        ota_pump_t pump;
        size_t off = 0;
        size_t wrote = 0;

        fill_seq(body, sizeof(body), 3);
        ota_pump_init(&pump, pump_ring, sizeof(pump_ring), image, sizeof(image), sizeof(body));
        while (off < sizeof(body) || ota_pipe_count(&pump.pipe) > 0) {
            if (off < sizeof(body)) {
                size_t put = ota_pump_push(&pump, body + off, 7);
                off += put;
            }
            wrote += ota_pump_step(&pump, 5);
            if (off < sizeof(body) && ota_pipe_space(&pump.pipe) == 0 && ota_pipe_count(&pump.pipe) == 0) {
                break;
            }
        }
        ota_pump_close(&pump);
        while (ota_pipe_count(&pump.pipe) > 0) {
            wrote += ota_pump_step(&pump, 5);
        }
        expect("the worker pump writes every uploaded byte", wrote == sizeof(body) && pump.wrote == sizeof(body));
        expect("the worker pump preserves upload order", memcmp(image, body, sizeof(body)) == 0);
        expect("the worker pump completes after close and drain", ota_pump_complete(&pump));
    }

    {
        uint8_t pump_ring[16];
        uint8_t image[16];
        uint8_t body[16];
        ota_pump_t pump;

        fill_seq(body, sizeof(body), 9);
        ota_pump_init(&pump, pump_ring, sizeof(pump_ring), image, sizeof(image), sizeof(body));
        expect("a short upload can fill the pump ring", ota_pump_push(&pump, body, sizeof(body)) == sizeof(body));
        ota_pump_close(&pump);
        expect("close before the worker drains is incomplete", !ota_pump_complete(&pump));
        pump.write_limit = 8;
        expect("the worker writes until the simulated flash limit", ota_pump_step(&pump, 8) == 8);
        expect("a flash write failure stops the pump", ota_pump_step(&pump, 8) == 0 && ota_pipe_failed(&pump.pipe));
        expect("a failed pump is not complete", !ota_pump_complete(&pump));
    }

    {
        uint8_t pump_ring[8];
        uint8_t image[4];
        uint8_t body[8];
        ota_pump_t pump;

        fill_seq(body, sizeof(body), 1);
        ota_pump_init(&pump, pump_ring, sizeof(pump_ring), image, sizeof(image), sizeof(body));
        expect("an oversized image still enters the ring", ota_pump_push(&pump, body, sizeof(body)) == sizeof(body));
        expect("writing past the image buffer fails the pump", ota_pump_step(&pump, 8) == 0 && ota_pipe_failed(&pump.pipe));
    }

    if (g_failed) {
        fprintf(stderr, "%d ota pipe checks failed\n", g_failed);
        return 1;
    }
    printf("ota pipe tests passed\n");
    return 0;
}
