#include "ota_pipe.h"

#include <string.h>

static void copy_in(ota_pipe_t *p, const uint8_t *src, size_t n)
{
    size_t at = (p->head + p->count) % p->cap;
    size_t first = p->cap - at;
    if (first > n) {
        first = n;
    }
    memcpy(p->buf + at, src, first);
    if (n > first) {
        memcpy(p->buf, src + first, n - first);
    }
}

static void copy_out(ota_pipe_t *p, uint8_t *dst, size_t n)
{
    size_t first = p->cap - p->head;
    if (first > n) {
        first = n;
    }
    memcpy(dst, p->buf + p->head, first);
    if (n > first) {
        memcpy(dst + first, p->buf, n - first);
    }
}

void ota_pipe_init(ota_pipe_t *p, uint8_t *buf, size_t cap, size_t expect)
{
    if (p == NULL) {
        return;
    }
    memset(p, 0, sizeof(*p));
    p->buf = buf;
    p->cap = cap;
    p->expect = expect;
}

size_t ota_pipe_space(const ota_pipe_t *p)
{
    if (p == NULL || p->buf == NULL || p->cap == 0) {
        return 0;
    }
    return p->cap - p->count;
}

size_t ota_pipe_count(const ota_pipe_t *p)
{
    if (p == NULL) {
        return 0;
    }
    return p->count;
}

size_t ota_pipe_push(ota_pipe_t *p, const uint8_t *src, size_t n)
{
    size_t room;
    size_t left;

    if (p == NULL || p->buf == NULL || p->cap == 0 || src == NULL || n == 0) {
        return 0;
    }
    if (p->closed || p->failed) {
        return 0;
    }
    left = p->expect > p->received ? p->expect - p->received : 0;
    if (n > left) {
        n = left;
    }
    room = p->cap - p->count;
    if (n > room) {
        n = room;
    }
    if (n == 0) {
        return 0;
    }
    copy_in(p, src, n);
    p->count += n;
    p->received += n;
    return n;
}

size_t ota_pipe_pop(ota_pipe_t *p, uint8_t *dst, size_t n)
{
    if (p == NULL || p->buf == NULL || p->cap == 0 || dst == NULL || n == 0) {
        return 0;
    }
    if (n > p->count) {
        n = p->count;
    }
    if (n == 0) {
        return 0;
    }
    copy_out(p, dst, n);
    p->head = (p->head + n) % p->cap;
    p->count -= n;
    return n;
}

void ota_pipe_close(ota_pipe_t *p)
{
    if (p != NULL) {
        p->closed = 1;
    }
}

void ota_pipe_fail(ota_pipe_t *p)
{
    if (p != NULL) {
        p->failed = 1;
        p->closed = 1;
    }
}

bool ota_pipe_closed(const ota_pipe_t *p)
{
    return p != NULL && p->closed;
}

bool ota_pipe_failed(const ota_pipe_t *p)
{
    return p != NULL && p->failed;
}

bool ota_pipe_input_done(const ota_pipe_t *p)
{
    return p != NULL && p->closed && !p->failed && p->received == p->expect;
}

bool ota_pipe_drained(const ota_pipe_t *p)
{
    return ota_pipe_input_done(p) && p->count == 0;
}

void ota_pump_init(ota_pump_t *pump, uint8_t *ring, size_t ring_cap, uint8_t *image, size_t image_cap, size_t expect)
{
    if (pump == NULL) {
        return;
    }
    memset(pump, 0, sizeof(*pump));
    ota_pipe_init(&pump->pipe, ring, ring_cap, expect);
    pump->image = image;
    pump->image_cap = image_cap;
    pump->write_limit = -1;
}

size_t ota_pump_push(ota_pump_t *pump, const uint8_t *src, size_t n)
{
    if (pump == NULL) {
        return 0;
    }
    return ota_pipe_push(&pump->pipe, src, n);
}

size_t ota_pump_step(ota_pump_t *pump, size_t max_chunk)
{
    uint8_t tmp[4096];
    size_t want;
    size_t got;

    if (pump == NULL || pump->image == NULL || ota_pipe_failed(&pump->pipe)) {
        return 0;
    }
    want = max_chunk;
    if (want == 0 || want > sizeof(tmp)) {
        want = sizeof(tmp);
    }
    if (pump->write_limit >= 0 && pump->wrote >= (size_t)pump->write_limit) {
        ota_pipe_fail(&pump->pipe);
        return 0;
    }
    got = ota_pipe_pop(&pump->pipe, tmp, want);
    if (got == 0) {
        return 0;
    }
    if (pump->wrote + got > pump->image_cap) {
        ota_pipe_fail(&pump->pipe);
        return 0;
    }
    memcpy(pump->image + pump->wrote, tmp, got);
    pump->wrote += got;
    return got;
}

void ota_pump_close(ota_pump_t *pump)
{
    if (pump != NULL) {
        ota_pipe_close(&pump->pipe);
    }
}

void ota_pump_fail(ota_pump_t *pump)
{
    if (pump != NULL) {
        ota_pipe_fail(&pump->pipe);
    }
}

bool ota_pump_complete(const ota_pump_t *pump)
{
    return pump != NULL && ota_pipe_drained(&pump->pipe) && pump->wrote == pump->pipe.expect;
}
