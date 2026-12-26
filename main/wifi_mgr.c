#include "wifi_mgr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "audio_pipeline.h"
#include "groky.h"
#include "event_bus.h"
#include "internal_call.h"
#include "url_form.h"
#include "sounds.h"
#include "speak_server.h"
#include "tailnet.h"
#include "voice_client.h"
#include "wifi_join.h"
#include "wifi_scan_list.h"

static const char *TAG = "wifi";

#define WIFI_CONNECTED_BIT BIT0
#define NVS_NS "groky_wifi"

#define SCAN_RECS 32
#define SCAN_TIMEOUT_US 20000000

static EventGroupHandle_t s_wifi_events;
static SemaphoreHandle_t s_mu;
static int s_retry;
static bool s_autoconnect = true;
static esp_timer_handle_t s_reconn;
static esp_timer_handle_t s_scan_watch;
static esp_timer_handle_t s_sdio_recover;
static volatile int64_t s_sdio_drop_us;
static volatile int64_t s_transport_ok_us;
static volatile int64_t s_sdio_bounce_us;
static bool s_services_started;
static bool s_time_ready;
static bool s_wifi_started;
static httpd_handle_t s_prov_httpd;
static wifi_join_t s_join;
static wifi_scan_state_t s_scan_state = WIFI_SCAN_IDLE;
static bool s_scan_busy;
static bool s_scan_hold;
static bool s_scan_resume;
static wifi_scan_list_t s_scan;
static wifi_ap_record_t s_recs[SCAN_RECS];

static void schedule_reconnect(void);
static void scan_hold_end(void);

static void reconnect_cb(void *arg)
{
    (void)arg;
    if (!s_autoconnect || wifi_mgr_connected() || s_scan_hold) {
        return;
    }
    ESP_LOGI(TAG, "reconnect attempt %d", s_retry);
    esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK && err != ESP_ERR_WIFI_CONN) {
        ESP_LOGW(TAG, "reconnect: %s", esp_err_to_name(err));
    }
}

static void scan_watch_cb(void *arg)
{
    (void)arg;
    if (!s_scan_busy) {
        return;
    }
    ESP_LOGW(TAG, "scan timed out");
    esp_wifi_scan_stop();
    esp_wifi_clear_ap_list();
    if (s_mu != NULL) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
    }
    s_scan_state = WIFI_SCAN_FAILED;
    s_scan_busy = false;
    if (s_mu != NULL) {
        xSemaphoreGive(s_mu);
    }
    scan_hold_end();
}

static void scan_hold_end(void)
{
    bool resume = s_scan_resume;
    s_scan_hold = false;
    s_scan_resume = false;
    if (!resume) {
        return;
    }
    s_autoconnect = true;
    if (!wifi_mgr_connected() && wifi_join_state(&s_join) != WIFI_JOIN_PENDING) {
        schedule_reconnect();
    }
}

