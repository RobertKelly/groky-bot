#include "face_ppa.h"

#include <string.h>

#include "driver/ppa.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include "face_present.h"

static const char *TAG = "face_ppa";

#define FACE_PPA_ALIGN 128

static ppa_client_handle_t s_blend;
static uint16_t *s_bg_buf;
static size_t s_bg_bytes;
static int s_w;
static int s_h;
static uint32_t s_bg_rgb;
static bool s_bg_valid;

bool face_ppa_init(int w, int h)
{
    if (s_blend != NULL && s_bg_buf != NULL) {
        return true;
    }
    size_t free_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    size_t free_dma = heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    s_w = w;
    s_h = h;
    s_bg_bytes = (size_t)w * (size_t)h * sizeof(uint16_t);
    s_bg_bytes = (s_bg_bytes + FACE_PPA_ALIGN - 1) & ~(size_t)(FACE_PPA_ALIGN - 1);
    s_bg_buf = heap_caps_aligned_alloc(FACE_PPA_ALIGN, s_bg_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_bg_buf == NULL) {
        ESP_LOGW(TAG, "no PSRAM for the PPA background, staying on the LVGL path");
        return false;
    }
    ppa_client_config_t cfg = {
        .oper_type = PPA_OPERATION_BLEND,
        .max_pending_trans_num = 1,
    };
    if (ppa_register_client(&cfg, &s_blend) != ESP_OK) {
        ESP_LOGW(TAG, "PPA blend client unavailable, staying on the LVGL path");
        heap_caps_free(s_bg_buf);
        s_bg_buf = NULL;
        s_blend = NULL;
        return false;
    }
    s_bg_valid = false;
    ESP_LOGI(TAG, "PPA blend ready: %u KB PSRAM, internal %d B, DMA %d B", (unsigned)(s_bg_bytes / 1024),
             (int)free_internal - (int)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (int)free_dma - (int)heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    return true;
}

bool face_ppa_ready(void)
{
    return s_blend != NULL && s_bg_buf != NULL;
}

static void fill_bg(uint32_t rgb)
{
    uint16_t c = fpr_rgb565(rgb);
    uint32_t pair = ((uint32_t)c << 16) | c;
    uint32_t *p = (uint32_t *)s_bg_buf;
    size_t n = (size_t)s_w * (size_t)s_h / 2;
    for (size_t i = 0; i < n; i++) {
        p[i] = pair;
    }
    if (((size_t)s_w * (size_t)s_h) & 1u) {
        s_bg_buf[(size_t)s_w * (size_t)s_h - 1] = c;
    }
    s_bg_rgb = rgb;
    s_bg_valid = true;
}

bool face_ppa_blend(void *fb, size_t fb_bytes, const uint8_t *a8, fvx_rect_t r, uint32_t fg_rgb, uint32_t bg_rgb)
{
    if (!face_ppa_ready() || fb == NULL || a8 == NULL) {
        return false;
    }
    if (r.x1 <= r.x0 || r.y1 <= r.y0) {
        return true;
    }
    if (!s_bg_valid || s_bg_rgb != bg_rgb) {
        fill_bg(bg_rgb);
    }
    uint32_t bw = (uint32_t)(r.x1 - r.x0);
    uint32_t bh = (uint32_t)(r.y1 - r.y0);
    ppa_blend_oper_config_t op = {
        .in_bg = {
            .buffer = s_bg_buf,
            .pic_w = (uint32_t)s_w,
            .pic_h = (uint32_t)s_h,
            .block_w = bw,
            .block_h = bh,
            .block_offset_x = (uint32_t)r.x0,
            .block_offset_y = (uint32_t)r.y0,
            .blend_cm = PPA_BLEND_COLOR_MODE_RGB565,
        },
        .in_fg = {
            .buffer = a8,
            .pic_w = (uint32_t)s_w,
            .pic_h = (uint32_t)s_h,
            .block_w = bw,
            .block_h = bh,
            .block_offset_x = (uint32_t)r.x0,
            .block_offset_y = (uint32_t)r.y0,
            .blend_cm = PPA_BLEND_COLOR_MODE_A8,
        },
        .out = {
            .buffer = fb,
            .buffer_size = (uint32_t)fb_bytes,
            .pic_w = (uint32_t)s_w,
            .pic_h = (uint32_t)s_h,
            .block_offset_x = (uint32_t)r.x0,
            .block_offset_y = (uint32_t)r.y0,
            .blend_cm = PPA_BLEND_COLOR_MODE_RGB565,
        },
        .bg_alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .fg_alpha_update_mode = PPA_ALPHA_NO_CHANGE,
        .fg_fix_rgb_val = {
            .r = (uint8_t)((fg_rgb >> 16) & 0xFF),
            .g = (uint8_t)((fg_rgb >> 8) & 0xFF),
            .b = (uint8_t)(fg_rgb & 0xFF),
        },
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    esp_err_t err = ppa_do_blend(s_blend, &op);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "PPA blend failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}
