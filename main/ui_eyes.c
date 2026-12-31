#include "ui_eyes.h"

#include <stdatomic.h>
#include <string.h>

#include "bsp/esp-bsp.h"
#include "esp_cache.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "groky.h"
#include "event_bus.h"
#include "face.h"
#include "face_player.h"
#include "dpi_scanout.h"
#include "face_render.h"
#include "face_ux.h"
#include "face_vec_view.h"
#include "state_machine.h"
#include "ota_update.h"
#include "ux_pace.h"
#include "wifi_mgr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "display/lv_display_private.h"

static const char *TAG = "ui";

static atomic_bool s_display_done;
static atomic_int s_full_frames;
static atomic_bool s_boot_frame;
/* State changes come from the state task. They are applied on the LVGL
 * task (anim_timer), never on the caller's task: the player's sequence
 * state is not locked, and the state task must not wait on a frame.
 * Zero-initialised: the state task may post before ui_eyes_start(). */
static ux_mailbox_t s_state_box;
static atomic_bool s_pop_pending;
/* GT911 touch_cnt from the last read; the LVGL indev carries one point. */
static atomic_int s_touch_points;
static int64_t s_refr_us;

static void refr_cb(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_REFR_START) {
        lv_display_t *disp = (lv_display_t *)lv_event_get_target(event);
        int inv = disp != NULL ? (int)disp->inv_p : 0;
        face_render_note_inv(inv, state_machine_state() == GROKY_STATE_IDLE, esp_timer_get_time() / 1000);
        s_refr_us = esp_timer_get_time();
    } else if (code == LV_EVENT_REFR_READY && s_refr_us > 0) {
        int ms = (int)((esp_timer_get_time() - s_refr_us) / 1000);
        face_render_note(ms, esp_timer_get_time() / 1000);
        s_refr_us = 0;
        if (atomic_exchange(&s_boot_frame, false)) {
            dpi_backlight_boot_release();
        }
    }
}

static void strip_chrome(lv_obj_t *obj)
{
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_outline_width(obj, 0, 0);
    lv_obj_set_style_shadow_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
}

static void anim_timer(lv_timer_t *timer)
{
    (void)timer;
    int next = 0;
    if (ux_mailbox_take(&s_state_box, &next)) {
        face_ux_pre_state(next);
        face_player_set_app_state((groky_state_t)next);
        face_on_state(next);
        face_vec_view_refresh();
    }
    if (atomic_exchange(&s_pop_pending, false)) {
        /* Wake: the listening pose pops (1.0 -> 1.06 -> 1.0, 160 ms) on
         * this tick, before the clip bridge has a decoded frame. */
        face_player_pop();
    }
    face_ui_tick();
    if (!ota_update_holds_screen()) {
        face_player_set_link_ready(wifi_mgr_connected(), face_link_up(), esp_timer_get_time() / 1000);
        face_player_tick();
        int full = atomic_load(&s_full_frames);
        if (full > 0) {
            atomic_fetch_sub(&s_full_frames, 1);
            lv_obj_invalidate(lv_screen_active());
        }
    }
}

static void build_ui(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(scr, 0, 0);
    lv_obj_set_style_clip_corner(scr, false, 0);
    strip_chrome(scr);

    face_player_attach(scr);
    face_ui_init(scr);

    lv_obj_invalidate(scr);
    atomic_store(&s_full_frames, 8);
    lv_timer_create(anim_timer, 33, NULL);
}

/* The LVGL adapter stores this magic at the start of its touch context.
 * The following word is the esp_lcd touch handle. A multi-touch slot uses
 * the other magic and points at that context. */
#define GROKY_TOUCH_CTX_MAGIC  UINT32_C(0x54435458)
#define GROKY_TOUCH_SLOT_MAGIC UINT32_C(0x54534C54)

typedef struct {
    uint32_t magic;
    void *next;
} touch_head_t;