static void sdio_recover_cb(void *arg)
{
    int64_t drop_us;
    (void)arg;
    drop_us = s_sdio_drop_us;
    if (drop_us == 0 || s_transport_ok_us > drop_us) {
        return;
    }
    s_sdio_bounce_us = esp_timer_get_time();
    ESP_LOGW(TAG, "sdio drop did not clear, reconnect dma free %u largest %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
    esp_wifi_disconnect();
    esp_wifi_connect();
}

void groky_sdio_rx_dropped(uint32_t len)
{
    int64_t now = esp_timer_get_time();
    ESP_LOGW(TAG, "sdio drop len %u dma free %u largest %u", (unsigned)len,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
    if (s_sdio_bounce_us != 0 && now - s_sdio_bounce_us < 15000000) {
        return;
    }
    s_sdio_drop_us = now;
    if (s_sdio_recover == NULL) {
        return;
    }
    esp_timer_stop(s_sdio_recover);
    esp_timer_start_once(s_sdio_recover, 3000000);
}

void wifi_mgr_note_transport_ok(void)
{
    s_transport_ok_us = esp_timer_get_time();
}

static void schedule_reconnect(void)
{
    if (s_reconn == NULL) {
        const esp_timer_create_args_t args = {
            .callback = reconnect_cb,
            .name = "wifi-re",
        };
        if (esp_timer_create(&args, &s_reconn) != ESP_OK) {
            esp_wifi_connect();
            return;
        }
    }
    esp_timer_stop(s_reconn);
    unsigned shift = s_retry > 4 ? 4 : (s_retry > 0 ? (unsigned)s_retry - 1 : 0);
    uint32_t ms = 500u << shift;
    if (ms > 8000) {
        ms = 8000;
    }
    ESP_LOGI(TAG, "reconnect in %u ms", (unsigned)ms);
    esp_timer_start_once(s_reconn, (uint64_t)ms * 1000);
}

static void collect_scan(const wifi_event_sta_scan_done_t *done)
{
    uint32_t status = done != NULL ? done->status : 1;
    if (s_scan_watch != NULL) {
        esp_timer_stop(s_scan_watch);
    }
    if (status != 0) {
        ESP_LOGW(TAG, "scan failed status %u", (unsigned)status);
        esp_wifi_clear_ap_list();
        if (s_mu != NULL) {
            xSemaphoreTake(s_mu, portMAX_DELAY);
        }
        s_scan_state = WIFI_SCAN_FAILED;
        s_scan_busy = false;
        if (s_mu != NULL) {
            xSemaphoreGive(s_mu);
        }
        scan_hold_end();
        return;
    }
    uint16_t ap_num = 0;
    esp_err_t err = esp_wifi_scan_get_ap_num(&ap_num);
    uint16_t count = ap_num;
    if (count > SCAN_RECS) {
        count = SCAN_RECS;
    }
    if (err == ESP_OK && count > 0) {
        err = esp_wifi_scan_get_ap_records(&count, s_recs);
    } else {
        esp_wifi_clear_ap_list();
        count = 0;
    }
    ESP_LOGI(TAG, "scan records %s count %u", esp_err_to_name(err), (unsigned)count);
    if (s_mu != NULL) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
    }
    wifi_scan_list_reset(&s_scan);
    if (err == ESP_OK) {
        for (uint16_t i = 0; i < count; i++) {
            wifi_scan_list_add(&s_scan, s_recs[i].ssid, sizeof(s_recs[i].ssid), s_recs[i].rssi,
                               (int)s_recs[i].authmode);
        }
        wifi_scan_list_sort(&s_scan);
    }
    s_scan_state = (err == ESP_OK) ? WIFI_SCAN_DONE : WIFI_SCAN_FAILED;
    s_scan_busy = false;
    int kept = s_scan.count;
    if (s_mu != NULL) {
        xSemaphoreGive(s_mu);
    }
    ESP_LOGI(TAG, "scan kept %d networks", kept);
    scan_hold_end();
}

static void start_services(void)
{
    if (s_services_started) {
        return;
    }
    s_services_started = true;
    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_err_t err = esp_netif_sntp_init(&sntp);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "sntp init: %s", esp_err_to_name(err));
    }
    speak_server_start();
    groky_log_heap("after http");
    if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(20000)) == ESP_OK) {
        s_time_ready = true;
        ESP_LOGI(TAG, "time synced");
    } else {
        ESP_LOGW(TAG, "time sync timed out");
    }
    voice_client_start();
    groky_log_heap("after voice");
    tailnet_start();
}

static void services_task(void *arg)
{
    (void)arg;
    start_services();
    vTaskDelete(NULL);
}

