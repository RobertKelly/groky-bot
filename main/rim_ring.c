#include "rim_ring.h"

#include <math.h>
#include <stddef.h>

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

int rim_ring_coverage(uint8_t *cov, int size, int width)
{
    if (cov == NULL || size <= 0 || width <= 0) {
        return 0;
    }
    const float c = size / 2.0f;
    const float outer = size / 2.0f;
    const float inner = outer - (float)width;
    int n = 0;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float dx = (float)x + 0.5f - c;
            float dy = (float)y + 0.5f - c;
            float d = sqrtf(dx * dx + dy * dy);
            /* 1 px linear ramps across the outer and inner edges. */
            float a = clampf(outer + 0.5f - d, 0.0f, 1.0f) * clampf(d - inner + 0.5f, 0.0f, 1.0f);
            int v = (int)(a * 255.0f + 0.5f);
            cov[y * size + x] = (uint8_t)v;
            if (v > 0) {
                n++;
            }
        }
    }
    return n;
}

void rim_ring_apply_opa(uint8_t *dst, const uint8_t *cov, int size, int opa)
{
    if (dst == NULL || cov == NULL || size <= 0) {
        return;
    }
    if (opa < 0) {
        opa = 0;
    }
    if (opa > 255) {
        opa = 255;
    }
    int n = size * size;
    for (int i = 0; i < n; i++) {
        uint8_t c = cov[i];
        dst[i] = c == 0 ? 0 : (uint8_t)((c * opa + 127) / 255);
    }
}

int rim_ring_collect(const uint8_t *cov, int size, uint32_t *idx, uint8_t *vals, int cap)
{
    if (cov == NULL || idx == NULL || vals == NULL || size <= 0 || cap < 0) {
        return -1;
    }
    int n = 0;
    int total = size * size;
    for (int i = 0; i < total; i++) {
        if (cov[i] == 0) {
            continue;
        }
        if (n >= cap) {
            return -1;
        }
        idx[n] = (uint32_t)i;
        vals[n] = cov[i];
        n++;
    }
    return n;
}

void rim_ring_apply_opa_sparse(uint8_t *dst, const uint32_t *idx, const uint8_t *vals, int n, int opa)
{
    if (dst == NULL || idx == NULL || vals == NULL || n <= 0) {
        return;
    }
    if (opa < 0) {
        opa = 0;
    }
    if (opa > 255) {
        opa = 255;
    }
    for (int k = 0; k < n; k++) {
        uint8_t c = vals[k];
        dst[idx[k]] = c == 0 ? 0 : (uint8_t)((c * opa + 127) / 255);
    }
}
