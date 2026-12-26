#pragma once

#include <stdint.h>

/* Pre-rendered ring for the ringing rim cue.
 *
 * An LVGL object with a circular border would not do: LVGL draws a
 * circular border with radius masks over the whole clip, and the cloud
 * face's dirty box reaches the ring on its diagonals, so the ring would be
 * redrawn on almost every face frame while it was shown. Each redraw runs
 * the masks over ~650x530 px, which keeps the LVGL task (core 0) busy
 * enough to starve idle (task watchdog) and the audio task.
 *
 * Instead the ring is an A8 image whose pixels already carry the pulse
 * opacity, drawn at full image opacity. LVGL's masked blend then skips
 * transparent pixels, so a redraw costs little outside the thin ring.
 * Pure C, no LVGL: host-tested in tests/test_rim_ring.c. */

/* Fill an size x size A8 buffer with the ring coverage (0..255), a band
 * `width` px wide at the outer edge, anti-aliased. Returns the number of
 * non-zero pixels. */
int rim_ring_coverage(uint8_t *cov, int size, int width);

/* Write coverage scaled by opa (0..255) into dst. Both buffers hold
 * size*size bytes. */
void rim_ring_apply_opa(uint8_t *dst, const uint8_t *cov, int size, int opa);

/* Sparse form of the ring: the offsets and coverage of its non-zero
 * pixels only (about 3 % of the box). Rewriting the whole 700x700 image
 * on every pulse step read and wrote ~1 MB of PSRAM, and the task watchdog
 * caught CPU 0 inside rim_ring_apply_opa three times while a timer rang.
 * The sparse update touches only the ring pixels; the rest stays 0. */

/* Collect the non-zero pixels of cov (size*size bytes) into idx and vals
 * (each with room for cap entries). Returns the count, or -1 if cap is too
 * small or an argument is bad. */
int rim_ring_collect(const uint8_t *cov, int size, uint32_t *idx, uint8_t *vals, int cap);

/* Write vals[k] scaled by opa (0..255) to dst[idx[k]] for k < n. */
void rim_ring_apply_opa_sparse(uint8_t *dst, const uint32_t *idx, const uint8_t *vals, int n, int opa);