static void event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_autoconnect) {
            esp_wifi_connect();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        collect_scan((const wifi_event_sta_scan_done_t *)data);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *disc = data;
        int reason = disc != NULL ? (int)disc->reason : 0;
        xEventGroupClearBits(s_wifi_events, WIFI_CONNECTED_BIT);
        if (wifi_join_state(&s_join) == WIFI_JOIN_PENDING) {
            wifi_join_act_t act = wifi_join_on_disconnect(&s_join, reason);
            wifi_join_state_t now = wifi_join_state(&s_join);
            if (now == WIFI_JOIN_FAIL || now == WIFI_JOIN_FAIL_AUTH) {
                s_autoconnect = false;
                ESP_LOGW(TAG, "join failed reason %u", (unsigned)reason);
                return;
            }
            if (act == WIFI_JOIN_ACT_CONNECT) {
                esp_err_t err = esp_wifi_connect();
                if (err != ESP_OK && err != ESP_ERR_WIFI_CONN) {
                    ESP_LOGW(TAG, "join connect: %s", esp_err_to_name(err));
                }
                return;
            }
        }
        if (s_scan_hold) {
            return;
        }
        if (!s_autoconnect) {
            return;
        }
        s_retry++;
        ESP_LOGW(TAG, "disconnected reason %u, attempt %d", (unsigned)reason, s_retry);
        schedule_reconnect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "got ip " IPSTR, IP2STR(&event->ip_info.ip));
        s_retry = 0;
        if (s_reconn != NULL) {
            esp_timer_stop(s_reconn);
        }
        wifi_join_on_got_ip(&s_join);
        xEventGroupSetBits(s_wifi_events, WIFI_CONNECTED_BIT);
        event_bus_post(GROKY_EVT_WIFI_UP, 0, NULL);
        if (s_prov_httpd != NULL) {
            httpd_handle_t server = s_prov_httpd;
            s_prov_httpd = NULL;
            httpd_stop(server);
            ESP_LOGI(TAG, "provisioning HTTP server stopped");
        }
        if (s_services_started) {
            tailnet_on_wifi();
        }
        if (!s_services_started) {
            /* This stack only brings up SNTP, voice, and HTTP. It does not
             * touch NVS, so it can live in PSRAM and leave the internal DMA
             * block for the websocket AES descriptors. */
            if (xTaskCreatePinnedToCoreWithCaps(services_task, "net", 6144, NULL, 3, NULL,
                                                tskNO_AFFINITY,
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
                ESP_LOGE(TAG, "services task failed");
            }
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_START) {
        ESP_LOGI(TAG, "provisioning SoftAP is up");
    }
}

static void apply_sta(const char *ssid, const char *password, const char *source)
{
    wifi_config_t wifi_config = {0};
    strncpy((char *)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid) - 1);
    if (password != NULL) {
        strncpy((char *)wifi_config.sta.password, password, sizeof(wifi_config.sta.password) - 1);
    }
    wifi_config.sta.threshold.authmode =
        (password != NULL && password[0] != '\0') ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    wifi_config.sta.pmf_cfg.capable = true;
    wifi_config.sta.pmf_cfg.required = false;
    s_autoconnect = true;
    s_scan_hold = false;
    s_scan_resume = false;
    if (s_reconn != NULL) {
        esp_timer_stop(s_reconn);
    }
    if (s_scan_busy) {
        esp_wifi_scan_stop();
        s_scan_busy = false;
        s_scan_state = WIFI_SCAN_IDLE;
    }
    bool leave_first = s_wifi_started;
    wifi_join_begin(&s_join, leave_first, esp_timer_get_time() / 1000);
    /* STA drops the SoftAP. esp_wifi_start is only valid once; a later
     * join disconnects and connects again. */
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sta mode: %s", esp_err_to_name(err));
        wifi_join_on_error(&s_join);
        return;
    }
    err = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sta config: %s", esp_err_to_name(err));
        wifi_join_on_error(&s_join);
        return;
    }
    if (!s_wifi_started) {
        err = esp_wifi_start();
        if (err == ESP_OK) {
            s_wifi_started = true;
        }
    } else {
        err = esp_wifi_disconnect();
        if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_CONNECT) {
            ESP_LOGW(TAG, "sta leave: %s", esp_err_to_name(err));
        }
        err = esp_wifi_connect();
        if (err == ESP_ERR_WIFI_CONN || err == ESP_ERR_WIFI_STATE) {
            err = ESP_OK;
        }
    }
    if (err != ESP_OK && err != ESP_ERR_WIFI_CONN && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "sta connect: %s", esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "connecting to SSID %s (%s)", ssid, source);
}

