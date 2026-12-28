#include "face_rim.h"

#include "groky_panel.h"
#include "ota_view.h"
#include "rim_cue.h"
#include "rim_ring.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

/* Diameters stay inside the timer arcs and the round glass. */
#define VOL_SIZE GROKY_PX(692)
#define VOL_WIDTH GROKY_PX(16)
#define HOLD_SIZE GROKY_PX(676)
#define HOLD_WIDTH GROKY_PX(10)
#define OTA_SIZE GROKY_PX(664)
#define OTA_WIDTH GROKY_PX(8)
#define RING_SIZE GROKY_PX(700)
#define RING_WIDTH GROKY_PX(6)
#define CLOCK_DOT GROKY_PX(10)
#define CLOCK_DOT_MAJOR GROKY_PX(14)
#define CLOCK_HAND_DOT GROKY_PX(18)
#define CLOCK_ARC_WIDTH GROKY_PX(6)

static lv_obj_t *s_vol_track;
static lv_obj_t *s_vol;
static lv_obj_t *s_hold;
static lv_obj_t *s_ring;
static lv_obj_t *s_ota;
static lv_obj_t *s_dots[12];
static lv_obj_t *s_hour_arc;
static lv_obj_t *s_min_dot;
static bool s_ready;

/* Last values pushed to LVGL, so a still cue does not repaint. */
static int s_vol_shown = -1;
static int s_vol_opa = -1;
static int s_hold_shown = -2;
static int s_ring_opa = -1;
static uint32_t s_ring_rgb;
static int s_ota_shown = -2;
static int s_clock_key = -1;
static uint32_t s_accent;

