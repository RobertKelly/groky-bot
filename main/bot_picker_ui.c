#include "bot_avatar.h"
#include "bot_store.h"

#include <stdio.h>
#include <string.h>

#include "audio_pipeline.h"
#include "bot_face_anim.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "face_level.h"
#include "face_ux.h"
#include "face_vec_view.h"
#include "groky.h"
#include "groky_panel.h"
#include "lvgl.h"
#include "voice_client.h"

static bot_picker_t s_picker;
static bot_face_seen_t s_seen;
static lv_obj_t *s_scr;
static lv_obj_t *s_root;
static lv_obj_t *s_dim;
static lv_obj_t *s_name;
static lv_obj_t *s_bg;
static lv_obj_t *s_face;
static lv_obj_t *s_rim;
static lv_obj_t *s_label;
static lv_obj_t *s_slot[BOT_REG_MAX];
static lv_obj_t *s_ring[BOT_REG_MAX];
static lv_obj_t *s_halo[BOT_REG_MAX];
static lv_image_dsc_t s_face_dsc;
static lv_image_dsc_t s_rim_dsc;
static lv_image_dsc_t s_ring_dsc[BOT_REG_MAX];
static uint8_t *s_face_copy;
static uint8_t *s_ring_copy[BOT_REG_MAX];
static size_t s_face_copy_cap;
static size_t s_ring_copy_cap;
static bool s_ui;
static bool s_eyes_hidden;
static bool s_face_live;
static bool s_closing;
static int s_voice = -1;
static int s_rim_width = -1;
static int s_rim_opa = -1;
static int s_rim_think = -2;
static int s_face_px;
static int s_face_y;
static int64_t s_rim_ms;
static uint8_t *s_rim_cov;
static uint8_t *s_rim_inset;
static uint8_t *s_rim_px;
static uint16_t *s_rim_deg;
static uint32_t *s_rim_idx;
static int s_rim_n;
static int s_rim_size;
static char s_label_text[BOT_NAME_MAX];
static char s_ring_name[BOT_NAME_MAX];

static void fill_dsc(lv_image_dsc_t *dsc, const uint8_t *px, int n)
{
    memset(dsc, 0, sizeof(*dsc));
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_RGB565A8;
    dsc->header.w = (uint32_t)n;
    dsc->header.h = (uint32_t)n;
    dsc->header.stride = (uint32_t)n * 2;
    dsc->data_size = (uint32_t)n * (uint32_t)n * 3;
    dsc->data = px;
}