static esp_err_t ensure_scan_mode(void)
{
    wifi_mode_t mode = WIFI_MODE_NULL;
    esp_err_t err = esp_wifi_get_mode(&mode);
    if (err != ESP_OK) {
        return err;
    }
    if (mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA) {
        return ESP_OK;
    }
    if (mode != WIFI_MODE_AP) {
        return ESP_ERR_WIFI_MODE;
    }
    /* ESP-IDF scan runs on the station interface. AP-only returns
     * ESP_ERR_WIFI_MODE. APSTA keeps the SoftAP up. */
    err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    ESP_LOGI(TAG, "switch to APSTA for scan: %s", esp_err_to_name(err));
    return err;
}

static bool scan_needs_hold(void)
{
    if (wifi_join_state(&s_join) == WIFI_JOIN_PENDING) {
        return false;
    }
    return !wifi_mgr_connected();
}

static void scan_hold_begin(void)
{
    if (!scan_needs_hold()) {
        s_scan_hold = false;
        s_scan_resume = false;
        return;
    }
    s_scan_hold = true;
    s_scan_resume = s_autoconnect;
    if (s_reconn != NULL) {
        esp_timer_stop(s_reconn);
    }
    s_autoconnect = false;
    esp_wifi_disconnect();
}

static esp_err_t scan_start(bool block)
{
    if (s_mu != NULL) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
    }
    if (s_scan_busy) {
        if (s_mu != NULL) {
            xSemaphoreGive(s_mu);
        }
        return ESP_ERR_INVALID_STATE;
    }
    if (s_mu != NULL) {
        xSemaphoreGive(s_mu);
    }
    if (wifi_join_state(&s_join) == WIFI_JOIN_PENDING) {
        s_scan_state = WIFI_SCAN_FAILED;
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_wifi_started) {
        s_scan_state = WIFI_SCAN_FAILED;
        return ESP_ERR_WIFI_NOT_STARTED;
    }
    esp_err_t err = ensure_scan_mode();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "scan mode: %s", esp_err_to_name(err));
        s_scan_state = WIFI_SCAN_FAILED;
        return err;
    }
    scan_hold_begin();
    if (s_mu != NULL) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
    }
    s_scan_busy = true;
    s_scan_state = WIFI_SCAN_RUNNING;
    if (s_mu != NULL) {
        xSemaphoreGive(s_mu);
    }
    /* NULL uses the IDF defaults: active scan, 120 ms max per channel. */
    err = esp_wifi_scan_start(NULL, block);
    if (err != ESP_OK) {
        if (s_mu != NULL) {
            xSemaphoreTake(s_mu, portMAX_DELAY);
        }
        s_scan_busy = false;
        s_scan_state = WIFI_SCAN_FAILED;
        if (s_mu != NULL) {
            xSemaphoreGive(s_mu);
        }
        ESP_LOGW(TAG, "scan start: %s", esp_err_to_name(err));
        if (err != ESP_ERR_WIFI_STATE && err != ESP_ERR_WIFI_CONN && err != ESP_ERR_WIFI_TIMEOUT) {
            scan_hold_end();
        }
        return err;
    }
    if (s_scan_watch != NULL) {
        esp_timer_stop(s_scan_watch);
        esp_timer_start_once(s_scan_watch, SCAN_TIMEOUT_US);
    }
    return ESP_OK;
}

static bool load_nvs_sta(char *ssid, size_t ssid_len, char *pass, size_t pass_len)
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

typedef struct {
    char ssid[33];
    char pass[65];
} sta_nvs_t;

