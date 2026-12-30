#include "bot_avatar.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"

static void *stbi_psram_malloc(size_t n)
{
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static void *stbi_psram_realloc(void *p, size_t n)
{
    return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_STDIO
#define STBI_NO_FAILURE_STRINGS
#define STBI_MALLOC(sz) stbi_psram_malloc(sz)
#define STBI_REALLOC(p, sz) stbi_psram_realloc(p, sz)
#define STBI_FREE(p) free(p)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-value"
#include "stb_image.h"
#pragma GCC diagnostic pop

uint16_t bot_avatar_rgb565(unsigned r, unsigned g, unsigned b)
{
    return (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}

void bot_avatar_circle_mask(uint16_t *px, int n, uint16_t fill)
{
    int cx;
    int cy;
    int r2;
    if (px == NULL || n <= 0) {
        return;
    }
    cx = n / 2;
    cy = n / 2;
    r2 = (n / 2) * (n / 2);
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            int dx = x - cx;
            int dy = y - cy;
            if (dx * dx + dy * dy > r2) {
                px[y * n + x] = fill;
            }
        }
    }
}

void bot_avatar_placeholder(uint16_t *dst, int dst_px, uint16_t fill, uint16_t ink, char letter)
{
    int cx;
    int cy;
    int r2;
    (void)letter;
    if (dst == NULL || dst_px <= 0) {
        return;
    }
    cx = dst_px / 2;
    cy = dst_px / 2;
    r2 = (dst_px / 2 - 1) * (dst_px / 2 - 1);
    for (int y = 0; y < dst_px; y++) {
        for (int x = 0; x < dst_px; x++) {
            int dx = x - cx;
            int dy = y - cy;
            dst[y * dst_px + x] = (dx * dx + dy * dy <= r2) ? ink : fill;
        }
    }
}

bool bot_avatar_decode(const uint8_t *src, size_t src_len, uint16_t *dst, int dst_px)
{
    int w = 0;
    int h = 0;
    int comp = 0;
    unsigned char *rgb;
    if (src == NULL || dst == NULL || src_len == 0 || dst_px <= 0) {
        return false;
    }
    rgb = stbi_load_from_memory(src, (int)src_len, &w, &h, &comp, 3);
    if (rgb == NULL || w <= 0 || h <= 0 || w > 2048 || h > 2048) {
        if (rgb != NULL) {
            stbi_image_free(rgb);
        }
        return false;
    }
    for (int y = 0; y < dst_px; y++) {
        int sy = y * h / dst_px;
        for (int x = 0; x < dst_px; x++) {
            int sx = x * w / dst_px;
            const unsigned char *p = rgb + ((sy * w + sx) * 3);
            dst[y * dst_px + x] = bot_avatar_rgb565(p[0], p[1], p[2]);
        }
    }
    stbi_image_free(rgb);
    bot_avatar_circle_mask(dst, dst_px, 0x0000);
    return true;
}
