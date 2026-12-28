#include <stdlib.h>
#include <string.h>

#include "bsp/esp-bsp.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "groky_nvs_copy.h"
#include "lvgl.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "groky_panel.h"

static const char *TAG = "repair";

#define WIFI_CONNECTED_BIT BIT0
#define NVS_NS "groky_wifi"

static EventGroupHandle_t s_wifi_events;
static int s_retry;
static bool s_sta_up;
static volatile bool s_ota_busy;

static bool pop_ok(httpd_req_t *req)
{
    const char *want = CONFIG_GROKY_WIFI_PROV_POP;
    if (want[0] == '\0') {
        return false;
    }
    char got[64];
    if (httpd_req_get_hdr_value_str(req, "X-Groky-Pop", got, sizeof(got)) != ESP_OK) {
        return false;
    }
    size_t n = strlen(want);
    if (strlen(got) != n) {
        return false;
    }
    uint8_t diff = 0;
    for (size_t i = 0; i < n; i++) {
        diff |= (uint8_t)got[i] ^ (uint8_t)want[i];
    }
    return diff == 0;
}

static esp_err_t save_sta(const char *ssid, const char *pass)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(handle, "ssid", ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(handle, "pass", pass != NULL ? pass : "");
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

static bool load_sta(char *ssid, size_t ssid_len, char *pass, size_t pass_len)
{
    nvs_handle_t handle;
    if (nvs_open(NVS_NS, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    size_t n = ssid_len;
    esp_err_t err = nvs_get_str(handle, "ssid", ssid, &n);
    if (err != ESP_OK || ssid[0] == '\0') {
        nvs_close(handle);
        return false;
    }
    n = pass_len;
    if (nvs_get_str(handle, "pass", pass, &n) != ESP_OK) {
        pass[0] = '\0';
    }
    nvs_close(handle);
    return true;
}

static esp_err_t read_body(httpd_req_t *req, char *body, size_t cap)
{
    if (req->content_len <= 0 || (size_t)req->content_len >= cap) {
        return ESP_ERR_INVALID_SIZE;
    }
    int got = 0;
    int timeouts = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, body + got, (size_t)(req->content_len - got));
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts > 10) {
                return ESP_FAIL;
            }
            continue;
        }
        timeouts = 0;
        if (n <= 0) {
            return ESP_FAIL;
        }
        got += n;
    }
    body[got] = '\0';
    return ESP_OK;
}

static esp_err_t provision_post(httpd_req_t *req)
{
    if (s_sta_up) {
        httpd_resp_set_status(req, "403 Forbidden");
        return httpd_resp_sendstr(req, "{\"error\":\"already joined\"}");
    }
    if (!pop_ok(req)) {
        httpd_resp_set_status(req, "401 Unauthorized");
        return httpd_resp_sendstr(req, "{\"error\":\"unauthorized\"}");
    }
    char body[513];
    if (read_body(req, body, sizeof(body)) != ESP_OK) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"error\":\"body\"}");
    }
    cJSON *json = cJSON_Parse(body);
    const cJSON *ssid = json != NULL ? cJSON_GetObjectItem(json, "ssid") : NULL;
    const cJSON *pass = json != NULL ? cJSON_GetObjectItem(json, "password") : NULL;
    if (!cJSON_IsString(ssid) || ssid->valuestring[0] == '\0') {
        cJSON_Delete(json);
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"error\":\"ssid\"}");
    }
    esp_err_t err = save_sta(ssid->valuestring, cJSON_IsString(pass) ? pass->valuestring : "");
    cJSON_Delete(json);
    if (err != ESP_OK) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"error\":\"nvs\"}");
    }
    httpd_resp_sendstr(req, "{\"status\":\"saved\"}");
    vTaskDelay(pdMS_TO_TICKS(400));
    esp_restart();
    return ESP_OK;
}

static void ota_task(void *arg)
{
    char *url = (char *)arg;
    esp_http_client_config_t http = {
        .url = url,
        .timeout_ms = 20000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_https_ota_config_t ota = {.http_config = &http};
    esp_err_t err = esp_https_ota(&ota);
    free(url);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "app written to an OTA slot, restarting");
        esp_restart();
    }
    ESP_LOGE(TAG, "OTA failed: %s", esp_err_to_name(err));
    s_ota_busy = false;
    vTaskDelete(NULL);
}