static esp_err_t write_sta_nvs(void *arg)
{
    sta_nvs_t *in = arg;
    char ssid[33];
    char pass[65];
    memcpy(ssid, in->ssid, sizeof(ssid));
    memcpy(pass, in->pass, sizeof(pass));
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(handle, "ssid", ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(handle, "pass", pass);
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

static esp_err_t save_nvs_sta(const char *ssid, const char *pass)
{
    sta_nvs_t job;
    memset(&job, 0, sizeof(job));
    strncpy(job.ssid, ssid, sizeof(job.ssid) - 1);
    if (pass != NULL) {
        strncpy(job.pass, pass, sizeof(job.pass) - 1);
    }
    return run_on_internal_stack(write_sta_nvs, &job);
}

static bool secret_eq(const char *got)
{
    const char *want = CONFIG_GROKY_WIFI_PROV_POP;
    if (got == NULL || want[0] == '\0') {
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

static bool pop_ok(httpd_req_t *req)
{
    char got[64];
    if (httpd_req_get_hdr_value_str(req, "X-Groky-Pop", got, sizeof(got)) != ESP_OK) {
        return false;
    }
    return secret_eq(got);
}

static esp_err_t provision_post(httpd_req_t *req)
{
    bool hdr_pop = pop_ok(req);
    if (req->content_len <= 0 || req->content_len > 640) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"error\":\"body\"}");
    }
    char body[641];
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
        if (n <= 0) {
            return ESP_FAIL;
        }
        timeouts = 0;
        got += n;
    }
    body[got] = '\0';
    if (body[0] != '{') {
        char pop[64];
        char ssid_form[33];
        char pass_form[65];
        char pick[33];
        url_form_value(body, "pop", pop, sizeof(pop));
        url_form_value(body, "ssid", ssid_form, sizeof(ssid_form));
        url_form_value(body, "pick", pick, sizeof(pick));
        url_form_value(body, "password", pass_form, sizeof(pass_form));
        if (!hdr_pop && !secret_eq(pop)) {
            httpd_resp_set_status(req, "401 Unauthorized");
            httpd_resp_set_type(req, "text/html");
            return httpd_resp_sendstr(req, "<p>Proof did not match. Go back and try again.</p>");
        }
        const char *chosen = ssid_form[0] != '\0' ? ssid_form : pick;
        if (chosen[0] == '\0' || strlen(chosen) > 32 || strlen(pass_form) > 64) {
            httpd_resp_set_status(req, "400 Bad Request");
            return httpd_resp_sendstr(req, "<p>Need a network name.</p>");
        }
        esp_err_t saved = save_nvs_sta(chosen, pass_form);
        if (saved != ESP_OK) {
            httpd_resp_set_status(req, "500 Internal Server Error");
            return httpd_resp_sendstr(req, "<p>Could not store the network.</p>");
        }
        httpd_resp_set_type(req, "text/html");
        esp_err_t sent = httpd_resp_sendstr(req, "<p>Saved. Groky is joining that network.</p>");
        ESP_LOGI(TAG, "portal stored credentials, joining");
        vTaskDelay(pdMS_TO_TICKS(300));
        wifi_mgr_join(chosen, pass_form);
        return sent;
    }
    if (!hdr_pop) {
        httpd_resp_set_status(req, "401 Unauthorized");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"error\":\"unauthorized\"}");
    }
    cJSON *root = cJSON_Parse(body);
    const cJSON *ssid = root == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(root, "ssid");
    const cJSON *pass = root == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(root, "password");
    if (!cJSON_IsString(ssid) || ssid->valuestring == NULL || ssid->valuestring[0] == '\0' ||
        strlen(ssid->valuestring) > 32) {
        cJSON_Delete(root);
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"error\":\"ssid\"}");
    }
    const char *password = (cJSON_IsString(pass) && pass->valuestring != NULL) ? pass->valuestring : "";
    if (strlen(password) > 64) {
        cJSON_Delete(root);
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"error\":\"password\"}");
    }
    /* Fields other than ssid and password (older callers sent more) are
     * ignored. */
    esp_err_t err = save_nvs_sta(ssid->valuestring, password);
    cJSON_Delete(root);
    if (err != ESP_OK) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"error\":\"nvs\"}");
    }
    httpd_resp_set_type(req, "application/json");
    esp_err_t sent = httpd_resp_sendstr(req, "{\"status\":\"saved\"}");
    ESP_LOGI(TAG, "credentials stored, restarting");
    vTaskDelay(pdMS_TO_TICKS(500));
    audio_pipeline_prepare_restart();
    esp_restart();
    return sent;
}

