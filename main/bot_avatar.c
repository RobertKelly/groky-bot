#include "bot_avatar.h"

#include <math.h>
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

static const uint8_t k_glyph[26][7] = {
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E},
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0E}, {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, {0x01, 0x01, 0x01, 0x01, 0x11, 0x11, 0x0E},
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11},
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}, {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F},
};

static const uint16_t k_ink[] = {
    0x3D8F, 0x4C98, 0x3C96, 0x6B4D, 0x8C4A, 0x4A69, 0x3B73, 0x8450,
};

uint16_t bot_avatar_rgb565(unsigned r, unsigned g, unsigned b)
{
    return (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}

size_t bot_avatar_bytes(int px)
{
    if (px <= 0) {
        return 0;
    }
    return (size_t)px * (size_t)px * 3u;
}

uint16_t bot_avatar_ink(char letter)
{
    unsigned i = 0;
    if (letter >= 'a' && letter <= 'z') {
        letter = (char)(letter - 'a' + 'A');
    }
    if (letter >= 'A' && letter <= 'Z') {
        i = (unsigned)(letter - 'A');
    }
    return k_ink[i % (sizeof(k_ink) / sizeof(k_ink[0]))];
}

static uint8_t cover_alpha(int x, int y, int n)
{
    float cx = ((float)n - 1.0f) * 0.5f;
    float cy = cx;
    float r = (float)n * 0.5f - 1.0f;
    float dx = (float)x - cx;
    float dy = (float)y - cy;
    float d = sqrtf(dx * dx + dy * dy);
    float edge = r + 0.5f - d;
    if (edge <= 0.0f) {
        return 0;
    }
    if (edge >= 1.0f) {
        return 255;
    }
    return (uint8_t)(edge * 255.0f + 0.5f);
}

static void put_px(uint8_t *dst, int n, int x, int y, uint16_t color, uint8_t alpha)
{
    size_t i = (size_t)y * (size_t)n + (size_t)x;
    uint16_t *rgb = (uint16_t *)dst;
    rgb[i] = color;
    dst[(size_t)n * (size_t)n * 2u + i] = alpha;
}

static char up_letter(char letter)
{
    if (letter >= 'a' && letter <= 'z') {
        return (char)(letter - 'a' + 'A');
    }
    if (letter >= 'A' && letter <= 'Z') {
        return letter;
    }
    return '?';
}

static void draw_letter(uint8_t *dst, int n, char letter)
{
    const uint8_t *g;
    int scale = n / 16;
    int gw;
    int gh;
    int x0;
    int y0;
    uint16_t ink = bot_avatar_rgb565(0xF4, 0xF1, 0xEA);
    if (scale < 1) {
        scale = 1;
    }
    letter = up_letter(letter);
    g = letter == '?' ? k_glyph['G' - 'A'] : k_glyph[letter - 'A'];
    gw = 5 * scale;
    gh = 7 * scale;
    x0 = (n - gw) / 2;
    y0 = (n - gh) / 2;
    for (int row = 0; row < 7; row++) {
        for (int col = 0; col < 5; col++) {
            if ((g[row] & (1u << (4 - col))) == 0) {
                continue;
            }
            for (int sy = 0; sy < scale; sy++) {
                for (int sx = 0; sx < scale; sx++) {
                    int x = x0 + col * scale + sx;
                    int y = y0 + row * scale + sy;
                    uint8_t a;
                    if (x < 0 || y < 0 || x >= n || y >= n) {
                        continue;
                    }
                    a = cover_alpha(x, y, n);
                    if (a != 0) {
                        put_px(dst, n, x, y, ink, a);
                    }
                }
            }
        }
    }
}

void bot_avatar_placeholder(uint8_t *dst, int dst_px, char letter)
{
    uint16_t ink;
    if (dst == NULL || dst_px <= 0) {
        return;
    }
    ink = bot_avatar_ink(letter);
    for (int y = 0; y < dst_px; y++) {
        for (int x = 0; x < dst_px; x++) {
            put_px(dst, dst_px, x, y, ink, cover_alpha(x, y, dst_px));
        }
    }
    draw_letter(dst, dst_px, letter);
}

bool bot_avatar_decode(const uint8_t *src, size_t src_len, uint8_t *dst, int dst_px)
{
    int w = 0;
    int h = 0;
    int comp = 0;
    unsigned char *rgba;
    if (src == NULL || dst == NULL || src_len == 0 || dst_px <= 0) {
        return false;
    }
    rgba = stbi_load_from_memory(src, (int)src_len, &w, &h, &comp, 4);
    if (rgba == NULL || w <= 0 || h <= 0 || w > 2048 || h > 2048) {
        if (rgba != NULL) {
            stbi_image_free(rgba);
        }
        return false;
    }
    for (int y = 0; y < dst_px; y++) {
        int sy = y * h / dst_px;
        for (int x = 0; x < dst_px; x++) {
            int sx = x * w / dst_px;
            const unsigned char *p = rgba + ((sy * w + sx) * 4);
            uint8_t cover = cover_alpha(x, y, dst_px);
            uint8_t alpha = (uint8_t)(((unsigned)p[3] * (unsigned)cover + 127u) / 255u);
            put_px(dst, dst_px, x, y, bot_avatar_rgb565(p[0], p[1], p[2]), alpha);
        }
    }
    stbi_image_free(rgba);
    return true;
}
