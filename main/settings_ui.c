#include "settings_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "bsp/esp-bsp.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "audio_pipeline.h"
#include "earcon.h"
#include "face_gesture.h"
#include "face_player.h"
#include "face_ux.h"
#include "ota_update.h"
#include "ota_view.h"
#include "settings_model.h"
#include "ambient_light_esp.h"
#include "ux_dimmer.h"
#include "ux_prefs.h"
#include "ux_status.h"
#include "voice_client.h"
#include "voice_prefs.h"
#include "wifi_link.h"
#include "wifi_mgr.h"
#include "wifi_scan_list.h"

#if defined(__has_include)
#if __has_include("tailnet.h")
#include "tailnet.h"
#define SETTINGS_HAVE_TAILNET 1
#endif
#if __has_include("tailnet_ui.h")
#include "tailnet_ui.h"
#endif
#endif
#ifndef SETTINGS_HAVE_TAILNET
#define SETTINGS_HAVE_TAILNET 0
#endif

/* Settings: a round-safe menu with six pages (Controls, Display,
 * Audio / Voice, Network, Status, System). Every touch target is at least
 * SETTINGS_MIN_TARGET_PX tall, rows stay inside the circle less the bezel
 * margin, and Back / Home / Next sit in a footer on every page. This is
 * the only place words are drawn. */

static const char *TAG = "settings";

typedef enum {
    SUB_NONE = 0,
    SUB_PASS,
    SUB_JOIN,
    SUB_RESET,
    SUB_UPDATE,
} sub_t;

static lv_obj_t *s_root;
static lv_obj_t *s_title;
static lv_obj_t *s_list;
static lv_obj_t *s_footer;
static lv_obj_t *s_kb;
static lv_obj_t *s_ta;
static lv_obj_t *s_value_lbl; /* live value next to a slider */
static char s_ssid[33];
static settings_page_t s_page;
static sub_t s_sub;
static bool s_open;
static bool s_ota_notice;
static lv_timer_t *s_ui_timer;
static wifi_scan_state_t s_shown_scan;
static wifi_join_state_t s_shown_join;
static int s_scan_tries;
static int64_t s_scan_fail_ms;
static bool s_show_ip;
static bool s_open_ap;
static lv_obj_t *s_link_title;
static lv_obj_t *s_link_detail;
static bool s_shown_connected;
static char s_shown_sta[WIFI_LINK_SSID_MAX + 1];
static char s_shown_link[128];
static char s_shown_tailnet[48];

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void show(settings_page_t page, sub_t sub);
static void join_cb(lv_event_t *e);

static void redraw(void)
{
    show(s_page, s_sub);
}

/* ---- widgets ---------------------------------------------------------- */

static void style_text(lv_obj_t *obj)
{
#if LV_FONT_MONTSERRAT_20
    lv_obj_set_style_text_font(obj, &lv_font_montserrat_20, 0);
#endif
    lv_obj_set_style_text_color(obj, lv_color_hex(0xEDEDED), 0);
}

static lv_obj_t *add_btn(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *user)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_width(btn, lv_pct(100));
    lv_obj_set_height(btn, SETTINGS_TARGET_PX);
    lv_obj_set_style_radius(btn, SETTINGS_TARGET_PX / 2, 0);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user);
    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, text);
    style_text(label);
    lv_obj_center(label);
    return btn;
}

