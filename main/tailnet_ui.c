#include "tailnet_ui.h"

#include <stdatomic.h>
#include <string.h>

#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"

#include "groky_panel.h"
#include "settings_ui.h"
#include "tailnet.h"
#include "tailnet_retry.h"

static const char *TAG = "tailnet_ui";

/* The white card (QR plus a quiet zone) is centred on the round glass.
 * The caption sits above it and the link text below, both on chords
 * wider than their labels. Sizes follow the panel. */
#define QR_PX GROKY_PX(264)
#define QR_PAD GROKY_PX(16)
#define CARD_PX (QR_PX + 2 * QR_PAD)
#define TEXT_W GROKY_PX(440)
#define TICK_MS 500

static atomic_bool s_open;
static lv_obj_t *s_root;
static lv_obj_t *s_badge;
static lv_timer_t *s_timer;
static tailnet_qr_t s_policy;
static char s_shown_url[TAILNET_URL_MAX];
/* LVGL task only (the timer and the click run there). */
/* PSRAM (about 600 bytes), made by tailnet_ui_start(). */
static tailnet_snapshot_t *s_snap;

static void close_overlay(bool async)
{
    if (s_root != NULL) {
        if (async) {
            lv_obj_delete_async(s_root);
        } else {
            lv_obj_delete(s_root);
        }
        s_root = NULL;
    }
    s_shown_url[0] = '\0';
    atomic_store(&s_open, false);
}

static void root_clicked(lv_event_t *e)
{
    (void)e;
    tailnet_qr_dismiss(&s_policy);
    ESP_LOGI(TAG, "login QR dismissed by touch (GET /tailscale still has the link)");
    /* Deleting the clicked object inside its own event: let LVGL do it. */
    close_overlay(true);
}

static void plain(lv_obj_t *obj)
{
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_outline_width(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
}

static lv_obj_t *text(lv_obj_t *parent, const char *str, bool small, uint32_t rgb)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, str);
    lv_obj_set_width(label, TEXT_W);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(rgb), 0);
#if LV_FONT_MONTSERRAT_14
    if (small) {
        lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);
    }
#endif
#if LV_FONT_MONTSERRAT_20
    if (!small) {
        lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
    }
#endif
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
    return label;
}