static void bare(lv_obj_t *obj)
{
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_outline_width(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
}

static void show(lv_obj_t *obj, bool on)
{
    if (obj == NULL) {
        return;
    }
    bool hidden = lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
    if (on && hidden) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else if (!on && !hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

/* An arc used as a drawn stroke: no knob, no track unless asked. */
static lv_obj_t *rim_arc(lv_obj_t *parent, int size, int width, bool track)
{
    lv_obj_t *arc = lv_arc_create(parent);
    lv_obj_remove_style_all(arc);
    bare(arc);
    lv_obj_set_size(arc, size, size);
    lv_obj_center(arc);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_arc_set_rotation(arc, 0);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_obj_set_style_arc_width(arc, width, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, track ? LV_OPA_30 : LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x808080), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
    return arc;
}

static lv_obj_t *dot(lv_obj_t *parent, int size)
{
    lv_obj_t *d = lv_obj_create(parent);
    bare(d);
    lv_obj_set_size(d, size, size);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(d, lv_color_hex(0xF4F1EA), 0);
    lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN);
    return d;
}

static void place_dot(lv_obj_t *d, int clock_deg10, int radius, int size)
{
    int x = 0;
    int y = 0;
    rim_clock_point(clock_deg10, radius, &x, &y);
    lv_obj_set_pos(d, x - size / 2, y - size / 2);
}

/* The ringing / follow-up ring as a pre-rendered A8 image (rim_ring.c).
 * An LVGL circular border is drawn with radius masks over its whole
 * 700 px box, and the face's dirty box reaches the ring on almost every
 * frame, so the border would keep the LVGL task busy enough to trip the task
 * watchdog and starve audio. The image costs PSRAM only: coverage plus
 * the displayed pixels, 2 x 700 x 700 bytes. If PSRAM is short, a
 * border object is used instead. */
static uint8_t *s_ring_cov;
static uint8_t *s_ring_px;
/* Sparse ring pixels (rim_ring_collect); used when both lists fit. */
static uint32_t *s_ring_idx;
static uint8_t *s_ring_vals;
static int s_ring_n;
static lv_image_dsc_t s_ring_dsc;
static bool s_ring_img;

static void ring_image_init(lv_obj_t *screen)
{
    const size_t bytes = (size_t)RING_SIZE * RING_SIZE;
    s_ring_cov = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_ring_px = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_ring_cov != NULL && s_ring_px != NULL) {
        int covered = rim_ring_coverage(s_ring_cov, RING_SIZE, RING_WIDTH);
        if (covered > 0) {
            s_ring_idx = heap_caps_malloc((size_t)covered * sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            s_ring_vals = heap_caps_malloc((size_t)covered, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (s_ring_idx != NULL && s_ring_vals != NULL) {
                s_ring_n = rim_ring_collect(s_ring_cov, RING_SIZE, s_ring_idx, s_ring_vals, covered);
            }
            if (s_ring_n != covered) {
                s_ring_n = 0;
            }
        }
        if (s_ring_n > 0) {
            /* The full coverage map is no longer needed. */
            heap_caps_free(s_ring_cov);
            s_ring_cov = NULL;
            ESP_LOGI("face_rim", "ringing ring: sparse pulse over %d ring pixels", s_ring_n);
        }
        memset(&s_ring_dsc, 0, sizeof(s_ring_dsc));
        s_ring_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        s_ring_dsc.header.cf = LV_COLOR_FORMAT_A8;
        s_ring_dsc.header.w = RING_SIZE;
        s_ring_dsc.header.h = RING_SIZE;
        s_ring_dsc.header.stride = RING_SIZE;
        s_ring_dsc.data_size = (uint32_t)bytes;
        s_ring_dsc.data = s_ring_px;
        s_ring = lv_image_create(screen);
        lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_SCROLLABLE);
        lv_image_set_src(s_ring, &s_ring_dsc);
        lv_obj_center(s_ring);
        lv_obj_set_style_image_recolor_opa(s_ring, LV_OPA_COVER, 0);
        lv_obj_set_style_image_opa(s_ring, LV_OPA_COVER, 0);
        lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
        s_ring_img = true;
        ESP_LOGI("face_rim", "ringing ring: pre-rendered A8 image, %u KB PSRAM",
                 (unsigned)(2 * bytes / 1024));
        return;
    }
    if (s_ring_cov != NULL) {
        heap_caps_free(s_ring_cov);
        s_ring_cov = NULL;
    }
    if (s_ring_px != NULL) {
        heap_caps_free(s_ring_px);
        s_ring_px = NULL;
    }
    ESP_LOGW("face_rim", "ringing ring: no PSRAM for the image, using the border");
    s_ring = lv_obj_create(screen);
    bare(s_ring);
    lv_obj_set_size(s_ring, RING_SIZE, RING_SIZE);
    lv_obj_center(s_ring);
    lv_obj_set_style_radius(s_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_ring, RING_WIDTH, 0);
    lv_obj_set_style_border_opa(s_ring, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
}

void face_rim_init(lv_obj_t *screen)
{
    s_vol_track = rim_arc(screen, VOL_SIZE, VOL_WIDTH, false);
    rim_arc_t track = rim_cue_volume_track();
    lv_arc_set_angles(s_vol_track, track.start, track.end);
    lv_obj_set_style_arc_color(s_vol_track, lv_color_hex(0x5A5A5A), LV_PART_INDICATOR);
    s_vol = rim_arc(screen, VOL_SIZE, VOL_WIDTH, false);
    s_hold = rim_arc(screen, HOLD_SIZE, HOLD_WIDTH, false);
    s_ota = rim_arc(screen, OTA_SIZE, OTA_WIDTH, true);

    ring_image_init(screen);

    s_hour_arc = rim_arc(screen, 2 * RIM_DOT_RADIUS - GROKY_PX(28), CLOCK_ARC_WIDTH, false);
    lv_obj_set_style_arc_color(s_hour_arc, lv_color_hex(0xF4F1EA), LV_PART_INDICATOR);
    for (int i = 0; i < 12; i++) {
        int size = (i % 3) == 0 ? CLOCK_DOT_MAJOR : CLOCK_DOT;
        s_dots[i] = dot(screen, size);
        place_dot(s_dots[i], i * 300, RIM_DOT_RADIUS, size);
    }
    s_min_dot = dot(screen, CLOCK_HAND_DOT);
    s_ready = true;
}

static void paint_volume(const face_rim_view_t *v)
{
    rim_cue_shown_t shown;
    rim_cue_shown(v, &shown);
    bool on = shown.volume;
    show(s_vol_track, on);
    show(s_vol, on && v->volume > 0);
    if (!on) {
        s_vol_opa = -1;
        return;
    }
    if (v->volume_alpha != s_vol_opa) {
        s_vol_opa = v->volume_alpha;
        lv_obj_set_style_opa(s_vol_track, (lv_opa_t)v->volume_alpha, 0);
        lv_obj_set_style_opa(s_vol, (lv_opa_t)v->volume_alpha, 0);
    }
    if (v->volume != s_vol_shown || v->accent_rgb != s_accent) {
        s_vol_shown = v->volume;
        rim_arc_t a = rim_cue_volume(v->volume);
        lv_obj_set_style_arc_color(s_vol, lv_color_hex(v->accent_rgb), LV_PART_INDICATOR);
        lv_arc_set_angles(s_vol, a.start, a.end);
    }
}

static void paint_hold(const face_rim_view_t *v)
{
    rim_cue_shown_t shown;
    rim_cue_shown(v, &shown);
    bool on = shown.hold;
    show(s_hold, on);
    if (!on) {
        s_hold_shown = -2;
        return;
    }
    /* Quantise to 2 % so the fill repaints about 50 times over a hold. */
    int q = v->hold_permille / 20;
    if (q != s_hold_shown) {
        s_hold_shown = q;
        rim_arc_t a = rim_cue_fill(q * 20);
        lv_obj_set_style_arc_color(s_hold, lv_color_hex(v->accent_rgb), LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(s_hold, LV_OPA_80, LV_PART_INDICATOR);
        lv_arc_set_angles(s_hold, a.start, a.end);
    }
}

static void paint_ring(const face_rim_view_t *v)
{
    rim_cue_shown_t shown;
    rim_cue_shown(v, &shown);
    int opa = -1;
    uint32_t rgb = 0xFFB020;
    if (shown.ring) {
        opa = rim_cue_ring_opa_paced(v->now_ms, v->reduced_motion);
    }
    show(s_ring, opa >= 0);
    if (opa < 0) {
        s_ring_opa = -1;
        return;
    }
    if (s_ring_img) {
        if (rgb != s_ring_rgb || s_ring_opa < 0) {
            s_ring_rgb = rgb;
            lv_obj_set_style_image_recolor(s_ring, lv_color_hex(rgb), 0);
        }
        if (opa != s_ring_opa) {
            s_ring_opa = opa;
            /* Bake the pulse opacity into the A8 pixels and keep the image
             * at full opacity, so LVGL's masked blend skips the transparent
             * inside instead of blending the whole box. */
            if (s_ring_n > 0) {
                rim_ring_apply_opa_sparse(s_ring_px, s_ring_idx, s_ring_vals, s_ring_n, opa);
            } else {
                rim_ring_apply_opa(s_ring_px, s_ring_cov, RING_SIZE, opa);
            }
#if defined(LV_CACHE_DEF_SIZE) && LV_CACHE_DEF_SIZE > 0
            lv_image_cache_drop(&s_ring_dsc);
#endif
            lv_obj_invalidate(s_ring);
        }
        return;
    }
    if (rgb != s_ring_rgb || s_ring_opa < 0) {
        s_ring_rgb = rgb;
        lv_obj_set_style_border_color(s_ring, lv_color_hex(rgb), 0);
    }
    if (opa != s_ring_opa) {
        s_ring_opa = opa;
        lv_obj_set_style_border_opa(s_ring, (lv_opa_t)opa, 0);
    }
}

static void paint_ota(const face_rim_view_t *v)
{
    rim_cue_shown_t shown;
    rim_cue_shown(v, &shown);
    bool on = shown.ota;
    show(s_ota, on);
    if (!on) {
        s_ota_shown = -2;
        return;
    }
    if (s_ota_shown < 0) {
        lv_obj_set_style_arc_color(s_ota, lv_color_hex(OTA_VIEW_TRACK_RGB), LV_PART_MAIN);
        lv_obj_set_style_arc_opa(s_ota, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_arc_color(s_ota, lv_color_hex(OTA_VIEW_RING_RGB), LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(s_ota, LV_OPA_COVER, LV_PART_INDICATOR);
    }
    if (v->ota_permille != s_ota_shown) {
        s_ota_shown = v->ota_permille;
        rim_arc_t a = rim_cue_fill(v->ota_permille);
        lv_arc_set_angles(s_ota, a.start, a.end);
    }
}

static void paint_clock(const face_rim_view_t *v)
{
    rim_cue_shown_t shown;
    rim_cue_shown(v, &shown);
    bool on = shown.clock;
    int key = on ? ((int)v->clock_mode * 10000 + v->hour * 100 + v->minute) : -1;
    if (key == s_clock_key && v->accent_rgb == s_accent) {
        return;
    }
    s_clock_key = key;
    for (int i = 0; i < 12; i++) {
        show(s_dots[i], on);
    }
    show(s_hour_arc, on);
    show(s_min_dot, on);
    if (!on) {
        return;
    }
    lv_opa_t opa = (lv_opa_t)rim_clock_opa(v->clock_mode);
    for (int i = 0; i < 12; i++) {
        lv_obj_set_style_opa(s_dots[i], (lv_opa_t)(opa * 3 / 4), 0);
    }
    int hour_deg10 = rim_clock_hour_deg10(v->hour, v->minute);
    if (hour_deg10 < 50) {
        show(s_hour_arc, false);
    } else {
        lv_obj_set_style_opa(s_hour_arc, (lv_opa_t)(opa / 2), 0);
        lv_arc_set_angles(s_hour_arc, rim_clock_lv_deg(0), rim_clock_lv_deg(hour_deg10));
    }
    lv_obj_set_style_opa(s_min_dot, opa, 0);
    lv_obj_set_style_bg_color(s_min_dot, lv_color_hex(v->accent_rgb), 0);
    place_dot(s_min_dot, rim_clock_minute_deg10(v->minute, 0), RIM_HAND_RADIUS, CLOCK_HAND_DOT);
}

void face_rim_paint(const face_rim_view_t *view)
{
    if (!s_ready || view == NULL) {
        return;
    }
    paint_volume(view);
    paint_hold(view);
    paint_ring(view);
    paint_ota(view);
    paint_clock(view);
    s_accent = view->accent_rgb;
}