static esp_err_t ota_post(httpd_req_t *req)
{
    if (!pop_ok(req)) {
        httpd_resp_set_status(req, "401 Unauthorized");
        return httpd_resp_sendstr(req, "{\"error\":\"unauthorized\"}");
    }
    if (!s_sta_up) {
        httpd_resp_set_status(req, "409 Conflict");
        return httpd_resp_sendstr(req, "{\"error\":\"join wifi first\"}");
    }
    if (s_ota_busy) {
        httpd_resp_set_status(req, "409 Conflict");
        return httpd_resp_sendstr(req, "{\"error\":\"ota in progress\"}");
    }
    char body[513];
    if (read_body(req, body, sizeof(body)) != ESP_OK) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"error\":\"body\"}");
    }
    cJSON *json = cJSON_Parse(body);
    const cJSON *url = json != NULL ? cJSON_GetObjectItem(json, "url") : NULL;
    if (!cJSON_IsString(url) || strncmp(url->valuestring, "https://", 8) != 0) {
        cJSON_Delete(json);
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"error\":\"https url\"}");
    }
    char *copy = strdup(url->valuestring);
    cJSON_Delete(json);
    s_ota_busy = true;
    if (copy == NULL || xTaskCreate(ota_task, "ota", 8192, copy, 4, NULL) != pdPASS) {
        s_ota_busy = false;
        free(copy);
        return ESP_FAIL;
    }
    return httpd_resp_sendstr(req, "{\"status\":\"updating\"}");
}

static void start_http(void)
{
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 8192;
    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "http server failed");
        return;
    }
    const httpd_uri_t provision = {
        .uri = "/provision",
        .method = HTTP_POST,
        .handler = provision_post,
    };
    const httpd_uri_t ota = {
        .uri = "/ota",
        .method = HTTP_POST,
        .handler = ota_post,
    };
    httpd_register_uri_handler(server, &provision);
    httpd_register_uri_handler(server, &ota);
}

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_sta_up = false;
        s_retry++;
        if (s_retry < 8) {
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(s_wifi_events, BIT1);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_sta_up = true;
        s_retry = 0;
        xEventGroupSetBits(s_wifi_events, WIFI_CONNECTED_BIT);
    }
}

static void start_softap(void)
{
    uint8_t mac[6] = {0};
    esp_wifi_get_mac(WIFI_IF_AP, mac);
    char ssid[32];
    snprintf(ssid, sizeof(ssid), "Groky-%02X%02X%02X", mac[3], mac[4], mac[5]);
    wifi_config_t ap = {0};
    strncpy((char *)ap.ap.ssid, ssid, sizeof(ap.ap.ssid) - 1);
    ap.ap.ssid_len = (uint8_t)strlen(ssid);
    ap.ap.channel = 1;
    ap.ap.authmode = WIFI_AUTH_OPEN;
    ap.ap.max_connection = 2;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "setup SoftAP %s", ssid);
}

static void start_sta(const char *ssid, const char *pass)
{
    wifi_config_t cfg = {0};
    strncpy((char *)cfg.sta.ssid, ssid, sizeof(cfg.sta.ssid) - 1);
    if (pass != NULL) {
        strncpy((char *)cfg.sta.password, pass, sizeof(cfg.sta.password) - 1);
    }
    cfg.sta.threshold.authmode = (pass != NULL && pass[0] != '\0') ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
}

static void show_repair(void)
{
    if (bsp_display_start() == NULL) {
        ESP_LOGE(TAG, "display failed");
        return;
    }
    bsp_display_brightness_set(80);
    if (bsp_display_lock(5000) != ESP_OK) {
        return;
    }
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x000000), 0);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *eye = lv_obj_create(screen);
        lv_obj_set_size(eye, GROKY_PX(160), GROKY_PX(160));
        lv_obj_set_pos(eye, GROKY_PX(190) + i * GROKY_PX(220), GROKY_PX(240));
        lv_obj_set_style_radius(eye, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(eye, lv_color_hex(0xFFD24A), 0);
        lv_obj_set_style_border_width(eye, 0, 0);
        lv_obj_t *lid = lv_obj_create(eye);
        lv_obj_set_size(lid, GROKY_PX(160), GROKY_PX(20));
        lv_obj_set_style_bg_color(lid, lv_color_hex(0x000000), 0);
        lv_obj_set_style_border_width(lid, 0, 0);
    }
    lv_obj_t *label = lv_label_create(screen);
    lv_label_set_text(label, "repair");
    lv_obj_set_style_text_color(label, lv_color_hex(0xFFD24A), 0);
    lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -GROKY_PX(80));
    bsp_display_unlock();
}

void app_main(void)
{
    ESP_LOGI(TAG, "Groky recovery");
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    err = groky_nvs_copy_settings();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "settings copy: %s", esp_err_to_name(err));
    }
    (void)esp_ota_mark_app_valid_cancel_rollback();
    show_repair();

    s_wifi_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_wifi, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_wifi, NULL));

    char ssid[33] = {0};
    char pass[65] = {0};
    if (load_sta(ssid, sizeof(ssid), pass, sizeof(pass))) {
        start_sta(ssid, pass);
        EventBits_t bits = xEventGroupWaitBits(s_wifi_events, WIFI_CONNECTED_BIT | BIT1, pdFALSE, pdFALSE, pdMS_TO_TICKS(20000));
        if ((bits & WIFI_CONNECTED_BIT) == 0) {
            esp_wifi_stop();
            start_softap();
        }
    } else {
        start_softap();
    }
    start_http();
}