static esp_lcd_touch_handle_t touch_handle_from_indev(lv_indev_t *indev)
{
    touch_head_t *head = lv_indev_get_driver_data(indev);
    if (head == NULL) {
        return NULL;
    }
    if (head->magic == GROKY_TOUCH_CTX_MAGIC) {
        return (esp_lcd_touch_handle_t)head->next;
    }
    if (head->magic == GROKY_TOUCH_SLOT_MAGIC && head->next != NULL) {
        touch_head_t *ctx = head->next;
        if (ctx->magic == GROKY_TOUCH_CTX_MAGIC) {
            return (esp_lcd_touch_handle_t)ctx->next;
        }
    }
    return NULL;
}

/* Multi-touch count. LV_USE_GESTURE_RECOGNITION is off, so the adapter
 * asks esp_lcd_touch for one point and the indev never sees a second
 * finger. The GT911 driver still keeps the controller's touch_cnt in
 * tp->data.points (up to CONFIG_ESP_LCD_TOUCH_MAX_POINTS) and calls
 * process_coordinates on every read with a touch, so the count is taken
 * there. A release calls nothing; face.c only reads it while pressed. */
static void (*s_prev_process)(esp_lcd_touch_handle_t tp, uint16_t *x, uint16_t *y, uint16_t *strength,
                              uint8_t *point_num, uint8_t max_point_num);

static void touch_count_cb(esp_lcd_touch_handle_t tp, uint16_t *x, uint16_t *y, uint16_t *strength,
                           uint8_t *point_num, uint8_t max_point_num)
{
    if (tp != NULL) {
        atomic_store(&s_touch_points, (int)tp->data.points);
    }
    if (s_prev_process != NULL) {
        s_prev_process(tp, x, y, strength, point_num, max_point_num);
    }
}

static void hook_touch_count(void)
{
    lv_indev_t *indev = bsp_display_get_input_dev();
    esp_lcd_touch_handle_t touch = indev != NULL ? touch_handle_from_indev(indev) : NULL;
    if (touch == NULL) {
        ESP_LOGW(TAG, "touch handle not found: two-finger hold falls back to the 2 s hold");
        return;
    }
    if (touch->config.process_coordinates != touch_count_cb) {
        s_prev_process = touch->config.process_coordinates;
        touch->config.process_coordinates = touch_count_cb;
    }
    ESP_LOGI(TAG, "touch point count hooked (max %d)", CONFIG_ESP_LCD_TOUCH_MAX_POINTS);
}

int ui_eyes_touch_points(void)
{
    return atomic_load(&s_touch_points);
}

#if CONFIG_GROKY_DISPLAY_ROTATE_180
static lv_indev_read_cb_t s_touch_read;

static void touch_read_flipped(lv_indev_t *indev, lv_indev_data_t *data)
{
    if (s_touch_read != NULL) {
        s_touch_read(indev, data);
    }
    data->point.x = (BSP_LCD_H_RES - 1) - data->point.x;
    data->point.y = (BSP_LCD_V_RES - 1) - data->point.y;
}

static void apply_orientation(lv_display_t *disp)
{
    esp_lcd_panel_handle_t panel = bsp_display_get_panel_handle();
    esp_err_t err = panel != NULL ? esp_lcd_panel_mirror(panel, true, true) : ESP_ERR_INVALID_STATE;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "panel mirror failed (%s), using LVGL rotation", esp_err_to_name(err));
        lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_180);
    } else {
        ESP_LOGI(TAG, "display mirrored 180");
    }

    lv_indev_t *indev = bsp_display_get_input_dev();
    esp_lcd_touch_handle_t touch = indev != NULL ? touch_handle_from_indev(indev) : NULL;
    if (touch != NULL &&
        esp_lcd_touch_set_mirror_x(touch, true) == ESP_OK &&
        esp_lcd_touch_set_mirror_y(touch, true) == ESP_OK) {
        ESP_LOGI(TAG, "touch mirrored to match the panel");
        return;
    }
    if (indev != NULL) {
        s_touch_read = lv_indev_get_read_cb(indev);
        lv_indev_set_read_cb(indev, touch_read_flipped);
        ESP_LOGI(TAG, "touch coordinates flipped in the input callback");
    }
}
#else
static void apply_orientation(lv_display_t *disp)
{
    (void)disp;
}
#endif

