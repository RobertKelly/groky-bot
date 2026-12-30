#include "bot_store.h"

#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "lvgl.h"

#include "groky_panel.h"
#include "voice_client.h"

static bot_picker_t s_picker;
static lv_obj_t *s_root;
static lv_obj_t *s_name;
static lv_obj_t *s_face;
static lv_obj_t *s_label;
static lv_obj_t *s_ring[BOT_REG_MAX];
static lv_image_dsc_t s_face_dsc;
static lv_image_dsc_t s_ring_dsc[BOT_REG_MAX];
static bool s_ui;
static int s_seen_sel = -1;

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

static void ensure_ui(void)
{
    lv_obj_t *scr;
    if (s_ui) {
        return;
    }
    scr = lv_screen_active();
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
    lv_obj_set_size(s_face, GROKY_PX(BOT_FACE_PX), GROKY_PX(BOT_FACE_PX));
    lv_obj_align(s_face, LV_ALIGN_CENTER, 0, GROKY_PX(-12));
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_HIDDEN);

    s_label = lv_label_create(scr);
    lv_obj_set_style_text_color(s_label, lv_color_hex(0xF4F1EA), 0);
    lv_obj_set_style_text_font(s_label, &lv_font_montserrat_20, 0);
    lv_obj_align(s_label, LV_ALIGN_BOTTOM_MID, 0, GROKY_PX(-36));
    lv_obj_add_flag(s_label, LV_OBJ_FLAG_HIDDEN);

    bot_picker_init(&s_picker);
    s_ui = true;
}

static void paint_ring(void)
{
    int count = bot_store_count();
    int highlight = s_picker.highlight;
    bot_entry_t bot;
    for (int i = 0; i < BOT_REG_MAX; i++) {
        int x = 0;
        int y = 0;
        int px = 0;
        const uint16_t *pix;
        if (i >= count) {
            lv_obj_add_flag(s_ring[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        pix = bot_store_ring_pixels(i, &px);
        if (pix == NULL || px <= 0) {
            lv_obj_add_flag(s_ring[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        fill_dsc(&s_ring_dsc[i], pix, px);
        lv_image_set_src(s_ring[i], &s_ring_dsc[i]);
        bot_picker_slot(count, i, GROKY_PANEL_PX, &x, &y);
        lv_obj_set_pos(s_ring[i], x - px / 2, y - px / 2);
        lv_obj_set_style_outline_width(s_ring[i], i == highlight ? GROKY_PX(4) : 0, 0);
        lv_obj_set_style_outline_color(s_ring[i], lv_color_hex(0xF4F1EA), 0);
        lv_obj_remove_flag(s_ring[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (bot_store_copy_entry(highlight, &bot)) {
        lv_label_set_text(s_name, bot.name);
    }
}

bool bot_picker_ui_open_now(void)
{
    return bot_picker_is_open(&s_picker);
}

void bot_picker_ui_open(void)
{
    bot_registry_t snap;
    ensure_ui();
    bot_registry_init(&snap);
    snap.count = bot_store_count();
    snap.selected = 0;
    for (int i = 0; i < snap.count; i++) {
        bot_entry_t e;
        if (bot_store_copy_entry(i, &e) && strcmp(e.id, bot_store_selected_id()) == 0) {
            snap.selected = i;
        }
    }
    (void)bot_picker_open(&s_picker, &snap, 0);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    paint_ring();
}

void bot_picker_ui_close(void)
{
    bot_picker_close(&s_picker);
    if (s_root != NULL) {
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    }
}

void bot_picker_ui_encoder(int delta, bool pressed)
{
    bot_registry_t snap;
    if (!bot_picker_is_open(&s_picker)) {
        return;
    }
    bot_registry_init(&snap);
    snap.count = bot_store_count();
    if (delta != 0) {
        bot_picker_rotate(&s_picker, &snap, delta, 0);
        paint_ring();
    }
    if (pressed) {
        (void)bot_store_select_index(s_picker.highlight);
        voice_client_refresh_session();
        bot_picker_ui_close();
    }
}

void bot_picker_ui_tick(int64_t now_ms, bool down, int x, int y, bool released, int dx, int dy, bool tap)
{
    ensure_ui();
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
    paint_ring();
}

void bot_face_ui_tick(int voice_state)
{
    int px = 0;
    const uint16_t *pix;
    const char *name;
    int sel;
    ensure_ui();
    if (bot_picker_is_open(&s_picker) || bot_store_is_groky()) {
        lv_obj_add_flag(s_face, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_label, LV_OBJ_FLAG_HIDDEN);
        s_seen_sel = -1;
        return;
    }
    pix = bot_store_face_pixels(&px);
    name = bot_store_selected_name();
    sel = 0;
    for (int i = 0; i < bot_store_count(); i++) {
        bot_entry_t e;
        if (bot_store_copy_entry(i, &e) && strcmp(e.id, bot_store_selected_id()) == 0) {
            sel = i;
            break;
        }
    }
    if (pix != NULL && px > 0) {
        if (bot_store_take_dirty() || s_seen_sel != sel) {
            fill_dsc(&s_face_dsc, pix, px);
            lv_image_set_src(s_face, &s_face_dsc);
            lv_image_cache_drop(&s_face_dsc);
            s_seen_sel = sel;
        }
        lv_obj_remove_flag(s_face, LV_OBJ_FLAG_HIDDEN);
        if (voice_state == 1 || voice_state == 2 || voice_state == 3) {
            int64_t phase = (esp_timer_get_time() / 1000) % 1200;
            lv_obj_set_style_opa(s_face, phase < 600 ? LV_OPA_COVER : LV_OPA_70, 0);
        } else {
            lv_obj_set_style_opa(s_face, LV_OPA_COVER, 0);
        }
    }
    lv_label_set_text(s_label, name);
    lv_obj_remove_flag(s_label, LV_OBJ_FLAG_HIDDEN);
}
