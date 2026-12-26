#include "ota_health_esp.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

#include "internal_call.h"
#include "local_mode_esp.h"
#include "ota_policy.h"
#include "tailnet.h"
#include "wifi_mgr.h"

static const char *TAG = "ota_health";

#define NS_OTA "groky_ota"
#define NVS_NEED_TAILNET "need_tn"
#define NVS_ROLLBACK "rb_why"
#define ROLLBACK_WHY_MAX 64

static atomic_bool s_http_up;
static atomic_bool s_watching;
static bool s_need_tailnet;
static ota_image_kind_t s_kind = OTA_IMAGE_UNKNOWN;
static char s_last_rollback[ROLLBACK_WHY_MAX];
static bool s_rollback_loaded;

void ota_health_note_http(bool up)
{
    atomic_store(&s_http_up, up);
}

static ota_image_kind_t kind_from_partition(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running == NULL) {
        return OTA_IMAGE_UNKNOWN;
    }
    if (running->subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY) {
        return OTA_IMAGE_FACTORY;
    }
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    if (esp_ota_get_state_partition(running, &state) != ESP_OK) {
        return OTA_IMAGE_UNKNOWN;
    }
    switch (state) {
    case ESP_OTA_IMG_PENDING_VERIFY:
        return OTA_IMAGE_PENDING;
    case ESP_OTA_IMG_VALID:
        return OTA_IMAGE_VALID;
    case ESP_OTA_IMG_NEW:
        return OTA_IMAGE_NEW;
    case ESP_OTA_IMG_INVALID:
        return OTA_IMAGE_INVALID;
    case ESP_OTA_IMG_ABORTED:
        return OTA_IMAGE_ABORTED;
    default:
        return OTA_IMAGE_UNDEFINED;
    }
}

static void load_rollback_reason(void);

void ota_health_boot(void)
{
    s_kind = kind_from_partition();
}

void ota_health_load(void)
{
    load_rollback_reason();
}

void ota_health_note_valid(void)
{
    if (s_kind == OTA_IMAGE_PENDING || s_kind == OTA_IMAGE_NEW) {
        s_kind = OTA_IMAGE_VALID;
    }
    atomic_store(&s_watching, false);
}

static esp_err_t need_tailnet_job(void *arg)
{
    bool on = arg != NULL;
    nvs_handle_t h;
    if (nvs_open(NS_OTA, NVS_READWRITE, &h) != ESP_OK) {
        return ESP_OK;
    }
    esp_err_t err = on ? nvs_set_u8(h, NVS_NEED_TAILNET, 1) : nvs_erase_key(h, NVS_NEED_TAILNET);
    if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND) {
        (void)nvs_commit(h);
    }
    nvs_close(h);
    return ESP_OK;
}

void ota_health_need_tailnet(bool on)
{
    (void)run_on_internal_stack(need_tailnet_job, on ? (void *)1 : NULL);
}