static void ui_task(void *arg)
{
    (void)arg;
    /* Same tear mode as Waveshare example 08. LVGL stays on core 0 so
     * the AFE fetch task can own core 1. Full-frame mode redrew the
     * whole panel and only flashed a frame every few seconds. */
    bsp_display_cfg_t cfg = {
        .lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG(),
        .rotation = ESP_LV_ADAPTER_ROTATE_0,
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL,
        .touch_flags = {
            .swap_xy = 0,
            .mirror_x = 0,
            .mirror_y = 0,
        },
    };
    cfg.lv_adapter_cfg.task_core_id = 0;
    cfg.lv_adapter_cfg.task_priority = 3;
    cfg.lv_adapter_cfg.task_stack_size = 12 * 1024;
    /* The adapter default minimum is 1 ms. At 100 Hz that is 0 ticks, so
     * ulTaskNotifyTake returns immediately and the LVGL task starves IDLE0.
     * One tick is the shortest wait that still feeds the idle watchdog.
     * Core 0 stays the LVGL core so the AFE fetch task can own core 1. */
    cfg.lv_adapter_cfg.task_min_delay_ms = portTICK_PERIOD_MS;
    lv_display_t *disp = bsp_display_start_with_config(&cfg);
    if (disp == NULL) {
        ESP_LOGE(TAG, "bsp_display_start failed");
        event_bus_post(GROKY_EVT_ERROR, 0, "display");
        atomic_store(&s_display_done, true);
        vTaskDelete(NULL);
        return;
    }
    dpi_scanout_prefer();
    dpi_backlight_boot_hold();
    void *fb0 = NULL;
    void *fb1 = NULL;
    void *fb2 = NULL;
    esp_lcd_panel_handle_t panel = bsp_display_get_panel_handle();
    size_t fb_bytes = (size_t)BSP_LCD_H_RES * (size_t)BSP_LCD_V_RES * sizeof(uint16_t);
    if (panel != NULL &&
        esp_lcd_dpi_panel_get_frame_buffer(panel, 3, &fb0, &fb1, &fb2) == ESP_OK) {
        void *fbs[3] = {fb0, fb1, fb2};
        for (int i = 0; i < 3; i++) {
            if (fbs[i] == NULL) {
                continue;
            }
            memset(fbs[i], 0, fb_bytes);
            esp_cache_msync(fbs[i], fb_bytes,
                            ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
        }
        ESP_LOGI(TAG, "cleared 3 framebuffers (%u bytes) to black", (unsigned)fb_bytes);
    } else {
        ESP_LOGW(TAG, "could not clear DPI framebuffers");
    }
    ESP_LOGI(TAG, "display %dx%d", BSP_LCD_H_RES, BSP_LCD_V_RES);
    groky_log_heap("after display");

    if (bsp_display_lock(5000) == ESP_OK) {
        apply_orientation(disp);
        lv_display_add_event_cb(disp, refr_cb, LV_EVENT_REFR_START, NULL);
        lv_display_add_event_cb(disp, refr_cb, LV_EVENT_REFR_READY, NULL);
        hook_touch_count();
        build_ui();
        atomic_store(&s_boot_frame, true);
        bsp_display_unlock();
    } else {
        ESP_LOGE(TAG, "LVGL lock failed");
    }
    atomic_store(&s_display_done, true);
    vTaskDelete(NULL);
}

void ui_eyes_start(void)
{
    /* Display bring-up reads flash (NVS, LittleFS, mapped data) while the
     * cache is off. A PSRAM stack fails that check. 16 KB matches the
     * stack this task used before the PSRAM experiment. */
    if (xTaskCreate(ui_task, "ui", 16384, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "task create failed");
    }
}

void ui_eyes_wait_ready(uint32_t timeout_ms)
{
    TickType_t start = xTaskGetTickCount();
    while (!atomic_load(&s_display_done)) {
        if ((xTaskGetTickCount() - start) > pdMS_TO_TICKS(timeout_ms)) {
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void ui_eyes_set_state(groky_state_t state)
{
    /* Never blocks and never touches LVGL or the player from this task:
     * the LVGL task applies the latest state on its next tick (<= 33 ms). */
    if (state == GROKY_STATE_LISTENING) {
        atomic_store(&s_pop_pending, true);
    }
    ux_mailbox_post(&s_state_box, (int)state);
}
