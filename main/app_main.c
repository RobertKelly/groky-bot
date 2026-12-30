#include <stdio.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "audio_pipeline.h"
#include "dma_budget.h"
#include "dma_reserve.h"
#include "event_bus.h"
#include "face.h"
#include "grokbot_voice.h"
#include "groky_nvs_copy.h"
#include "key_store.h"
#include "local_mode_esp.h"
#include "ota_health_esp.h"
#include "ota_update.h"
#include "reset_reason.h"
#include "crash_store.h"
#include "wake_hist.h"
#include "state_machine.h"
#include "storage.h"
#include "tz_setting_esp.h"
#include "ui_eyes.h"
#include "usb_console.h"
#include "voice_client.h"
#include "wake_word.h"
#include "wifi_mgr.h"
#include "esp_app_desc.h"
#include "groky_version.h"
#include "version_json.h"
#include "bot_store.h"

static const char *TAG = "groky";

void groky_log_heap(const char *when)
{
    ESP_LOGI(TAG, "%s internal free %u largest %u, dma free %u largest %u, reserve tls %u ml %u", when,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
             dma_reserve_tls_held(), dma_reserve_ml_held());
}

void groky_log_stacks(void)
{
    static const char *const names[] = {
        "main", "ui", "lvgl", "face_vec", "audio", "audio_diag", "wake", "state",
        "console", "net", "httpd", "voice", "grok", "voice_warm", "local", "push",
        "tailnet", "tailnet_mon", "tailnet_keep", "ml_wg_mgr", "ml_coord", "ml_net_io",
        "ml_derp_tx", "cpu0watch", "earcon", "ota_health", "dns", "IDLE0", "IDLE1",
    };
    size_t i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        TaskHandle_t task = xTaskGetHandle(names[i]);
        if (task != NULL) {
            ESP_LOGI(TAG, "stack %s high-water %u", names[i], (unsigned)uxTaskGetStackHighWaterMark(task));
        }
    }
}

void groky_mem_report(const char *when)
{
    unsigned internal_free = (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    unsigned dma_largest = (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    unsigned tls_held = dma_reserve_tls_held();
    unsigned ml_held = dma_reserve_ml_held();
    unsigned headroom = dma_tls_headroom(dma_largest, tls_held);
    groky_log_heap(when);
    groky_log_stacks();
    if (!dma_boot_budget_ok(internal_free, dma_largest, tls_held, ml_held)) {
        ESP_LOGE(TAG, "%s memory budget failed internal %u dma largest %u headroom %u reserve tls %u ml %u",
                 when, internal_free, dma_largest, headroom, tls_held, ml_held);
    } else {
        ESP_LOGI(TAG, "%s memory budget ok headroom %u", when, headroom);
    }
}

static void init_nvs(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    err = groky_nvs_copy_settings();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "settings copy: %s (retried next boot)", esp_err_to_name(err));
    }
}

static void cache_boot_identity(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *running = esp_ota_get_running_partition();
    char build_time[VERSION_CACHE_TIME_MAX];
    snprintf(build_time, sizeof(build_time), "%s %s", app != NULL ? app->date : "", app != NULL ? app->time : "");
    version_cache_store(app != NULL ? app->version : "", GROKY_GIT_SHA, build_time,
                        running != NULL ? running->label : "");
}

void app_main(void)
{
    ESP_LOGI(TAG, "Groky firmware %s %s", esp_app_get_description()->version, GROKY_GIT_SHA);
    groky_log_heap("boot");
    dma_reserve_boot();
    groky_log_heap("after reserve");
    ota_health_boot();
    cache_boot_identity();
    init_nvs();
    ota_health_load();
    reset_reason_boot();
    crash_store_note_identity(esp_app_get_description()->version, GROKY_GIT_SHA, reset_reason_boot_count());
    crash_store_boot();
    wake_hist_boot();
    voice_client_load_voice();
    storage_mount();
    bot_store_init();
    key_store_init(); /* tailnet key setup: status + setup token only */
    local_mode_init(); /* notes_local (default off: notes kept by Grok Bot) */
    tz_setting_init(); /* saved time zone into TZ before the face, alarms and audio start */
    event_bus_init();
    usb_console_start();
    groky_log_heap("after console");
    groky_log_heap("before wifi");
    ota_update_init();
    wifi_mgr_start();
    groky_log_heap("after wifi");
    face_start();
    /* No link to wait for: the face dims only without Wi-Fi (face_ready).
     * Answers arrive by /speak and the Grok Bot callback over the tailnet. */
    face_set_link(true);
    state_machine_start();
    ui_eyes_start();
    ui_eyes_wait_ready(30000);
    groky_log_heap("after face");
    audio_pipeline_start();
    groky_log_heap("after audio");
    wake_word_start();
    groky_mem_report("after wake");
    push_esp_start();
    /* Confirm this OTA slot once the tasks exist. A crash before this
     * line leaves the slot pending so the bootloader can roll back. */
    if (!ota_health_watch()) {
        esp_err_t marked = esp_ota_mark_app_valid_cancel_rollback();
        if (marked != ESP_OK && marked != ESP_ERR_NOT_SUPPORTED) {
            ESP_LOGW(TAG, "mark app valid: %s", esp_err_to_name(marked));
        } else {
            ota_health_note_valid();
        }
    }
}