static esp_err_t portal_get(httpd_req_t *req)
{
    /* Never hold the HTTP task on a radio scan. Start one in the
     * background (APSTA) and let the page refresh itself while it runs. */
    char query[24];
    bool rescan = httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
                  strstr(query, "rescan") != NULL;
    wifi_scan_state_t scan = wifi_mgr_scan_state();
    esp_err_t scan_err = ESP_OK;
    if (rescan || scan == WIFI_SCAN_IDLE || scan == WIFI_SCAN_FAILED) {
        scan_err = wifi_mgr_scan_start();
        scan = wifi_mgr_scan_state();
    }
    bool scanning = scan == WIFI_SCAN_RUNNING;
    const int cap = 6144;
    char *page = malloc((size_t)cap);
    if (page == NULL) {
        return httpd_resp_send_500(req);
    }
    int used = snprintf(page, (size_t)cap,
                        "<!doctype html><meta name=viewport content=\"width=device-width,initial-scale=1\">%s"
                        "<title>Groky</title><h1>Groky Wi-Fi</h1>"
                        "<p>Join a network. Enter the device setup proof.</p>"
                        "<form method=POST action=/provision>"
                        "<p>Proof<br><input name=pop type=password autocomplete=off></p>"
                        "<p>Networks<br><select name=pick><option value=\"\">Type a name below</option>",
                        scanning ? "<meta http-equiv=refresh content=2>" : "");
    int count = scanning ? 0 : wifi_mgr_scan_count();
    for (int i = 0; i < count && used > 0 && used < cap - 800; i++) {
        char ssid[33];
        char esc[200];
        int rssi = 0;
        if (!wifi_mgr_scan_ap(i, ssid, sizeof(ssid), &rssi, NULL)) {
            break;
        }
        url_form_html_escape(ssid, esc, sizeof(esc));
        used += snprintf(page + used, (size_t)(cap - used), "<option value=\"%s\">%s (%d)</option>", esc, esc, rssi);
    }
    if (used > 0 && used < cap - 600) {
        used += snprintf(page + used, (size_t)(cap - used),
                         "</select></p><p>Network name<br><input name=ssid maxlength=32></p>"
                         "<p>Password<br><input name=password type=password maxlength=64></p>"
                         "<p><button>Join</button></p></form>");
    }
    if (used > 0 && used < cap - 200) {
        const char *tail = scanning ? "<p>Scanning for networks. This page refreshes.</p>"
                         : (scan_err != ESP_OK || scan == WIFI_SCAN_FAILED)
                             ? "<p>Scan failed. Type the network name. <a href=\"/?rescan=1\">Scan again</a></p>"
                             : "<p><a href=\"/?rescan=1\">Scan again</a></p>";
        snprintf(page + used, (size_t)(cap - used), "%s", tail);
    }
    httpd_resp_set_type(req, "text/html");
    esp_err_t sent = httpd_resp_sendstr(req, page);
    free(page);
    return sent;
}

static esp_err_t portal_redirect(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    return httpd_resp_send(req, NULL, 0);
}

static void dns_task(void *arg)
{
    (void)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGW(TAG, "captive DNS socket failed");
        vTaskDeleteWithCaps(NULL);
        return;
    }
    struct sockaddr_in local = {
        .sin_family = AF_INET,
        .sin_port = htons(53),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(sock, (struct sockaddr *)&local, sizeof(local)) != 0) {
        ESP_LOGW(TAG, "captive DNS bind failed");
        close(sock);
        vTaskDeleteWithCaps(NULL);
        return;
    }
    ESP_LOGI(TAG, "captive DNS answers 192.168.4.1");
    uint8_t buf[512];
    while (true) {
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        int n = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr *)&from, &from_len);
        if (n < 12 || n > 480) {
            continue;
        }
        if ((buf[2] & 0x80) != 0) {
            continue;
        }
        int off = 12;
        while (off < n && buf[off] != 0) {
            int step = buf[off];
            if (off + 1 + step >= n) {
                off = n;
                break;
            }
            off += 1 + step;
        }
        off++;
        if (off + 2 > n) {
            continue;
        }
        uint16_t qtype = ((uint16_t)buf[off] << 8) | buf[off + 1];
        if (qtype != 1) {
            continue;
        }
        buf[2] = 0x81;
        buf[3] = 0x80;
        buf[6] = 0;
        buf[7] = 1;
        buf[n++] = 0xC0;
        buf[n++] = 0x0C;
        buf[n++] = 0x00;
        buf[n++] = 0x01;
        buf[n++] = 0x00;
        buf[n++] = 0x01;
        buf[n++] = 0x00;
        buf[n++] = 0x00;
        buf[n++] = 0x00;
        buf[n++] = 60;
        buf[n++] = 0x00;
        buf[n++] = 0x04;
        buf[n++] = 192;
        buf[n++] = 168;
        buf[n++] = 4;
        buf[n++] = 1;
        sendto(sock, buf, (size_t)n, 0, (struct sockaddr *)&from, from_len);
    }
}

