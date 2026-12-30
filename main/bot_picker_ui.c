#include "bot_store.h"

#include <stdio.h>
#include <string.h>

#include "audio_pipeline.h"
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
static lv_obj_t *s_glow;
static lv_obj_t *s_think;
static lv_obj_t *s_label;
static lv_obj_t *s_slot[BOT_REG_MAX];
static lv_obj_t *s_ring[BOT_REG_MAX];
static lv_obj_t *s_halo[BOT_REG_MAX];
static lv_image_dsc_t s_face_dsc;
static lv_image_dsc_t s_ring_dsc[BOT_REG_MAX];
static lv_timer_t *s_blink;
static bool s_ui;
static bool s_eyes_hidden;
static bool s_face_live;
static bool s_closing;
static int s_voice = -1;
static int s_speak_bucket = -1;
static int s_listen_bucket = -1;
static int s_face_px;
static int s_face_y;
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

static void anim_scale(void *var, int32_t v)
{
    lv_image_set_scale((lv_obj_t *)var, (uint32_t)v);
}

static void anim_y(void *var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *)var, v);
}

static void anim_border_opa(void *var, int32_t v)
{
    lv_obj_set_style_border_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

static void anim_arc(void *var, int32_t v)
{
    lv_arc_set_rotation((lv_obj_t *)var, v);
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

static void stop_face_motion(void)
{
    if (s_face != NULL) {
        lv_anim_delete(s_face, anim_scale);
        lv_anim_delete(s_face, anim_y);
        lv_anim_delete(s_face, anim_opa);
        lv_image_set_scale(s_face, LV_SCALE_NONE);
        lv_obj_set_style_opa(s_face, LV_OPA_COVER, 0);
        if (s_face_px > 0) {
            lv_obj_set_y(s_face, s_face_y);
        }
    }
    if (s_glow != NULL) {
        lv_anim_delete(s_glow, anim_border_opa);
    }
    if (s_think != NULL) {
        lv_anim_delete(s_think, anim_arc);
    }
    if (s_blink != NULL) {
        lv_timer_pause(s_blink);
    }
    s_face_live = false;
    s_voice = -1;
    s_speak_bucket = -1;
    s_listen_bucket = -1;
}

static void hide_overlay(void)
{
    stop_face_motion();
    set_hidden(s_bg, true);
    set_hidden(s_face, true);
    set_hidden(s_glow, true);
    set_hidden(s_think, true);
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
    lv_anim_delete(s_face, anim_scale);
    lv_anim_delete(s_face, anim_y);
    lv_anim_delete(s_face, anim_opa);
    if (s_blink != NULL) {
        lv_timer_pause(s_blink);
    }
    s_face_live = false;
    set_hidden(s_glow, true);
    set_hidden(s_think, true);
    show_eyes(true);
    start_anim(s_face, anim_opa, lv_obj_get_style_opa(s_face, 0), LV_OPA_TRANSP, 180, 0, leave_done);
}

static void blink_cb(lv_timer_t *timer)
{
    (void)timer;
    if (!s_face_live || s_face == NULL || face_ux_reduced_motion()) {
        return;
    }
    start_anim(s_face, anim_opa, LV_OPA_COVER, LV_OPA_70, 90, 1, NULL);
}

static void start_breathe(void)
{
    int lift = GROKY_PX(4);
    if (s_face == NULL || face_ux_reduced_motion()) {
        return;
    }
    start_anim(s_face, anim_scale, 251, 261, 2000, LV_ANIM_REPEAT_INFINITE, NULL);
    start_anim(s_face, anim_y, s_face_y - lift, s_face_y + lift, 2000, LV_ANIM_REPEAT_INFINITE, NULL);
    if (s_blink != NULL) {
        lv_timer_resume(s_blink);
    }
}

static void enter_done(lv_anim_t *a)
{
    (void)a;
    start_breathe();
}

static void paint_voice(int voice_state)
{
    if (!s_face_live) {
        return;
    }
    if (voice_state == GROKY_STATE_LISTENING) {
        unsigned level = face_level_mic_permille();
        int bucket = (int)(level / 125);
        set_hidden(s_think, true);
        set_hidden(s_glow, false);
        lv_obj_set_style_border_color(s_glow, lv_color_hex(0x7CFFB2), 0);
        if (s_voice != voice_state) {
            start_anim(s_glow, anim_border_opa, LV_OPA_30, LV_OPA_80, 700, LV_ANIM_REPEAT_INFINITE, NULL);
        }
        if (bucket != s_listen_bucket) {
            lv_obj_set_style_border_width(s_glow, GROKY_PX(6 + bucket), 0);
            s_listen_bucket = bucket;
        }
    } else if (voice_state == GROKY_STATE_THINKING) {
        set_hidden(s_glow, true);
        set_hidden(s_think, false);
        lv_anim_delete(s_glow, anim_border_opa);
        if (s_voice != voice_state) {
            start_anim(s_think, anim_arc, 0, 360, 2400, LV_ANIM_REPEAT_INFINITE, NULL);
        }
    } else if (voice_state == GROKY_STATE_SPEAKING) {
        int rms = audio_pipeline_ref_rms();
        int bucket = rms / 400;
        if (bucket > 6) {
            bucket = 6;
        }
        set_hidden(s_think, true);
        set_hidden(s_glow, false);
        lv_anim_delete(s_glow, anim_border_opa);
        lv_obj_set_style_border_color(s_glow, lv_color_hex(0xFFD27A), 0);
        if (bucket != s_speak_bucket || s_voice != voice_state) {
            lv_obj_set_style_border_opa(s_glow, (lv_opa_t)(LV_OPA_30 + bucket * 10), 0);
            lv_obj_set_style_border_width(s_glow, GROKY_PX(6 + bucket), 0);
            s_speak_bucket = bucket;
        }
    } else {
        set_hidden(s_glow, true);
        set_hidden(s_think, true);
        lv_anim_delete(s_glow, anim_border_opa);
        lv_anim_delete(s_think, anim_arc);
    }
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
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_HIDDEN);

    s_glow = lv_obj_create(scr);
    lv_obj_remove_style_all(s_glow);
    lv_obj_set_size(s_glow, GROKY_PANEL_PX - GROKY_PX(18), GROKY_PANEL_PX - GROKY_PX(18));
    lv_obj_center(s_glow);
    lv_obj_set_style_radius(s_glow, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_glow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_glow, GROKY_PX(8), 0);
    lv_obj_set_style_border_color(s_glow, lv_color_hex(0xF4F1EA), 0);
    lv_obj_set_style_border_opa(s_glow, LV_OPA_40, 0);
    lv_obj_remove_flag(s_glow, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_glow, LV_OBJ_FLAG_HIDDEN);

    s_think = lv_arc_create(scr);
    lv_obj_set_size(s_think, GROKY_PANEL_PX - GROKY_PX(16), GROKY_PANEL_PX - GROKY_PX(16));
    lv_obj_center(s_think);
    lv_arc_set_bg_angles(s_think, 0, 360);
    lv_arc_set_angles(s_think, 0, 72);
    lv_obj_set_style_arc_width(s_think, GROKY_PX(6), LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_think, GROKY_PX(6), LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_think, lv_color_hex(0x243044), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_think, lv_color_hex(0x7AA2FF), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(s_think, LV_OPA_40, LV_PART_MAIN);
    lv_obj_remove_style(s_think, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(s_think, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_think, LV_OBJ_FLAG_HIDDEN);

    s_label = lv_label_create(scr);
    lv_obj_set_style_text_color(s_label, lv_color_hex(0xF4F1EA), 0);
    lv_obj_set_style_text_font(s_label, &lv_font_montserrat_20, 0);
    lv_obj_align(s_label, LV_ALIGN_BOTTOM_MID, 0, GROKY_PX(-36));
    lv_obj_add_flag(s_label, LV_OBJ_FLAG_HIDDEN);

    s_blink = lv_timer_create(blink_cb, 5200, NULL);
    lv_timer_pause(s_blink);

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
        pix = bot_store_ring_pixels(i, &px);
        if (pix == NULL || px <= 0) {
            set_hidden(s_slot[i], true);
            continue;
        }
        fill_dsc(&s_ring_dsc[i], pix, px);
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
    const uint8_t *pix = bot_store_face_pixels(&px);
    const char *name = bot_store_selected_name();
    bool avatar = bot_store_selected_has_avatar() && pix != NULL && px > 0;
    stop_face_motion();
    if (avatar) {
        fill_dsc(&s_face_dsc, pix, px);
        lv_image_set_src(s_face, &s_face_dsc);
        lv_image_cache_drop(&s_face_dsc);
        lv_obj_set_size(s_face, px, px);
        lv_image_set_pivot(s_face, px / 2, px / 2);
        s_face_px = px;
        s_face_y = (GROKY_PANEL_PX - px) / 2;
        lv_obj_set_pos(s_face, (GROKY_PANEL_PX - px) / 2, s_face_y);
        set_hidden(s_bg, false);
        set_hidden(s_face, false);
        show_eyes(false);
        s_face_live = true;
        if (face_ux_reduced_motion()) {
            lv_obj_set_style_opa(s_face, LV_OPA_COVER, 0);
            lv_image_set_scale(s_face, LV_SCALE_NONE);
        } else {
            lv_obj_set_style_opa(s_face, LV_OPA_TRANSP, 0);
            lv_image_set_scale(s_face, 230);
            start_anim(s_face, anim_opa, LV_OPA_TRANSP, LV_OPA_COVER, 280, 0, NULL);
            start_anim(s_face, anim_scale, 230, 256, 280, 0, enter_done);
        }
        paint_voice(voice_state);
    } else {
        set_hidden(s_bg, true);
        set_hidden(s_face, true);
        set_hidden(s_glow, true);
        set_hidden(s_think, true);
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
