/* Pre-rendered ringing ring (A8 image instead of an LVGL circular border).
 * gcc -Wall -Werror -I main tests/test_rim_ring.c main/rim_ring.c -lm */
#include "rim_ring.h"

#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define SIZE 700
#define WIDTH 6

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
    size_t n = (size_t)SIZE * SIZE;
    uint8_t *cov = malloc(n);
    uint8_t *dst = malloc(n);
    int count = rim_ring_coverage(cov, SIZE, WIDTH);
    expect("coverage returns non-zero pixels", count > 0);

    /* Centre and well inside are transparent. */
    expect("centre transparent", cov[(SIZE / 2) * SIZE + SIZE / 2] == 0);
    expect("inside the band transparent", cov[(SIZE / 2) * SIZE + SIZE / 2 + 300] == 0);
    /* Middle of the band on the right edge is opaque. */
    expect("band middle opaque", cov[(SIZE / 2) * SIZE + SIZE - 1 - WIDTH / 2] >= 250);
    /* Corners of the square are outside the circle. */
    expect("corner transparent", cov[0] == 0 && cov[n - 1] == 0);

    /* Every non-zero pixel lies within the band (plus 1 px AA). */
    int outside = 0, nz = 0;
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            if (cov[y * SIZE + x] == 0) {
                continue;
            }
            nz++;
            float dx = (float)x + 0.5f - SIZE / 2.0f;
            float dy = (float)y + 0.5f - SIZE / 2.0f;
            float d = sqrtf(dx * dx + dy * dy);
            if (d < SIZE / 2.0f - WIDTH - 1.0f || d > SIZE / 2.0f + 1.0f) {
                outside++;
            }
        }
    }
    expect("count matches", nz == count);
    expect("all drawn pixels are in the band", outside == 0);
    /* A thin ring: well under 5 % of the box is non-transparent. */
    printf("ring pixels %d of %u\n", nz, (unsigned)n);
    expect("ring is thin", (size_t)nz * 20 < n);

    /* Symmetry across the centre. */
    int asym = 0;
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            if (cov[y * SIZE + x] != cov[(SIZE - 1 - y) * SIZE + (SIZE - 1 - x)]) {
                asym++;
            }
        }
    }
    expect("symmetric", asym == 0);

    /* Opacity scaling. */
    rim_ring_apply_opa(dst, cov, SIZE, 255);
    expect("opa 255 copies coverage", memcmp(dst, cov, n) == 0);
    rim_ring_apply_opa(dst, cov, SIZE, 0);
    int any = 0;
    for (size_t i = 0; i < n; i++) {
        any |= dst[i];
    }
    expect("opa 0 clears", any == 0);
    rim_ring_apply_opa(dst, cov, SIZE, 128);
    int bad = 0, scaled = 0;
    for (size_t i = 0; i < n; i++) {
        if (cov[i] == 0 && dst[i] != 0) {
            bad++;
        }
        if (dst[i] > cov[i]) {
            bad++;
        }
        if (cov[i] == 255) {
            scaled = dst[i];
        }
    }
    expect("transparent stays transparent, nothing brighter", bad == 0);
    expect("opa 128 halves opaque pixels", scaled >= 127 && scaled <= 129);
    rim_ring_apply_opa(dst, cov, SIZE, 1000);
    expect("opa clamps high", memcmp(dst, cov, n) == 0);

    /* Sparse form gives the same pixels as the full update. */
    int cap = count + 1;
    uint32_t *idx = malloc((size_t)cap * sizeof(uint32_t));
    uint8_t *vals = malloc((size_t)cap);
    uint8_t *sparse = calloc(n, 1);
    uint8_t *full = malloc(n);
    int got = rim_ring_collect(cov, SIZE, idx, vals, cap);
    expect("collect returns the non-zero count", got == count);
    int opas[] = {0, 1, 77, 128, 254, 255, 1000, -5};
    int mism = 0;
    for (size_t k = 0; k < sizeof(opas) / sizeof(opas[0]); k++) {
        rim_ring_apply_opa(full, cov, SIZE, opas[k]);
        rim_ring_apply_opa_sparse(sparse, idx, vals, got, opas[k]);
        if (memcmp(full, sparse, n) != 0) {
            mism++;
        }
    }
    expect("sparse pulse matches the full pulse at every opacity", mism == 0);
    expect("collect refuses a short list", rim_ring_collect(cov, SIZE, idx, vals, count - 1) == -1);
    expect("collect bad args", rim_ring_collect(NULL, SIZE, idx, vals, cap) == -1);
    rim_ring_apply_opa_sparse(NULL, idx, vals, got, 10);
    rim_ring_apply_opa_sparse(sparse, idx, vals, 0, 10);
    free(idx);
    free(vals);
    free(sparse);
    free(full);

    expect("bad args are safe", rim_ring_coverage(NULL, SIZE, WIDTH) == 0 && rim_ring_coverage(cov, 0, WIDTH) == 0);
    rim_ring_apply_opa(NULL, cov, SIZE, 10);

    free(cov);
    free(dst);
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("rim_ring tests passed\n");
    return 0;
}