static void start_softap_provisioning(void)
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
    s_autoconnect = false;
    /* APSTA so a phone can stay associated while the station side scans. */
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    wifi_config_t sta = {0};
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
    ESP_ERROR_CHECK(esp_wifi_start());
    s_wifi_started = true;

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = CONFIG_GROKY_HTTP_PORT;
    config.stack_size = 8192;
    config.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    config.max_uri_handlers = 16;
    if (httpd_start(&s_prov_httpd, &config) != ESP_OK) {
        s_prov_httpd = NULL;
        ESP_LOGE(TAG, "provisioning HTTP server failed");
        return;
    }
    const httpd_uri_t portal = {.uri = "/", .method = HTTP_GET, .handler = portal_get};
    const httpd_uri_t provision = {.uri = "/provision", .method = HTTP_POST, .handler = provision_post};
    httpd_register_uri_handler(s_prov_httpd, &portal);
    httpd_register_uri_handler(s_prov_httpd, &provision);
    static const char *redirects[] = {
        "/hotspot-detect.html", "/generate_204", "/gen_204", "/connecttest.txt",
        "/ncsi.txt", "/success.txt", "/canonical.html",
    };
    for (size_t i = 0; i < sizeof(redirects) / sizeof(redirects[0]); i++) {
        httpd_uri_t uri = {.uri = redirects[i], .method = HTTP_GET, .handler = portal_redirect};
        httpd_register_uri_handler(s_prov_httpd, &uri);
    }
    if (xTaskCreatePinnedToCoreWithCaps(dns_task, "dns", 4096, NULL, 3, NULL, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW(TAG, "captive DNS task failed");
    }
    ESP_LOGI(TAG, "provision via SoftAP %s at http://192.168.4.1/ (proof %s)", ssid,
             CONFIG_GROKY_WIFI_PROV_POP[0] != '\0' ? "required" : "unset");
    sounds_play("setup");
}

void wifi_mgr_join(const char *ssid, const char *password)
{
    if (ssid == NULL || ssid[0] == '\0') {
        return;
    }
    save_nvs_sta(ssid, password != NULL ? password : "");
    s_retry = 0;
    xEventGroupClearBits(s_wifi_events, WIFI_CONNECTED_BIT);
    apply_sta(ssid, password, "join");
}

wifi_join_state_t wifi_mgr_join_state(void)
{
    if (wifi_join_on_tick(&s_join, esp_timer_get_time() / 1000)) {
        s_autoconnect = false;
        ESP_LOGW(TAG, "join timed out");
    }
    return wifi_join_state(&s_join);
}

esp_err_t wifi_mgr_scan_start(void)
{
    return scan_start(false);
}

void wifi_mgr_scan_release(void)
{
    if (s_scan_busy) {
        return;
    }
    scan_hold_end();
}

wifi_scan_state_t wifi_mgr_scan_state(void)
{
    return s_scan_state;
}

int wifi_mgr_scan_count(void)
{
    int count = 0;
    if (s_mu != NULL) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
    }
    count = s_scan.count;
    if (s_mu != NULL) {
        xSemaphoreGive(s_mu);
    }
    return count;
}