static lv_obj_t *add_label(lv_obj_t *parent, const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_width(label, lv_pct(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    style_text(label);
    return label;
}

/* A row of SETTINGS_TARGET_PX: text on the left, a switch on the right. */
static void add_switch(lv_obj_t *parent, const char *text, bool on, lv_event_cb_t cb)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_size(row, lv_pct(100), SETTINGS_TARGET_PX);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *label = lv_label_create(row);
    lv_label_set_text(label, text);
    style_text(label);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_t *sw = lv_switch_create(row);
    lv_obj_set_size(sw, 112, SETTINGS_MIN_TARGET_PX);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -8, 0);
    if (on) {
        lv_obj_add_state(sw, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
}

/* A labelled slider; the knob and its track are SETTINGS_MIN_TARGET_PX
 * tall so a thumb can grab it. */
static lv_obj_t *add_slider(lv_obj_t *parent, const char *text, int min, int max, int value,
                            lv_event_cb_t on_change, lv_event_cb_t on_release)
{
    char line[48];
    snprintf(line, sizeof(line), "%s  %d%%", text, value);
    s_value_lbl = add_label(parent, line);
    lv_obj_t *slider = lv_slider_create(parent);
    lv_obj_set_width(slider, lv_pct(92));
    lv_obj_set_height(slider, 24);
    lv_obj_set_style_pad_ver(slider, (SETTINGS_MIN_TARGET_PX - 24) / 2, LV_PART_KNOB);
    lv_obj_set_style_margin_ver(slider, (SETTINGS_MIN_TARGET_PX - 24) / 2, 0);
    lv_obj_set_ext_click_area(slider, (SETTINGS_MIN_TARGET_PX - 24) / 2);
    lv_obj_align(slider, LV_ALIGN_CENTER, 0, 0);
    lv_slider_set_range(slider, min, max);
    lv_slider_set_value(slider, value, LV_ANIM_OFF);
    lv_obj_add_event_cb(slider, on_change, LV_EVENT_VALUE_CHANGED, (void *)text);
    if (on_release != NULL) {
        lv_obj_add_event_cb(slider, on_release, LV_EVENT_RELEASED, (void *)text);
    }
    return slider;
}

static void slider_caption(lv_event_t *e, int value)
{
    const char *text = (const char *)lv_event_get_user_data(e);
    if (s_value_lbl != NULL && text != NULL) {
        lv_label_set_text_fmt(s_value_lbl, "%s  %d%%", text, value);
    }
}

/* ---- navigation ------------------------------------------------------- */

static void close_cb(lv_event_t *e)
{
    (void)e;
    settings_ui_close();
}

static void page_cb(lv_event_t *e)
{
    show((settings_page_t)(uintptr_t)lv_event_get_user_data(e), SUB_NONE);
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    if (s_sub != SUB_NONE) {
        show(s_page, SUB_NONE);
    } else if (s_page == SETTINGS_HOME) {
        settings_ui_close();
    } else {
        show(settings_page_prev(s_page), SUB_NONE);
    }
}

static void next_cb(lv_event_t *e)
{
    (void)e;
    show(settings_page_next(s_page == SETTINGS_HOME ? SETTINGS_SYSTEM : s_page), SUB_NONE);
}

static void home_cb(lv_event_t *e)
{
    (void)e;
    show(SETTINGS_HOME, SUB_NONE);
}

static lv_obj_t *footer_btn(const char *text, lv_event_cb_t cb, int width)
{
    lv_obj_t *btn = lv_button_create(s_footer);
    lv_obj_set_size(btn, width, SETTINGS_TARGET_PX);
    lv_obj_set_style_radius(btn, SETTINGS_TARGET_PX / 2, 0);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *label = lv_label_create(btn);
    lv_label_set_text(label, text);
    style_text(label);
    lv_obj_center(label);
    return btn;
}

static void build_footer(void)
{
    lv_obj_clean(s_footer);
    int w = (lv_obj_get_width(s_footer) - 2 * SETTINGS_ROW_GAP) / 3;
    if (s_page == SETTINGS_HOME && s_sub == SUB_NONE) {
        footer_btn(LV_SYMBOL_CLOSE " Close", close_cb, lv_obj_get_width(s_footer));
        return;
    }
    footer_btn(LV_SYMBOL_LEFT " Back", back_cb, w);
    footer_btn(LV_SYMBOL_HOME, home_cb, w);
    if (s_sub == SUB_PASS) {
        footer_btn("Join", join_cb, w);
        return;
    }
    lv_obj_t *next = footer_btn("Next " LV_SYMBOL_RIGHT, next_cb, w);
    if (s_sub != SUB_NONE) {
        lv_obj_add_state(next, LV_STATE_DISABLED);
    }
}

/* ---- Controls --------------------------------------------------------- */

static void volume_change_cb(lv_event_t *e)
{
    int v = lv_slider_get_value(lv_event_get_target_obj(e));
    face_ux_volume(v, false);
    slider_caption(e, v);
}

static void volume_release_cb(lv_event_t *e)
{
    face_ux_volume_done(lv_slider_get_value(lv_event_get_target_obj(e)));
    earcon_post(EARCON_TICK);
}

static void dnd_cb(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    face_ux_set_dnd(on, "settings");
}

static void color_cb(lv_event_t *e)
{
    face_player_set_color((const char *)lv_event_get_user_data(e));
}

static void shape_cb(lv_event_t *e)
{
    face_player_set_shape((const char *)lv_event_get_user_data(e));
}

static void theme_cb(lv_event_t *e)
{
    face_player_set_theme((intptr_t)lv_event_get_user_data(e) != 0);
}

static void show_controls(void)
{
    add_slider(s_list, "Volume", 0, 100, face_ux_volume_now(), volume_change_cb, volume_release_cb);
    add_switch(s_list, "Mute / Do Not Disturb", face_ux_dnd(), dnd_cb);
    add_label(s_list, "Face colour");
    for (int i = 0; i < FACE_COLOR_COUNT; i++) {
        const char *name = face_color_name(i);
        if (name == NULL) {
            continue;
        }
        lv_obj_t *btn = add_btn(s_list, name, color_cb, (void *)name);
        lv_obj_set_style_bg_color(btn, lv_color_hex(face_color_rgb(i)), 0);
    }
    add_label(s_list, "Face shape");
    for (int i = 0; i < face_shape_canon_count(); i++) {
        const char *name = face_shape_name(i);
        if (name != NULL && face_player_has_shape(i)) {
            add_btn(s_list, name, shape_cb, (void *)name);
        }
    }
    add_btn(s_list, FACE_SHAPE_FULLSCREEN_NAME, shape_cb, (void *)FACE_SHAPE_FULLSCREEN_NAME);
    add_btn(s_list, "Theme dark", theme_cb, (void *)(intptr_t)0);
    add_btn(s_list, "Theme cream", theme_cb, (void *)(intptr_t)1);
}

/* ---- Display ---------------------------------------------------------- */

static void bright_change_cb(lv_event_t *e)
{
    int v = settings_brightness_snap(lv_slider_get_value(lv_event_get_target_obj(e)));
    face_ux_set_brightness(v, false);
    slider_caption(e, v);
}

static void bright_release_cb(lv_event_t *e)
{
    int v = settings_brightness_snap(lv_slider_get_value(lv_event_get_target_obj(e)));
    lv_slider_set_value(lv_event_get_target_obj(e), v, LV_ANIM_OFF);
    face_ux_set_brightness(v, true);
}

static void autobright_cb(lv_event_t *e)
{
    ux_prefs_set_auto_bright(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}

static void autodim_cb(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    face_ux_set_auto_dim(on, ux_prefs()->quiet_start_h, ux_prefs()->quiet_end_h);
}

static void quiet_cb(lv_event_t *e)
{
    /* user data: bit 8 picks the end hour, low byte is +1 or -1 (255). */
    int code = (int)(intptr_t)lv_event_get_user_data(e);
    int delta = (code & 0xFF) == 1 ? 1 : -1;
    int start = ux_prefs()->quiet_start_h;
    int end = ux_prefs()->quiet_end_h;
    if (code & 0x100) {
        end = settings_hour_step(end, delta);
    } else {
        start = settings_hour_step(start, delta);
    }
    face_ux_set_auto_dim(ux_prefs()->auto_dim, start, end);
    redraw();
}

static void clock_cb(lv_event_t *e)
{
    ux_prefs_set_clock_mode(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}

static void motion_cb(lv_event_t *e)
{
    ux_prefs_set_reduced_motion(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}

static void add_hour_row(const char *text, int hour, int end_bit)
{
    lv_obj_t *row = lv_obj_create(s_list);
    lv_obj_set_size(row, lv_pct(100), SETTINGS_TARGET_PX);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *label = lv_label_create(row);
    lv_label_set_text_fmt(label, "%s  %02d:00", text, hour);
    style_text(label);
    lv_obj_align(label, LV_ALIGN_LEFT_MID, 8, 0);
    const int size = SETTINGS_MIN_TARGET_PX;
    lv_obj_t *minus = lv_button_create(row);
    lv_obj_set_size(minus, size, size);
    lv_obj_align(minus, LV_ALIGN_RIGHT_MID, -(size + 16), 0);
    lv_obj_add_event_cb(minus, quiet_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(end_bit | 0xFF));
    lv_obj_t *ml = lv_label_create(minus);
    lv_label_set_text(ml, LV_SYMBOL_MINUS);
    lv_obj_center(ml);
    lv_obj_t *plus = lv_button_create(row);
    lv_obj_set_size(plus, size, size);
    lv_obj_align(plus, LV_ALIGN_RIGHT_MID, -8, 0);
    lv_obj_add_event_cb(plus, quiet_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(end_bit | 1));
    lv_obj_t *pl = lv_label_create(plus);
    lv_label_set_text(pl, LV_SYMBOL_PLUS);
    lv_obj_center(pl);
}

static void show_display(void)
{
    const ux_prefs_t *p = ux_prefs();
    ambient_light_t light;
    ambient_light_get(&light);
    add_slider(s_list, "Brightness", UX_DIM_MIN_PCT, 100, p->brightness, bright_change_cb, bright_release_cb);
    if (light.state == AMBIENT_LIGHT_OK || light.state == AMBIENT_LIGHT_ERROR) {
        add_switch(s_list, "Match room light", p->auto_bright, autobright_cb);
    }
    add_switch(s_list, "Auto-Dim at night", p->auto_dim, autodim_cb);
    add_hour_row("Quiet from", p->quiet_start_h, 0);
    add_hour_row("Quiet until", p->quiet_end_h, 0x100);
    add_switch(s_list, "Rim clock when idle", p->clock_mode, clock_cb);
    add_switch(s_list, "Reduced motion", p->reduced_motion, motion_cb);
}

/* ---- Audio / Voice ---------------------------------------------------- */

static void voice_cb(lv_event_t *e)
{
    (void)e;
    voice_client_next_voice();
    redraw();
}

static void earcon_change_cb(lv_event_t *e)
{
    slider_caption(e, lv_slider_get_value(lv_event_get_target_obj(e)));
}

static void earcon_release_cb(lv_event_t *e)
{
    ux_prefs_set_earcon_level(lv_slider_get_value(lv_event_get_target_obj(e)));
    earcon_post(EARCON_CONFIRM);
}

static void earcon_test_cb(lv_event_t *e)
{
    (void)e;
    earcon_post(EARCON_RISE);
}

static void show_audio(void)
{
    char vdisp[VOICE_PREFS_NAME_MAX];
    char vbtn[48];
    voice_prefs_display(voice_client_get_voice(), vdisp, sizeof(vdisp));
    snprintf(vbtn, sizeof(vbtn), "Voice: %s " LV_SYMBOL_RIGHT, vdisp);
    add_btn(s_list, vbtn, voice_cb, NULL);
    add_slider(s_list, "Earcon volume", 0, 100, ux_prefs()->earcon_level, earcon_change_cb, earcon_release_cb);
    add_btn(s_list, LV_SYMBOL_AUDIO " Test earcon", earcon_test_cb, NULL);
}

/* ---- Network ---------------------------------------------------------- */

static void scan_now(void)
{
    esp_err_t err = wifi_mgr_scan_start();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "scan: %s", esp_err_to_name(err));
    }
}

static void scan_cb(lv_event_t *e)
{
    (void)e;
    s_scan_tries = 1;
    s_scan_fail_ms = 0;
    scan_now();
    redraw();
}

#if SETTINGS_HAVE_TAILNET
static void tailnet_retry_cb(lv_event_t *e)
{
    (void)e;
    tailnet_retry_now();
    redraw();
}

static void fill_tailnet_line(char *out, size_t cap)
{
    tailnet_snapshot_t ts;
    const char *status = tailnet_link_status();
    tailnet_snapshot(&ts);
    if (strcmp(status, "connected") == 0) {
        tailnet_status_line(ts.phase, ts.ip, out, cap);
    } else if (strcmp(status, "gave_up") == 0) {
        snprintf(out, cap, "Tailscale: not connected");
    } else {
        snprintf(out, cap, "Tailscale: connecting");
    }
}
#endif

static void forget_cb(lv_event_t *e)
{
    (void)e;
    nvs_handle_t handle;
    if (nvs_open("groky_wifi", NVS_READWRITE, &handle) == ESP_OK) {
        nvs_erase_key(handle, "ssid");
        nvs_erase_key(handle, "pass");
        nvs_commit(handle);
        nvs_close(handle);
    }
    ESP_LOGI(TAG, "saved Wi-Fi forgotten; SoftAP provisioning is used at next boot");
    redraw();
}

static void begin_join(const char *password)
{
    wifi_mgr_join(s_ssid, password != NULL ? password : "");
    s_shown_join = WIFI_JOIN_PENDING;
    show(SETTINGS_NETWORK, SUB_JOIN);
}

static void ap_cb(lv_event_t *e)
{
    int index = (int)(intptr_t)lv_event_get_user_data(e);
    int authmode = 0;
    if (!wifi_mgr_scan_ap(index, s_ssid, sizeof(s_ssid), NULL, &authmode)) {
        return;
    }
    s_open_ap = wifi_scan_is_open(authmode);
    if (s_open_ap) {
        begin_join("");
        return;
    }
    show(SETTINGS_NETWORK, SUB_PASS);
}

static void join_cb(lv_event_t *e)
{
    (void)e;
    const char *pass = s_ta != NULL ? lv_textarea_get_text(s_ta) : "";
    begin_join(pass);
}

static void pass_ready_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) {
        join_cb(e);
    } else if (code == LV_EVENT_CANCEL) {
        show(SETTINGS_NETWORK, SUB_NONE);
    }
}

static void read_link(bool *connected, char *ssid, size_t ssid_len, int *rssi, char *ip, size_t ip_len)
{
    *connected = wifi_mgr_connected();
    ssid[0] = '\0';
    ip[0] = '\0';
    *rssi = 0;
    if (*connected) {
        wifi_mgr_sta_ssid(ssid, ssid_len);
        *rssi = wifi_mgr_rssi();
        wifi_mgr_sta_ip(ip, ip_len);
    }
}

static void fill_link_text(char *title, size_t title_len, char *detail, size_t detail_len, bool *connected,
                           char *ssid, size_t ssid_len)
{
    int rssi = 0;
    char ip[WIFI_LINK_IP_MAX + 1];
    read_link(connected, ssid, ssid_len, &rssi, ip, sizeof(ip));
    wifi_link_format_title(*connected, ssid, title, title_len);
    wifi_link_format_detail(*connected, rssi, ip, detail, detail_len);
}

static void remember_link(bool connected, const char *ssid, const char *title, const char *detail)
{
    s_shown_connected = connected;
    strncpy(s_shown_sta, ssid != NULL ? ssid : "", sizeof(s_shown_sta) - 1);
    s_shown_sta[sizeof(s_shown_sta) - 1] = '\0';
    snprintf(s_shown_link, sizeof(s_shown_link), "%s\n%s", title != NULL ? title : "",
             detail != NULL ? detail : "");
}

static void paint_link(void)
{
    char title[WIFI_LINK_TITLE_MAX];
    char detail[WIFI_LINK_DETAIL_MAX];
    char ssid[WIFI_LINK_SSID_MAX + 1];
    bool connected = false;
    fill_link_text(title, sizeof(title), detail, sizeof(detail), &connected, ssid, sizeof(ssid));
    if (s_link_title != NULL) {
        lv_label_set_text(s_link_title, title);
    }
    if (s_link_detail != NULL) {
        lv_label_set_text(s_link_detail, detail);
        if (detail[0] == '\0') {
            lv_obj_add_flag(s_link_detail, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(s_link_detail, LV_OBJ_FLAG_HIDDEN);
        }
    }
    remember_link(connected, ssid, title, detail);
}

static void fit_row_label(lv_obj_t *row)
{
    lv_obj_t *label = lv_obj_get_child(row, 0);
    if (label == NULL) {
        return;
    }
    lv_obj_set_width(label, lv_pct(92));
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
}

static void add_current_row(const char *text)
{
    lv_obj_t *row = lv_obj_create(s_list);
    lv_obj_t *label;
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, SETTINGS_TARGET_PX);
    lv_obj_set_style_radius(row, SETTINGS_TARGET_PX / 2, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x2A2A2A), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
    label = lv_label_create(row);
    lv_label_set_text(label, text);
    style_text(label);
    lv_obj_center(label);
    fit_row_label(row);
}

static void show_network(void)
{
    char title[WIFI_LINK_TITLE_MAX];
    char detail[WIFI_LINK_DETAIL_MAX];
    char sta[WIFI_LINK_SSID_MAX + 1];
    bool connected = false;
    fill_link_text(title, sizeof(title), detail, sizeof(detail), &connected, sta, sizeof(sta));
    s_link_title = add_label(s_list, title);
    lv_obj_set_style_text_align(s_link_title, LV_TEXT_ALIGN_CENTER, 0);
    s_link_detail = add_label(s_list, detail);
    lv_obj_set_style_text_align(s_link_detail, LV_TEXT_ALIGN_CENTER, 0);
    if (detail[0] == '\0') {
        lv_obj_add_flag(s_link_detail, LV_OBJ_FLAG_HIDDEN);
    }
    remember_link(connected, sta, title, detail);
#if SETTINGS_HAVE_TAILNET
    {
        char tn[48];
        fill_tailnet_line(tn, sizeof(tn));
        snprintf(s_shown_tailnet, sizeof(s_shown_tailnet), "%s", tn);
        add_label(s_list, tn);
        if (strcmp(tailnet_link_status(), "connected") != 0) {
            add_btn(s_list, "Retry Tailscale", tailnet_retry_cb, NULL);
        }
    }
#endif
    add_btn(s_list, LV_SYMBOL_REFRESH " Scan", scan_cb, NULL);
    wifi_scan_state_t state = wifi_mgr_scan_state();
    s_shown_scan = state;
    if (state == WIFI_SCAN_RUNNING) {
        add_label(s_list, "Scanning...");
    } else if (state == WIFI_SCAN_FAILED) {
        add_label(s_list, s_scan_tries < SETTINGS_SCAN_RETRIES ? "Scan busy, trying again..."
                                                               : "Scan failed. Tap Scan to try again.");
    } else if (state == WIFI_SCAN_DONE) {
        int count = wifi_mgr_scan_count();
        if (count == 0) {
            add_label(s_list, "No networks found.");
        }
        for (int i = 0; i < count; i++) {
            char ssid[33];
            int rssi = 0;
            int authmode = 0;
            char caption[WIFI_LINK_SCAN_MAX];
            char line[80];
            bool current;
            bool open;
            if (!wifi_mgr_scan_ap(i, ssid, sizeof(ssid), &rssi, &authmode)) {
                break;
            }
            open = wifi_scan_is_open(authmode);
            current = wifi_link_is_current(connected, sta, ssid);
            wifi_link_format_scan(ssid, rssi, open, false, caption, sizeof(caption));
            if (current) {
                snprintf(line, sizeof(line), LV_SYMBOL_OK "  " LV_SYMBOL_WIFI " %s", caption);
                add_current_row(line);
            } else {
                lv_obj_t *btn;
                snprintf(line, sizeof(line), LV_SYMBOL_WIFI " %s", caption);
                btn = add_btn(s_list, line, ap_cb, (void *)(intptr_t)i);
                fit_row_label(btn);
            }
        }
    } else {
        add_label(s_list, "Tap Scan to list networks.");
    }
    add_btn(s_list, "Forget saved network", forget_cb, NULL);
    add_label(s_list, "Or join from a phone at http://192.168.4.1 while setup is open.");
}

static void show_pass(void)
{
    int field_y = 0;
    int field_h = 0;
    int field_w = 0;
    int kb_y = 0;
    int kb_h = 0;
    int kb_w = 0;
    char title[48];
    settings_pass_layout(&field_y, &field_h, &field_w, &kb_y, &kb_h, &kb_w);
    snprintf(title, sizeof(title), "Join %s", s_ssid);
    lv_label_set_text(s_title, title);
    lv_obj_set_size(s_list, field_w, field_h);
    lv_obj_align(s_list, LV_ALIGN_TOP_MID, 0, field_y);
    s_ta = lv_textarea_create(s_list);
    lv_obj_set_width(s_ta, lv_pct(100));
    lv_obj_set_height(s_ta, field_h);
    lv_textarea_set_password_mode(s_ta, true);
    lv_textarea_set_one_line(s_ta, true);
    lv_textarea_set_max_length(s_ta, 64);
    lv_textarea_set_placeholder_text(s_ta, "password");
    style_text(s_ta);
    lv_obj_add_event_cb(s_ta, pass_ready_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_ta, pass_ready_cb, LV_EVENT_CANCEL, NULL);
    s_kb = lv_keyboard_create(s_root);
    lv_keyboard_set_textarea(s_kb, s_ta);
    lv_obj_set_size(s_kb, kb_w, kb_h);
    lv_obj_align(s_kb, LV_ALIGN_TOP_MID, 0, kb_y);
    lv_obj_add_event_cb(s_kb, pass_ready_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_kb, pass_ready_cb, LV_EVENT_CANCEL, NULL);
}

static void retry_join_cb(lv_event_t *e)
{
    (void)e;
    if (s_open_ap) {
        begin_join("");
        return;
    }
    show(SETTINGS_NETWORK, SUB_PASS);
}

static void show_join(void)
{
    wifi_join_state_t state = wifi_mgr_join_state();
    s_shown_join = state;
    char line[80];
    if (state == WIFI_JOIN_OK) {
        char title[WIFI_LINK_TITLE_MAX];
        char detail[WIFI_LINK_DETAIL_MAX];
        char ssid[WIFI_LINK_SSID_MAX + 1];
        bool connected = false;
        fill_link_text(title, sizeof(title), detail, sizeof(detail), &connected, ssid, sizeof(ssid));
        if (!connected) {
            wifi_link_format_title(true, s_ssid, title, sizeof(title));
        }
        add_label(s_list, title);
        if (detail[0] != '\0') {
            add_label(s_list, detail);
        }
        remember_link(connected, ssid, title, detail);
    } else if (state == WIFI_JOIN_FAIL_AUTH) {
        snprintf(line, sizeof(line), "Wrong password for %s", s_ssid);
        add_label(s_list, line);
        add_btn(s_list, "Try again", retry_join_cb, NULL);
    } else if (state == WIFI_JOIN_FAIL) {
        snprintf(line, sizeof(line), "Could not join %s", s_ssid);
        add_label(s_list, line);
        add_btn(s_list, "Try again", retry_join_cb, NULL);
    } else {
        snprintf(line, sizeof(line), "Connecting to %s", s_ssid);
        add_label(s_list, line);
    }
}

/* ---- Status ----------------------------------------------------------- */


static void ip_cb(lv_event_t *e)
{
    (void)e;
    s_show_ip = !s_show_ip;
    redraw();
}

static void show_status(void)
{
    char line[160];
    char a[24];
    char b[24];
    if (wifi_mgr_connected()) {
        snprintf(line, sizeof(line), LV_SYMBOL_WIFI " Connected, RSSI %d dBm", wifi_mgr_rssi());
    } else {
        snprintf(line, sizeof(line), LV_SYMBOL_WIFI " Not connected");
    }
    add_label(s_list, line);
    if (s_show_ip) {
        esp_netif_ip_info_t ip;
        memset(&ip, 0, sizeof(ip));
        esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (netif != NULL) {
            esp_netif_get_ip_info(netif, &ip);
        }
        snprintf(line, sizeof(line), "IP " IPSTR, IP2STR(&ip.ip));
        add_btn(s_list, line, ip_cb, NULL);
    } else {
        add_btn(s_list, "Show IP address", ip_cb, NULL);
    }
    {
        /* The clock is SNTP in the saved time zone (TZ, docs/TIMEZONE.md);
         * UTC when none is saved. */
        time_t now = time(NULL);
        struct tm local;
        char when[40];
        if (now > 1700000000 && localtime_r(&now, &local) != NULL &&
            strftime(when, sizeof(when), "%H:%M %Z", &local) > 0) {
            snprintf(line, sizeof(line), "Clock: %s", when);
        } else {
            snprintf(line, sizeof(line), "Clock: not set yet");
        }
        add_label(s_list, line);
    }
#if SETTINGS_HAVE_TAILNET
    {
        /* Tailnet: one line, no login link here (that is the QR). */
        tailnet_snapshot_t ts;
        tailnet_snapshot(&ts);
        tailnet_status_line(ts.phase, ts.ip, line, sizeof(line));
        add_label(s_list, line);
    }
#endif
    int64_t turn_at = 0;
    ux_turn_t turn = ux_status_last_turn(&turn_at);
    if (turn == UX_TURN_NONE) {
        snprintf(line, sizeof(line), "Last xAI session: none yet");
    } else {
        settings_format_uptime((now_ms() - turn_at) / 1000, a, sizeof(a));
        snprintf(line, sizeof(line), "Last xAI session: %s, %s ago", ux_status_turn_name(turn), a);
    }
    add_label(s_list, line);
    const esp_app_desc_t *app = esp_app_get_description();
    snprintf(line, sizeof(line), "Firmware %s %s", app->project_name, app->version);
    add_label(s_list, line);
    settings_format_uptime(esp_timer_get_time() / 1000000, a, sizeof(a));
    snprintf(line, sizeof(line), "Up %s", a);
    add_label(s_list, line);
    settings_format_bytes((uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), a, sizeof(a));
    settings_format_bytes((uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA), b, sizeof(b));
    snprintf(line, sizeof(line), "Free PSRAM %s, DMA %s", a, b);
    add_label(s_list, line);
}

/* ---- System ----------------------------------------------------------- */

static void ota_apply_task(void *arg)
{
    (void)arg;
    if (ota_update_apply() == ESP_OK) {
        ota_update_restart_after_reply();
    }
    vTaskDelete(NULL);
}

static void ota_install_cb(lv_event_t *e)
{
    (void)e;
    if (!ota_view_install_ready(ota_update_staged(), ota_update_busy())) {
        s_ota_notice = true;
        show(SETTINGS_SYSTEM, SUB_UPDATE);
        return;
    }
    settings_ui_close();
    if (xTaskCreatePinnedToCore(ota_apply_task, "ota", 8192, NULL, 3, NULL, 1) != pdPASS) {
        ESP_LOGE(TAG, "OTA apply task failed");
    }
}

static void ota_later_cb(lv_event_t *e)
{
    (void)e;
    s_ota_notice = false;
    settings_ui_close();
}

static void ota_ready_cb(lv_event_t *e)
{
    (void)e;
    show(SETTINGS_SYSTEM, SUB_UPDATE);
}

static void ota_cb(lv_event_t *e)
{
    (void)e;
    if (ota_update_staged()) {
        show(SETTINGS_SYSTEM, SUB_UPDATE);
    }
}

static void reboot_cb(lv_event_t *e)
{
    (void)e;
    audio_pipeline_prepare_restart();
    esp_restart();
}

static void reset_cb(lv_event_t *e)
{
    (void)e;
    ESP_LOGW(TAG, "factory reset");
    unlink("/storage/notes.txt");
    unlink("/storage/notes.tmp");
    unlink("/storage/ota.stage");
    nvs_flash_erase();
    audio_pipeline_prepare_restart();
    esp_restart();
}

static void reset_ask_cb(lv_event_t *e)
{
    (void)e;
    show(SETTINGS_SYSTEM, SUB_RESET);
}

static void show_update(void)
{
    if (!ota_view_prompt_needed(ota_update_staged(), ota_update_busy())) {
        add_label(s_list, "No update staged");
        add_btn(s_list, "Close", ota_later_cb, NULL);
        return;
    }
    s_ota_notice = false;
    add_label(s_list, "Update ready");
    add_btn(s_list, "Install", ota_install_cb, NULL);
    add_btn(s_list, "Later", ota_later_cb, NULL);
}

static void show_system(void)
{
    if (ota_update_busy()) {
        add_btn(s_list, "Update running...", ota_cb, NULL);
    } else if (ota_update_staged()) {
        add_btn(s_list, "Update ready", ota_ready_cb, NULL);
    }
    add_btn(s_list, LV_SYMBOL_REFRESH " Reboot", reboot_cb, NULL);
    add_btn(s_list, LV_SYMBOL_WARNING " Factory reset", reset_ask_cb, NULL);
    const esp_app_desc_t *app = esp_app_get_description();
    char line[320];
    snprintf(line, sizeof(line), "About: %s %s, IDF %s", app->project_name, app->version, app->idf_ver);
    add_label(s_list, line);
}

static void show_reset(void)
{
    add_label(s_list, "Erase saved Wi-Fi, keys, settings and theme, then restart?");
    add_btn(s_list, "Erase and restart", reset_cb, NULL);
}

/* ---- Home ------------------------------------------------------------- */

static void show_home(void)
{
    static const char *const icons[SETTINGS_PAGE_COUNT] = {
        "", LV_SYMBOL_SETTINGS, LV_SYMBOL_IMAGE, LV_SYMBOL_AUDIO,
        LV_SYMBOL_WIFI, LV_SYMBOL_LIST, LV_SYMBOL_POWER,
    };
    for (int p = SETTINGS_CONTROLS; p < SETTINGS_PAGE_COUNT; p++) {
        char line[48];
        snprintf(line, sizeof(line), "%s  %s", icons[p], settings_page_title((settings_page_t)p));
        add_btn(s_list, line, page_cb, (void *)(uintptr_t)p);
    }
}

/* ---- frame ------------------------------------------------------------ */

static void show(settings_page_t page, sub_t sub)
{
    if (s_list == NULL) {
        return;
    }
    if (s_kb != NULL) {
        lv_obj_delete(s_kb);
        s_kb = NULL;
    }
    s_ta = NULL;
    s_value_lbl = NULL;
    s_link_title = NULL;
    s_link_detail = NULL;
    if (s_page == SETTINGS_NETWORK && (page != SETTINGS_NETWORK || sub != SUB_NONE)) {
        wifi_mgr_scan_release();
    }
    s_page = page;
    s_sub = sub;
    lv_obj_clean(s_list);
    {
        int y = 0;
        int h = 0;
        int w = 0;
        settings_content_box(&y, &h, &w);
        lv_obj_set_size(s_list, w, h);
        lv_obj_align(s_list, LV_ALIGN_TOP_MID, 0, y);
    }
    lv_label_set_text(s_title, settings_page_title(page));
    if (sub == SUB_PASS) {
        show_pass();
    } else if (sub == SUB_JOIN) {
        show_join();
    } else if (sub == SUB_RESET) {
        show_reset();
    } else if (sub == SUB_UPDATE) {
        show_update();
    } else if (page == SETTINGS_CONTROLS) {
        show_controls();
    } else if (page == SETTINGS_DISPLAY) {
        show_display();
    } else if (page == SETTINGS_AUDIO) {
        show_audio();
    } else if (page == SETTINGS_NETWORK) {
        if (wifi_mgr_scan_state() == WIFI_SCAN_IDLE) {
            s_scan_tries = 1;
            scan_now();
        }
        show_network();
    } else if (page == SETTINGS_STATUS) {
        show_status();
    } else if (page == SETTINGS_SYSTEM) {
        show_system();
    } else {
        show_home();
    }
    build_footer();
}

static void ui_tick(lv_timer_t *timer)
{
    (void)timer;
    if (!s_open) {
        return;
    }
    if (s_sub == SUB_UPDATE && !s_ota_notice &&
        !ota_view_prompt_needed(ota_update_staged(), ota_update_busy())) {
        settings_ui_close();
        return;
    }
    if (s_page == SETTINGS_NETWORK && s_sub == SUB_NONE) {
        wifi_scan_state_t state = wifi_mgr_scan_state();
        if (state == WIFI_SCAN_FAILED) {
            if (s_scan_fail_ms == 0) {
                s_scan_fail_ms = now_ms();
            }
            if (settings_scan_retry(true, s_scan_tries, now_ms() - s_scan_fail_ms)) {
                /* APSTA while the station is connecting reports busy. */
                s_scan_tries++;
                s_scan_fail_ms = 0;
                scan_now();
                state = wifi_mgr_scan_state();
            } else if (s_scan_tries >= SETTINGS_SCAN_RETRIES) {
                wifi_mgr_scan_release();
            }
        }
        if (state != s_shown_scan) {
            redraw();
        } else {
            char title[WIFI_LINK_TITLE_MAX];
            char detail[WIFI_LINK_DETAIL_MAX];
            char ssid[WIFI_LINK_SSID_MAX + 1];
            char shown[128];
            bool connected = false;
            fill_link_text(title, sizeof(title), detail, sizeof(detail), &connected, ssid, sizeof(ssid));
            snprintf(shown, sizeof(shown), "%s\n%s", title, detail);
            if (connected != s_shown_connected || strcmp(ssid, s_shown_sta) != 0) {
                redraw();
            } else if (strcmp(shown, s_shown_link) != 0) {
                paint_link();
            }
#if SETTINGS_HAVE_TAILNET
            {
                char tn[48];
                fill_tailnet_line(tn, sizeof(tn));
                if (strcmp(tn, s_shown_tailnet) != 0) {
                    redraw();
                }
            }
#endif
        }
    } else if (s_sub == SUB_JOIN) {
        wifi_join_state_t join = wifi_mgr_join_state();
        if (join != s_shown_join) {
            redraw();
        } else if (join == WIFI_JOIN_OK) {
            char title[WIFI_LINK_TITLE_MAX];
            char detail[WIFI_LINK_DETAIL_MAX];
            char ssid[WIFI_LINK_SSID_MAX + 1];
            char shown[128];
            bool connected = false;
            fill_link_text(title, sizeof(title), detail, sizeof(detail), &connected, ssid, sizeof(ssid));
            snprintf(shown, sizeof(shown), "%s\n%s", title, detail);
            if (strcmp(shown, s_shown_link) != 0) {
                remember_link(connected, ssid, title, detail);
                redraw();
            }
        }
    }
}

void settings_ui_open(void)
{
    if (s_root == NULL) {
        int y = 0;
        int h = 0;
        int w = 0;
        settings_content_box(&y, &h, &w);
        int top = y - SETTINGS_TARGET_PX - SETTINGS_ROW_GAP;
        int foot = y + h + SETTINGS_ROW_GAP;
        s_root = lv_obj_create(lv_screen_active());
        lv_obj_set_size(s_root, SETTINGS_PANEL_PX, SETTINGS_PANEL_PX);
        lv_obj_center(s_root);
        lv_obj_set_style_radius(s_root, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s_root, lv_color_hex(0x101010), 0);
        lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_root, 0, 0);
        lv_obj_set_style_pad_all(s_root, 0, 0);
        lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);

        s_title = lv_label_create(s_root);
        style_text(s_title);
        lv_obj_set_width(s_title, settings_safe_width(top + SETTINGS_TARGET_PX / 2, SETTINGS_TARGET_PX));
        lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, top + SETTINGS_TARGET_PX / 2 - 12);

        s_list = lv_obj_create(s_root);
        lv_obj_set_size(s_list, w, h);
        lv_obj_align(s_list, LV_ALIGN_TOP_MID, 0, y);
        lv_obj_set_style_bg_opa(s_list, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(s_list, 0, 0);
        lv_obj_set_style_pad_all(s_list, 0, 0);
        lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(s_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(s_list, SETTINGS_ROW_GAP, 0);
        lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_AUTO);
        lv_obj_set_scroll_dir(s_list, LV_DIR_VER);

        s_footer = lv_obj_create(s_root);
        lv_obj_set_size(s_footer, settings_safe_width(foot + SETTINGS_TARGET_PX / 2, SETTINGS_TARGET_PX) - 16,
                        SETTINGS_TARGET_PX);
        lv_obj_align(s_footer, LV_ALIGN_TOP_MID, 0, foot);
        lv_obj_set_style_bg_opa(s_footer, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(s_footer, 0, 0);
        lv_obj_set_style_pad_all(s_footer, 0, 0);
        lv_obj_set_style_pad_column(s_footer, SETTINGS_ROW_GAP, 0);
        lv_obj_set_flex_flow(s_footer, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(s_footer, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(s_footer, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_update_layout(s_root);
    }
    if (s_ui_timer == NULL) {
        s_ui_timer = lv_timer_create(ui_tick, 400, NULL);
    }
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
    s_open = true;
    s_show_ip = false;
    face_ux_touch();
    show(SETTINGS_HOME, SUB_NONE);
}

void settings_ui_close(void)
{
    wifi_mgr_scan_release();
    if (s_kb != NULL) {
        lv_obj_delete(s_kb);
        s_kb = NULL;
    }
    if (s_root != NULL) {
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    }
    s_open = false;
}

void settings_ui_prompt_ota(void)
{
    if (bsp_display_lock(2000) != ESP_OK) {
        ESP_LOGW(TAG, "no display lock: OTA prompt skipped");
        return;
    }
    if (!s_open) {
        settings_ui_open();
    }
    show(SETTINGS_SYSTEM, SUB_UPDATE);
    bsp_display_unlock();
}

void settings_ui_dismiss_ota(void)
{
    if (bsp_display_lock(2000) != ESP_OK) {
        ESP_LOGW(TAG, "no display lock: OTA prompt dismiss skipped");
        return;
    }
    s_ota_notice = false;
    if (s_open && s_sub == SUB_UPDATE) {
        settings_ui_close();
    }
    bsp_display_unlock();
}

bool settings_ui_is_open(void)
{
#if SETTINGS_HAVE_TAILNET
    /* The Tailscale login QR is modal too: the face pauses its gestures
     * and keeps the backlight up while it is on the glass. */
    if (tailnet_ui_is_open()) {
        return true;
    }
#endif
    return s_open;
}
