#include "bot_store.h"

#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "lvgl.h"

#include "face_vec_view.h"
#include "groky.h"
#include "groky_panel.h"
#include "voice_client.h"

static bot_picker_t s_picker;
static bot_face_seen_t s_seen;
static lv_obj_t *s_scr;
static lv_obj_t *s_root;
static lv_obj_t *s_name;
static lv_obj_t *s_face;
static lv_obj_t *s_glow;
static lv_obj_t *s_label;
static lv_obj_t *s_ring[BOT_REG_MAX];
static lv_image_dsc_t s_face_dsc;
static lv_image_dsc_t s_ring_dsc[BOT_REG_MAX];
static bool s_ui;
static bool s_eyes_hidden;
static int s_pulse_bucket = -1;
static int s_glow_voice = -1;
static char s_label_text[BOT_NAME_MAX];
static char s_ring_name[BOT_NAME_MAX];

static void fill_dsc(lv_image_dsc_t *dsc, const uint16_t *px, int n)
{
    memset(dsc, 0, sizeof(*dsc));
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_RGB565;
    dsc->header.w = (uint32_t)n;
    dsc->header.h = (uint32_t)n;
    dsc->header.stride = (uint32_t)n * 2;
    dsc->data_size = (uint32_t)n * (uint32_t)n * 2;
    dsc->data = (const uint8_t *)px;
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

void bot_picker_ui_init(void *screen)
{
    lv_obj_t *scr = (lv_obj_t *)screen;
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

    s_name = lv_label_create(s_root);
    lv_obj_set_style_text_color(s_name, lv_color_hex(0xF4F1EA), 0);
    lv_obj_set_style_text_font(s_name, &lv_font_montserrat_20, 0);
    lv_obj_center(s_name);

    for (int i = 0; i < BOT_REG_MAX; i++) {
        s_ring[i] = lv_image_create(s_root);
        lv_obj_set_size(s_ring[i], GROKY_PX(BOT_RING_PX), GROKY_PX(BOT_RING_PX));
        lv_obj_add_flag(s_ring[i], LV_OBJ_FLAG_HIDDEN);
    }

    s_face = lv_image_create(scr);
    lv_obj_set_size(s_face, GROKY_PANEL_PX, GROKY_PANEL_PX);
    lv_obj_set_pos(s_face, 0, 0);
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

static void hide_overlay(void)
{
    set_hidden(s_face, true);
    set_hidden(s_glow, true);
    set_hidden(s_label, true);
    s_pulse_bucket = -1;
    s_glow_voice = -1;
    show_eyes(true);
}

static void paint_glow(int voice_state)
{
    int bucket = 0;
    uint32_t color = 0xF4F1EA;
    lv_opa_t opa = LV_OPA_40;
    if (voice_state == GROKY_STATE_LISTENING) {
        color = 0x7CFFB2;
        opa = LV_OPA_70;
    } else if (voice_state == GROKY_STATE_THINKING) {
        color = 0x7AA2FF;
        bucket = ((esp_timer_get_time() / 1000) % 1200) < 600 ? 0 : 1;
        opa = bucket == 0 ? LV_OPA_80 : LV_OPA_30;
    } else if (voice_state == GROKY_STATE_SPEAKING) {
        color = 0xFFD27A;
        bucket = ((esp_timer_get_time() / 1000) % 800) < 400 ? 0 : 1;
        opa = bucket == 0 ? LV_OPA_90 : LV_OPA_40;
    } else {
        set_hidden(s_glow, true);
        s_glow_voice = voice_state;
        s_pulse_bucket = -1;
        return;
    }
    if (s_glow_voice != voice_state || s_pulse_bucket != bucket) {
        lv_obj_set_style_border_color(s_glow, lv_color_hex(color), 0);
        lv_obj_set_style_border_opa(s_glow, opa, 0);
        s_glow_voice = voice_state;
        s_pulse_bucket = bucket;
    }
    set_hidden(s_glow, false);
}

static void paint_ring(void)
{
    int count = bot_store_count();
    int highlight = s_picker.highlight;
    char name[BOT_NAME_MAX];
    for (int i = 0; i < BOT_REG_MAX; i++) {
        int x = 0;
        int y = 0;
        int px = 0;
        const uint16_t *pix;
        if (i >= count) {
            set_hidden(s_ring[i], true);
            continue;
        }
        pix = bot_store_ring_pixels(i, &px);
        if (pix == NULL || px <= 0) {
            set_hidden(s_ring[i], true);
            continue;
        }
        fill_dsc(&s_ring_dsc[i], pix, px);
        lv_image_set_src(s_ring[i], &s_ring_dsc[i]);
        bot_picker_slot(count, i, GROKY_PANEL_PX, &x, &y);
        lv_obj_set_pos(s_ring[i], x - px / 2, y - px / 2);
        lv_obj_set_style_outline_width(s_ring[i], i == highlight ? GROKY_PX(4) : 0, 0);
        lv_obj_set_style_outline_color(s_ring[i], lv_color_hex(0xF4F1EA), 0);
        set_hidden(s_ring[i], false);
    }
    if (bot_store_copy_name(highlight, name, sizeof(name)) && strcmp(s_ring_name, name) != 0) {
        snprintf(s_ring_name, sizeof(s_ring_name), "%s", name);
        lv_label_set_text(s_name, s_ring_name);
    }
}

static void paint_face(int voice_state)
{
    int px = 0;
    const uint16_t *pix = bot_store_face_pixels(&px);
    const char *name = bot_store_selected_name();
    bool avatar = bot_store_selected_has_avatar() && pix != NULL && px > 0;
    if (avatar) {
        fill_dsc(&s_face_dsc, pix, px);
        lv_image_set_src(s_face, &s_face_dsc);
        lv_image_cache_drop(&s_face_dsc);
        lv_obj_set_style_opa(s_face, LV_OPA_COVER, 0);
        set_hidden(s_face, false);
        show_eyes(false);
        paint_glow(voice_state);
    } else {
        set_hidden(s_face, true);
        set_hidden(s_glow, true);
        s_pulse_bucket = -1;
        s_glow_voice = -1;
        show_eyes(true);
    }
    if (name != NULL && strcmp(s_label_text, name) != 0) {
        snprintf(s_label_text, sizeof(s_label_text), "%s", name);
        lv_label_set_text(s_label, s_label_text);
    }
    set_hidden(s_label, false);
}

bool bot_picker_ui_open_now(void)
{
    return bot_picker_is_open(&s_picker);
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
    set_hidden(s_root, false);
    hide_overlay();
    paint_ring();
    (void)bot_face_seen_update(&s_seen, BOT_FACE_PICKER, selected, s_picker.highlight, count, 0, false);
}

void bot_picker_ui_close(void)
{
    bot_picker_close(&s_picker);
    set_hidden(s_root, true);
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
    if (bot_picker_is_open(&s_picker)) {
        hide_overlay();
        return;
    }
    if (bot_store_is_groky()) {
        paint = bot_face_seen_update(&s_seen, BOT_FACE_GROKY, 0, 0, bot_store_count(), voice_state, false);
        if ((paint & BOT_PAINT_HIDE) != 0) {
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
        paint_glow(voice_state);
    }
}