bool wifi_mgr_scan_ap(int index, char *ssid, size_t ssid_len, int *rssi, int *authmode)
{
    wifi_scan_item_t item;
    if (ssid == NULL || ssid_len == 0) {
        return false;
    }
    bool ok = false;
    if (s_mu != NULL) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
    }
    if (wifi_scan_list_get(&s_scan, index, &item)) {
        strncpy(ssid, item.ssid, ssid_len - 1);
        ssid[ssid_len - 1] = '\0';
        if (rssi != NULL) {
            *rssi = item.rssi;
        }
        if (authmode != NULL) {
            *authmode = item.authmode;
        }
        ok = true;
    }
    if (s_mu != NULL) {
        xSemaphoreGive(s_mu);
    }
    return ok;
}

bool wifi_mgr_connected(void)
{
    return s_wifi_events != NULL &&
           (xEventGroupGetBits(s_wifi_events) & WIFI_CONNECTED_BIT) != 0;
}

int wifi_mgr_rssi(void)
{
    wifi_ap_record_t ap;
    if (!wifi_mgr_connected() || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
        return 0;
    }
    return ap.rssi;
}

bool wifi_mgr_sta_ssid(char *ssid, size_t ssid_len)
{
    wifi_ap_record_t ap;
    size_t n = 0;
    if (ssid == NULL || ssid_len == 0) {
        return false;
    }
    ssid[0] = '\0';
    if (!wifi_mgr_connected() || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
        return false;
    }
    while (n < sizeof(ap.ssid) && n + 1 < ssid_len && ap.ssid[n] != 0) {
        ssid[n] = (char)ap.ssid[n];
        n++;
    }
    ssid[n] = '\0';
    return ssid[0] != '\0';
}

bool wifi_mgr_sta_ip(char *ip, size_t ip_len)
{
    esp_netif_ip_info_t info;
    esp_netif_t *netif;
    if (ip == NULL || ip_len == 0) {
        return false;
    }
    ip[0] = '\0';
    if (!wifi_mgr_connected()) {
        return false;
    }
    memset(&info, 0, sizeof(info));
    netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (netif == NULL || esp_netif_get_ip_info(netif, &info) != ESP_OK || info.ip.addr == 0) {
        return false;
    }
    snprintf(ip, ip_len, IPSTR, IP2STR(&info.ip));
    return ip[0] != '\0';
}

void wifi_mgr_start(void)
{
    s_mu = xSemaphoreCreateMutex();
    s_wifi_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    const esp_timer_create_args_t sdio_args = {
        .callback = sdio_recover_cb,
        .name = "sdio-re",
    };
    if (esp_timer_create(&sdio_args, &s_sdio_recover) != ESP_OK) {
        s_sdio_recover = NULL;
    }
    const esp_timer_create_args_t scan_args = {
        .callback = scan_watch_cb,
        .name = "wifi-scan",
    };
    if (esp_timer_create(&scan_args, &s_scan_watch) != ESP_OK) {
        s_scan_watch = NULL;
    }
    wifi_join_reset(&s_join);
    wifi_scan_list_reset(&s_scan);

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL));

    if (CONFIG_GROKY_WIFI_SSID[0] != '\0') {
        apply_sta(CONFIG_GROKY_WIFI_SSID, CONFIG_GROKY_WIFI_PASSWORD, "kconfig");
        return;
    }

    char ssid[33] = {0};
    char pass[65] = {0};
    if (load_nvs_sta(ssid, sizeof(ssid), pass, sizeof(pass))) {
        apply_sta(ssid, pass, "nvs");
        return;
    }

    /* wifi_prov_mgr is header-only on this target: ESP-IDF skips its
     * sources unless native or host Wi-Fi is enabled, and esp_wifi_remote
     * does not set those. SoftAP + POST /provision is the path that links. */
    start_softap_provisioning();
}

bool wifi_mgr_time_ready(void)
{
    return s_time_ready;
}

bool wifi_mgr_wait_time(uint32_t timeout_ms)
{
    TickType_t start = xTaskGetTickCount();
    if (s_time_ready) {
        return true;
    }
    while (!s_time_ready) {
        if ((xTaskGetTickCount() - start) > pdMS_TO_TICKS(timeout_ms)) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return true;
}