static bool read_need_tailnet(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open(NS_OTA, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    bool on = nvs_get_u8(h, NVS_NEED_TAILNET, &v) == ESP_OK && v != 0;
    nvs_close(h);
    return on;
}

static void load_rollback_reason(void)
{
    nvs_handle_t h;
    size_t n = sizeof(s_last_rollback);
    if (s_rollback_loaded) {
        return;
    }
    s_rollback_loaded = true;
    s_last_rollback[0] = '\0';
    if (nvs_open(NS_OTA, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    if (nvs_get_str(h, NVS_ROLLBACK, s_last_rollback, &n) != ESP_OK) {
        s_last_rollback[0] = '\0';
    }
    nvs_close(h);
}

static esp_err_t persist_rollback_job(void *arg)
{
    const char *why = arg;
    nvs_handle_t h;
    if (why == NULL || why[0] == '\0') {
        return ESP_OK;
    }
    if (nvs_open(NS_OTA, NVS_READWRITE, &h) != ESP_OK) {
        return ESP_OK;
    }
    if (nvs_set_str(h, NVS_ROLLBACK, why) == ESP_OK) {
        (void)nvs_commit(h);
        snprintf(s_last_rollback, sizeof(s_last_rollback), "%s", why);
        s_rollback_loaded = true;
    }
    nvs_close(h);
    return ESP_OK;
}

const char *ota_health_last_rollback(void)
{
    return s_last_rollback;
}

static bool running_pending(void)
{
    return ota_image_pending_verify(s_kind);
}

const char *ota_health_image_state(void)
{
    return ota_image_state_name(s_kind, atomic_load(&s_watching));
}

bool ota_health_pending_verify(void)
{
    return ota_image_pending_verify(s_kind);
}

static void health_task(void *arg)
{
    (void)arg;
    ota_health_t h;
    char why[ROLLBACK_WHY_MAX];
    char last_why[ROLLBACK_WHY_MAX] = "";
    ota_health_init(&h);
    ESP_LOGI(TAG, "new image pending: valid after %d s healthy (wifi, http%s), rollback at %d s", OTA_HEALTH_STABLE_MS / 1000,
             s_need_tailnet ? ", tailnet" : "", OTA_HEALTH_DEADLINE_MS / 1000);
    while (true) {
        tailnet_snapshot_t snap;
        ota_health_in_t in = {
            .wifi_up = wifi_mgr_connected(),
            .http_up = atomic_load(&s_http_up),
            .tailnet_up = local_mode_tailnet_ip() != 0,
            .need_tailnet = s_need_tailnet,
            .tailnet_gave_up = tailnet_gave_up(),
            .tailnet_attempts = tailnet_start_attempts(),
        };
        ota_health_act_t act = ota_health_step(&h, &in, esp_timer_get_time() / 1000);
        if (ota_health_fail_reason(&in, why, sizeof(why)) < 0) {
            snprintf(why, sizeof(why), "unknown");
        }
        if (strcmp(why, last_why) != 0) {
            tailnet_snapshot(&snap);
            ESP_LOGW(TAG, "pending image: %s (wifi %d http %d tailnet %d phase %s)", why, in.wifi_up, in.http_up,
                     in.tailnet_up, tailnet_phase_name(snap.phase));
            snprintf(last_why, sizeof(last_why), "%s", why);
        }
        if (act == OTA_HEALTH_VALID) {
            esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
            ESP_LOGI(TAG, "new image healthy, marked valid: %s", esp_err_to_name(err));
            ota_health_need_tailnet(false);
            if (err == ESP_OK) {
                ota_health_note_valid();
            } else {
                atomic_store(&s_watching, false);
            }
            vTaskDelete(NULL);
            return;
        }
        if (act == OTA_HEALTH_ROLLBACK) {
            tailnet_snapshot(&snap);
            ESP_LOGE(TAG, "new image not healthy: %s (wifi %d http %d tailnet %d need_tailnet %d phase %s note %s), rolling back",
                     why, in.wifi_up, in.http_up, in.tailnet_up, in.need_tailnet, tailnet_phase_name(snap.phase),
                     snap.note[0] != '\0' ? snap.note : "-");
            (void)persist_rollback_job(why);
            ota_health_need_tailnet(false);
            esp_err_t err = esp_ota_mark_app_invalid_rollback_and_reboot();
            ESP_LOGE(TAG, "rollback failed: %s", esp_err_to_name(err));
            atomic_store(&s_watching, false);
            vTaskDelete(NULL);
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

bool ota_health_watch(void)
{
    if (s_kind == OTA_IMAGE_UNKNOWN) {
        ota_health_boot();
    }
    if (!running_pending()) {
        return false;
    }
    s_need_tailnet = read_need_tailnet();
    atomic_store(&s_watching, true);
    if (xTaskCreate(health_task, "ota_health", 4096, NULL, 2, NULL) != pdPASS) {
        atomic_store(&s_watching, false);
        ESP_LOGW(TAG, "health watch not started, confirming the image now");
        return false;
    }
    return true;
}