static void open_overlay(const char *url)
{
    int h = BSP_LCD_V_RES;
    s_root = lv_obj_create(lv_screen_active());
    lv_obj_set_size(s_root, BSP_LCD_H_RES, BSP_LCD_V_RES);
    lv_obj_center(s_root);
    plain(s_root);
    lv_obj_set_style_radius(s_root, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_root, root_clicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t *caption = text(s_root, "Scan to add Groky\nto Tailscale", false, 0xEDEDED);
    lv_obj_align(caption, LV_ALIGN_TOP_MID, 0, h / 2 - CARD_PX / 2 - GROKY_PX(72));

    lv_obj_t *card = lv_obj_create(s_root);
    plain(card);
    lv_obj_set_size(card, CARD_PX, CARD_PX);
    lv_obj_center(card);
    lv_obj_set_style_radius(card, GROKY_PX(12), 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *qr = lv_qrcode_create(card);
    lv_qrcode_set_size(qr, QR_PX);
    lv_qrcode_set_dark_color(qr, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(qr, lv_color_hex(0xFFFFFF));
    lv_obj_center(qr);
    lv_obj_remove_flag(qr, LV_OBJ_FLAG_CLICKABLE);
    if (lv_qrcode_update(qr, url, (uint32_t)strlen(url)) != LV_RESULT_OK) {
        /* Out of LVGL memory or too long: the link text below still works. */
        ESP_LOGW(TAG, "QR encode failed; showing the link as text only");
        lv_obj_delete(qr);
        lv_obj_t *fallback = text(card, "Open the link below\nor http://<groky-ip>/tailscale", true, 0x101010);
        lv_obj_set_width(fallback, CARD_PX - 2 * QR_PAD);
        lv_obj_center(fallback);
    }

    lv_obj_t *link = text(s_root, url, true, 0xB0B0B8);
    lv_obj_align(link, LV_ALIGN_TOP_MID, 0, h / 2 + CARD_PX / 2 + GROKY_PX(16));
    lv_obj_t *hint = text(s_root, "Tap to close", true, 0x808088);
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, h / 2 + CARD_PX / 2 + GROKY_PX(78));

    lv_obj_move_foreground(s_root);
    strncpy(s_shown_url, url, sizeof(s_shown_url) - 1);
    s_shown_url[sizeof(s_shown_url) - 1] = '\0';
    atomic_store(&s_open, true);
    ESP_LOGI(TAG, "login QR on screen");
}

static void paint_badge(void)
{
    bool connected;
    bool hide;
    if (s_badge == NULL || s_snap == NULL) {
        return;
    }
    connected = s_snap->phase == TAILNET_CONNECTED && s_snap->ip != 0;
    hide = connected || settings_ui_is_open() || s_root != NULL;
    if (hide) {
        lv_obj_add_flag(s_badge, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_label_set_text(s_badge, tailnet_gave_up() ? LV_SYMBOL_WARNING : LV_SYMBOL_LOOP);
    lv_obj_set_style_text_color(s_badge, lv_color_hex(tailnet_gave_up() ? 0xC8A060 : 0x8A8A8A), 0);
    lv_obj_remove_flag(s_badge, LV_OBJ_FLAG_HIDDEN);
}

static void tick(lv_timer_t *timer)
{
    (void)timer;
    if (s_snap == NULL) {
        return;
    }
    tailnet_snapshot(s_snap);
    paint_badge();
    int64_t now_ms = esp_timer_get_time() / 1000;
    bool was_dismissed = s_policy.dismissed;
    bool want = tailnet_qr_update(&s_policy, s_snap->phase, s_snap->url, now_ms);
    if (want && s_root == NULL && settings_ui_is_open()) {
        /* The menu wins; the QR comes back when it closes. (Once the QR is
         * up, settings_ui_is_open() reports the QR itself, and the menu
         * cannot open under it: the face's gestures are paused.) */
        want = false;
    }
    if (s_root != NULL && want && strcmp(s_shown_url, s_snap->url) != 0) {
        close_overlay(false); /* a new login link: rebuild */
    }
    if (want && s_root == NULL) {
        open_overlay(s_snap->url);
    } else if (!want && s_root != NULL) {
        ESP_LOGI(TAG, "login QR off (%s)",
                 s_snap->phase != TAILNET_NEEDS_LOGIN ? tailnet_phase_name(s_snap->phase)
                 : was_dismissed                     ? "dismissed"
                                                     : "timed out");
        close_overlay(false);
    }
}

void tailnet_ui_start(void)
{
    if (s_timer != NULL) {
        return;
    }
    if (bsp_display_lock(2000) != ESP_OK) {
        ESP_LOGW(TAG, "no display lock: login QR off (GET /tailscale still works)");
        return;
    }
    if (s_snap == NULL) {
        s_snap = heap_caps_calloc(1, sizeof(*s_snap), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (s_badge == NULL) {
        s_badge = lv_label_create(lv_screen_active());
        lv_label_set_text(s_badge, LV_SYMBOL_LOOP);
        lv_obj_set_style_text_color(s_badge, lv_color_hex(0x8A8A8A), 0);
        lv_obj_set_style_text_opa(s_badge, LV_OPA_70, 0);
        lv_obj_align(s_badge, LV_ALIGN_BOTTOM_MID, 0, -36);
        lv_obj_remove_flag(s_badge, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_badge, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_timer == NULL && s_snap != NULL) {
        tailnet_qr_init(&s_policy);
        s_timer = lv_timer_create(tick, TICK_MS, NULL);
    }
    bsp_display_unlock();
}

bool tailnet_ui_is_open(void)
{
    return atomic_load(&s_open);
}