static void set_hidden(lv_obj_t *obj, bool hidden)
{
    if (obj == NULL) {
        return;
    }
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) == hidden) {
        return;
    }
    if (hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static void anim_opa(void *var, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

static void start_anim(void *var, lv_anim_exec_xcb_t cb, int32_t from, int32_t to, uint32_t ms, uint32_t repeat,
                       lv_anim_completed_cb_t done)
{
    lv_anim_t a;
    lv_anim_delete(var, cb);
    lv_anim_init(&a);
    lv_anim_set_var(&a, var);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    if (repeat != 0) {
        lv_anim_set_repeat_count(&a, repeat);
        lv_anim_set_reverse_duration(&a, ms);
    }
    if (done != NULL) {
        lv_anim_set_completed_cb(&a, done);
    }
    lv_anim_start(&a);
}

static void show_eyes(bool show)
{
    if (show && s_eyes_hidden) {
        face_vec_view_show(true);
        s_eyes_hidden = false;
    } else if (!show && !s_eyes_hidden) {
        face_vec_view_show(false);
        s_eyes_hidden = true;
    }
}

static void invalidate_rim(void)
{
    bot_face_band_t bands[4];
    lv_display_t *disp;
    int rim = BOT_FACE_RIM_MAX_PX + 4;
    if (s_rim == NULL) {
        return;
    }
    disp = lv_obj_get_display(s_rim);
    if (disp == NULL || bot_face_rim_bands(GROKY_PANEL_PX, rim, bands) < 0) {
        return;
    }
    for (int i = 0; i < 4; i++) {
        lv_area_t area;
        area.x1 = bands[i].x;
        area.y1 = bands[i].y;
        area.x2 = bands[i].x + bands[i].w - 1;
        area.y2 = bands[i].y + bands[i].h - 1;
        lv_obj_invalidate_area(s_rim, &area);
    }
}

static void stop_face_motion(void)
{
    if (s_face != NULL) {
        lv_anim_delete(s_face, anim_opa);
        lv_obj_set_style_opa(s_face, LV_OPA_COVER, 0);
        if (s_face_px > 0) {
            lv_obj_set_y(s_face, s_face_y);
        }
    }
    s_face_live = false;
    s_voice = -1;
    s_rim_width = -1;
    s_rim_opa = -1;
    s_rim_think = -2;
    s_rim_ms = 0;
}

static void hide_overlay(void)
{
    stop_face_motion();
    set_hidden(s_bg, true);
    set_hidden(s_face, true);
    set_hidden(s_rim, true);
    set_hidden(s_label, true);
    show_eyes(true);
}

static void leave_done(lv_anim_t *a)
{
    (void)a;
    hide_overlay();
}

static void leave_overlay(void)
{
    if (s_face == NULL || lv_obj_has_flag(s_face, LV_OBJ_FLAG_HIDDEN) || face_ux_reduced_motion()) {
        hide_overlay();
        return;
    }
    lv_anim_delete(s_face, anim_opa);
    s_face_live = false;
    set_hidden(s_rim, true);
    show_eyes(true);
    start_anim(s_face, anim_opa, lv_obj_get_style_opa(s_face, 0), LV_OPA_TRANSP, BOT_FACE_CROSSFADE_MS, 0, leave_done);
}

static void paint_voice(int voice_state)
{
    int64_t now_ms;
    unsigned level = 0;
    int width;
    int opa;
    int think = -1;
    uint32_t rgb = 0xF4F1EA;
    if (!s_face_live || s_rim == NULL || s_rim_px == NULL || s_rim_n <= 0) {
        return;
    }
    now_ms = esp_timer_get_time() / 1000;
    if (face_ux_reduced_motion()) {
        set_hidden(s_rim, true);
        s_voice = voice_state;
        return;
    }
    if (!bot_face_anim_due(now_ms, s_rim_ms) && s_voice == voice_state) {
        return;
    }
    if (voice_state == GROKY_STATE_LISTENING) {
        level = bot_face_level_listen(face_level_mic_permille());
        rgb = 0x7CFFB2;
    } else if (voice_state == GROKY_STATE_SPEAKING) {
        level = bot_face_level_speak(audio_pipeline_ref_rms());
        rgb = 0xFFD27A;
    } else if (voice_state == GROKY_STATE_THINKING) {
        think = bot_face_think_deg(now_ms);
        rgb = 0x7AA2FF;
    }
    width = bot_face_rim_width(voice_state, level);
    opa = bot_face_rim_opa(voice_state, level, now_ms);
    if (width == s_rim_width && opa == s_rim_opa && think == s_rim_think && s_voice == voice_state) {
        s_rim_ms = now_ms;
        return;
    }
    if (s_voice != voice_state) {
        lv_obj_set_style_image_recolor(s_rim, lv_color_hex(rgb), 0);
    }
    bot_face_rim_paint(s_rim_px, s_rim_idx, s_rim_cov, s_rim_inset, s_rim_deg, s_rim_n, width, opa, think);
    lv_image_cache_drop(&s_rim_dsc);
    set_hidden(s_rim, false);
    invalidate_rim();
    s_rim_width = width;
    s_rim_opa = opa;
    s_rim_think = think;
    s_rim_ms = now_ms;
    s_voice = voice_state;
}

static void style_slot_image(lv_obj_t *img)
{
    lv_obj_set_style_bg_opa(img, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(img, 0, 0);
    lv_obj_set_style_outline_width(img, 0, 0);
    lv_obj_set_style_shadow_width(img, 0, 0);
    lv_obj_set_style_radius(img, 0, 0);
    lv_image_set_antialias(img, true);
}

void bot_picker_ui_init(void *screen)
{
    lv_obj_t *scr = (lv_obj_t *)screen;
    int ring_px = GROKY_PX(BOT_RING_PX);
    if (s_ui || scr == NULL) {
        return;
    }
    s_scr = scr;
    s_root = lv_obj_create(scr);
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, GROKY_PANEL_PX, GROKY_PANEL_PX);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);

    s_dim = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_dim);
    lv_obj_set_size(s_dim, GROKY_PANEL_PX, GROKY_PANEL_PX);
    lv_obj_set_style_bg_color(s_dim, lv_color_hex(0x07080A), 0);
    lv_obj_set_style_bg_opa(s_dim, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(s_dim, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(s_dim, LV_OBJ_FLAG_CLICKABLE);

    s_name = lv_label_create(s_root);
    lv_obj_set_style_text_color(s_name, lv_color_hex(0xF4F1EA), 0);
    lv_obj_set_style_text_font(s_name, &lv_font_montserrat_20, 0);
    lv_obj_center(s_name);

    for (int i = 0; i < BOT_REG_MAX; i++) {
        s_slot[i] = lv_obj_create(s_root);
        lv_obj_remove_style_all(s_slot[i]);
        lv_obj_set_size(s_slot[i], ring_px + GROKY_PX(12), ring_px + GROKY_PX(12));
        lv_obj_set_style_bg_opa(s_slot[i], LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(s_slot[i], 0, 0);
        lv_obj_set_style_shadow_width(s_slot[i], 0, 0);
        lv_obj_remove_flag(s_slot[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_slot[i], LV_OBJ_FLAG_HIDDEN);

        s_halo[i] = lv_obj_create(s_slot[i]);
        lv_obj_remove_style_all(s_halo[i]);
        lv_obj_set_size(s_halo[i], ring_px + GROKY_PX(10), ring_px + GROKY_PX(10));
        lv_obj_center(s_halo[i]);
        lv_obj_set_style_radius(s_halo[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(s_halo[i], LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(s_halo[i], GROKY_PX(3), 0);
        lv_obj_set_style_border_color(s_halo[i], lv_color_hex(0xF4F1EA), 0);
        lv_obj_set_style_border_opa(s_halo[i], LV_OPA_COVER, 0);
        lv_obj_remove_flag(s_halo[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_halo[i], LV_OBJ_FLAG_HIDDEN);

        s_ring[i] = lv_image_create(s_slot[i]);
        lv_obj_set_size(s_ring[i], ring_px, ring_px);
        lv_obj_center(s_ring[i]);
        style_slot_image(s_ring[i]);
    }

    s_bg = lv_obj_create(scr);
    lv_obj_remove_style_all(s_bg);
    lv_obj_set_size(s_bg, GROKY_PANEL_PX, GROKY_PANEL_PX);
    lv_obj_set_style_bg_color(s_bg, lv_color_hex(0x1A2230), 0);
    lv_obj_set_style_bg_grad_color(s_bg, lv_color_hex(0x07080C), 0);
    lv_obj_set_style_bg_grad_dir(s_bg, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(s_bg, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_bg, LV_OBJ_FLAG_HIDDEN);

    s_face = lv_image_create(scr);
    style_slot_image(s_face);
    lv_image_set_antialias(s_face, false);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_HIDDEN);

    s_rim_size = GROKY_PANEL_PX;
    {
        size_t bytes = (size_t)s_rim_size * (size_t)s_rim_size;
        int cap = s_rim_size * BOT_FACE_RIM_MAX_PX * 6;
        s_rim_cov = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        s_rim_px = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        s_rim_idx = heap_caps_malloc((size_t)cap * sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        s_rim_inset = heap_caps_malloc((size_t)cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        s_rim_deg = heap_caps_malloc((size_t)cap * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (s_rim_cov != NULL && s_rim_px != NULL && s_rim_idx != NULL && s_rim_inset != NULL && s_rim_deg != NULL) {
            s_rim_n = bot_face_rim_build(s_rim_cov, s_rim_inset, s_rim_deg, s_rim_idx, cap, s_rim_size,
                                         BOT_FACE_RIM_MAX_PX);
        }
    }
    s_face_copy_cap = bot_avatar_bytes(GROKY_PANEL_PX);
    s_ring_copy_cap = bot_avatar_bytes(GROKY_PX(BOT_RING_PX));
    s_face_copy = heap_caps_malloc(s_face_copy_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    for (int i = 0; i < BOT_REG_MAX; i++) {
        s_ring_copy[i] = heap_caps_malloc(s_ring_copy_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }

    s_rim = lv_image_create(scr);
    lv_obj_remove_flag(s_rim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_rim, LV_OBJ_FLAG_SCROLLABLE);
    if (s_rim_px != NULL && s_rim_n > 0) {
        memset(&s_rim_dsc, 0, sizeof(s_rim_dsc));
        s_rim_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        s_rim_dsc.header.cf = LV_COLOR_FORMAT_A8;
        s_rim_dsc.header.w = (uint32_t)s_rim_size;
        s_rim_dsc.header.h = (uint32_t)s_rim_size;
        s_rim_dsc.header.stride = (uint32_t)s_rim_size;
        s_rim_dsc.data_size = (uint32_t)s_rim_size * (uint32_t)s_rim_size;
        s_rim_dsc.data = s_rim_px;
        lv_image_set_src(s_rim, &s_rim_dsc);
        lv_obj_set_style_image_recolor_opa(s_rim, LV_OPA_COVER, 0);
        lv_obj_set_style_image_opa(s_rim, LV_OPA_COVER, 0);
    }
    lv_obj_center(s_rim);
    lv_obj_add_flag(s_rim, LV_OBJ_FLAG_HIDDEN);

    s_label = lv_label_create(scr);
    lv_obj_set_style_text_color(s_label, lv_color_hex(0xF4F1EA), 0);
    lv_obj_set_style_text_font(s_label, &lv_font_montserrat_20, 0);
    lv_obj_align(s_label, LV_ALIGN_BOTTOM_MID, 0, GROKY_PX(-36));
    lv_obj_add_flag(s_label, LV_OBJ_FLAG_HIDDEN);

    bot_picker_init(&s_picker);
    bot_face_seen_init(&s_seen);
    s_label_text[0] = '\0';
    s_ring_name[0] = '\0';
    s_ui = true;
}

static void paint_ring(void)
{
    int count = bot_store_count();
    int highlight = s_picker.highlight;
    int slot = GROKY_PX(BOT_RING_PX) + GROKY_PX(12);
    char name[BOT_NAME_MAX];
    for (int i = 0; i < BOT_REG_MAX; i++) {
        int x = 0;
        int y = 0;
        int px = 0;
        const uint8_t *pix;
        if (i >= count) {
            set_hidden(s_slot[i], true);
            continue;
        }
        if (s_ring_copy[i] == NULL || !bot_store_copy_ring(i, s_ring_copy[i], s_ring_copy_cap, &px) || px <= 0) {
            set_hidden(s_slot[i], true);
            continue;
        }
        fill_dsc(&s_ring_dsc[i], s_ring_copy[i], px);
        lv_image_set_src(s_ring[i], &s_ring_dsc[i]);
        lv_image_cache_drop(&s_ring_dsc[i]);
        bot_picker_slot(count, i, GROKY_PANEL_PX, &x, &y);
        lv_obj_set_pos(s_slot[i], x - slot / 2, y - slot / 2);
        if (i == highlight) {
            lv_obj_remove_flag(s_halo[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_halo[i], LV_OBJ_FLAG_HIDDEN);
        }
        set_hidden(s_slot[i], false);
    }
    if (bot_store_copy_name(highlight, name, sizeof(name)) && strcmp(s_ring_name, name) != 0) {
        snprintf(s_ring_name, sizeof(s_ring_name), "%s", name);
        lv_label_set_text(s_name, s_ring_name);
    }
}

static void paint_face(int voice_state)
{
    int px = 0;
    const char *name = bot_store_selected_name();
    bool avatar = bot_store_selected_has_avatar() && s_face_copy != NULL &&
                  bot_store_copy_face(s_face_copy, s_face_copy_cap, &px) && px > 0;
    stop_face_motion();
    if (avatar) {
        fill_dsc(&s_face_dsc, s_face_copy, px);
        lv_image_set_src(s_face, &s_face_dsc);
        lv_image_cache_drop(&s_face_dsc);
        lv_obj_set_size(s_face, px, px);
        s_face_px = px;
        s_face_y = (GROKY_PANEL_PX - px) / 2;
        lv_obj_set_pos(s_face, (GROKY_PANEL_PX - px) / 2, s_face_y);
        set_hidden(s_bg, false);
        set_hidden(s_face, false);
        show_eyes(false);
        s_face_live = true;
        if (face_ux_reduced_motion()) {
            lv_obj_set_style_opa(s_face, LV_OPA_COVER, 0);
        } else {
            lv_obj_set_style_opa(s_face, LV_OPA_TRANSP, 0);
            start_anim(s_face, anim_opa, LV_OPA_TRANSP, LV_OPA_COVER, BOT_FACE_CROSSFADE_MS, 0, NULL);
        }
        paint_voice(voice_state);
    } else {
        set_hidden(s_bg, true);
        set_hidden(s_face, true);
        set_hidden(s_rim, true);
        show_eyes(true);
    }
    if (name != NULL && strcmp(s_label_text, name) != 0) {
        snprintf(s_label_text, sizeof(s_label_text), "%s", name);
        lv_label_set_text(s_label, s_label_text);
    }
    set_hidden(s_label, false);
}

static void close_done(lv_anim_t *a)
{
    (void)a;
    s_closing = false;
    set_hidden(s_root, true);
    lv_obj_set_style_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(s_dim, LV_OPA_TRANSP, 0);
}

bool bot_picker_ui_open_now(void)
{
    return bot_picker_is_open(&s_picker) || s_closing;
}

void bot_picker_ui_open(void)
{
    int count;
    int selected;
    if (!s_ui) {
        bot_picker_ui_init(s_scr != NULL ? s_scr : lv_screen_active());
    }
    count = bot_store_count();
    selected = bot_store_selected_index();
    (void)bot_picker_open_at(&s_picker, count, selected, 0);
    s_closing = false;
    lv_anim_delete(s_root, anim_opa);
    lv_anim_delete(s_dim, anim_opa);
    set_hidden(s_root, false);
    hide_overlay();
    paint_ring();
    lv_obj_set_style_opa(s_root, LV_OPA_TRANSP, 0);
    lv_obj_set_style_opa(s_dim, LV_OPA_TRANSP, 0);
    start_anim(s_root, anim_opa, LV_OPA_TRANSP, LV_OPA_COVER, 220, 0, NULL);
    start_anim(s_dim, anim_opa, LV_OPA_TRANSP, LV_OPA_70, 220, 0, NULL);
    (void)bot_face_seen_update(&s_seen, BOT_FACE_PICKER, selected, s_picker.highlight, count, 0, false);
}

void bot_picker_ui_close(void)
{
    if (!bot_picker_is_open(&s_picker) && !s_closing) {
        return;
    }
    bot_picker_close(&s_picker);
    if (s_root == NULL || lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN)) {
        s_closing = false;
        return;
    }
    s_closing = true;
    lv_anim_delete(s_root, anim_opa);
    lv_anim_delete(s_dim, anim_opa);
    start_anim(s_dim, anim_opa, lv_obj_get_style_opa(s_dim, 0), LV_OPA_TRANSP, 180, 0, NULL);
    start_anim(s_root, anim_opa, lv_obj_get_style_opa(s_root, 0), LV_OPA_TRANSP, 180, 0, close_done);
}

void bot_picker_ui_encoder(int delta, bool pressed)
{
    int count;
    if (!bot_picker_is_open(&s_picker)) {
        return;
    }
    count = bot_store_count();
    if (delta != 0) {
        bot_picker_rotate_n(&s_picker, count, delta, 0);
        paint_ring();
        (void)bot_face_seen_update(&s_seen, BOT_FACE_PICKER, bot_store_selected_index(), s_picker.highlight, count, 0,
                                   false);
    }
    if (pressed) {
        (void)bot_store_select_index(s_picker.highlight);
        voice_client_refresh_session();
        bot_picker_ui_close();
    }
}

void bot_picker_ui_tick(int64_t now_ms, bool down, int x, int y, bool released, int dx, int dy, bool tap)
{
    int paint;
    int count;
    if (!s_ui) {
        return;
    }
    if (!bot_picker_is_open(&s_picker)) {
        return;
    }
    if (s_picker.idle_ms == 0) {
        s_picker.idle_ms = now_ms;
    }
    if (down) {
        bot_picker_note(&s_picker, now_ms);
    }
    if (released && bot_picker_close_swipe(dx, dy)) {
        bot_picker_ui_close();
        return;
    }
    if (tap) {
        int hit = bot_picker_hit(bot_store_count(), x, y, GROKY_PANEL_PX);
        if (hit >= 0) {
            (void)bot_store_select_index(hit);
            voice_client_refresh_session();
            bot_picker_ui_close();
            return;
        }
    }
    if (bot_picker_tick(&s_picker, now_ms)) {
        bot_picker_ui_close();
        return;
    }
    count = bot_store_count();
    paint = bot_face_seen_update(&s_seen, BOT_FACE_PICKER, bot_store_selected_index(), s_picker.highlight, count, 0,
                                 bot_store_take_dirty());
    if ((paint & BOT_PAINT_RING) != 0) {
        paint_ring();
    }
}

void bot_face_ui_tick(int voice_state)
{
    int mode;
    int sel;
    int paint;
    bool dirty;
    if (!s_ui) {
        return;
    }
    if (bot_picker_is_open(&s_picker) || s_closing) {
        hide_overlay();
        return;
    }
    if (bot_store_is_groky()) {
        paint = bot_face_seen_update(&s_seen, BOT_FACE_GROKY, 0, 0, bot_store_count(), voice_state, false);
        if ((paint & BOT_PAINT_HIDE) != 0) {
            leave_overlay();
        } else if (s_face != NULL && lv_obj_has_flag(s_face, LV_OBJ_FLAG_HIDDEN) &&
                   ((s_bg != NULL && !lv_obj_has_flag(s_bg, LV_OBJ_FLAG_HIDDEN)) ||
                    (s_rim != NULL && !lv_obj_has_flag(s_rim, LV_OBJ_FLAG_HIDDEN)) ||
                    (s_label != NULL && !lv_obj_has_flag(s_label, LV_OBJ_FLAG_HIDDEN)))) {
            hide_overlay();
        }
        return;
    }
    sel = bot_store_selected_index();
    dirty = bot_store_take_dirty();
    mode = BOT_FACE_BOT;
    paint = bot_face_seen_update(&s_seen, mode, sel, 0, bot_store_count(), voice_state, dirty);
    if ((paint & BOT_PAINT_FACE) != 0) {
        paint_face(voice_state);
        return;
    }
    if (bot_store_selected_has_avatar()) {
        show_eyes(false);
        paint_voice(voice_state);
    }
}
