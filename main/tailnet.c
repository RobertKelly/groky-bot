#include "tailnet.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "dma_budget.h"
#include "dma_reserve.h"
#include "groky.h"
#include "microlink.h"
#include "tailnet_retry.h"
#include "tailnet_ui.h"
#include "ui_eyes.h"
#include "wifi_mgr.h"

/* Tailnet on MicroLink (components/microlink, MIT). See
 * docs/TAILNET.md. The voice socket does not depend on this file:
 * if MicroLink cannot start, the tailnet just stays "off" (Grok Bot asks
 * then fail with a short line). */

static const char *TAG = "tailnet";

#define TAILNET_DEVICE_NAME "groky"
#define TAILNET_POLL_MS 500
/* Let MicroLink's tasks allocate their sockets and buffers before the
 * post-start DMA headroom check. */
#define TAILNET_SETTLE_MS 2000

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
/* In PSRAM (it holds the login URL and the DNS name, about 600 bytes), made
 * once by tailnet_start() before any task writes it. NULL before that, or
 * if PSRAM is short: the tailnet then reads as off with s_off_note. */
static tailnet_snapshot_t *s_snap;
static const char *s_off_note = "";

static void copy_note(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    if (dst == NULL || cap == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void set_off(const char *note)
{
    taskENTER_CRITICAL(&s_mux);
    s_off_note = note != NULL ? note : "";
    if (s_snap != NULL) {
        s_snap->phase = TAILNET_OFF;
        s_snap->ip = 0;
        s_snap->url[0] = '\0';
        s_snap->dns_name[0] = '\0';
        copy_note(s_snap->note, sizeof(s_snap->note), s_off_note);
    }
    taskEXIT_CRITICAL(&s_mux);
}

void tailnet_snapshot(tailnet_snapshot_t *out)
{
    if (out == NULL) {
        return;
    }
    taskENTER_CRITICAL(&s_mux);
    if (s_snap != NULL) {
        *out = *s_snap;
    } else {
        out->phase = TAILNET_OFF;
        out->ip = 0;
        out->url[0] = '\0';
        out->dns_name[0] = '\0';
        copy_note(out->note, sizeof(out->note), s_off_note);
    }
    taskEXIT_CRITICAL(&s_mux);
}

#if CONFIG_GROKY_TAILNET

static microlink_t *volatile s_ml;
static volatile bool s_starting;
static bool s_keep_started;
static bool s_monitor_started;
static tailnet_retry_t s_retry;
static volatile bool s_retry_reset;

static tailnet_phase_t phase_of(microlink_state_t state)
{
    switch (state) {
    case ML_STATE_IDLE:
    case ML_STATE_WIFI_WAIT:
    case ML_STATE_CONNECTING:
        return TAILNET_STARTING;
    case ML_STATE_REGISTERING:
        return TAILNET_REGISTERING;
    case ML_STATE_NEEDS_LOGIN:
        return TAILNET_NEEDS_LOGIN;
    case ML_STATE_CONNECTED:
        return TAILNET_CONNECTED;
    case ML_STATE_RECONNECTING:
        return TAILNET_RECONNECTING;
    case ML_STATE_AUTH_FAILED:
        return TAILNET_AUTH_FAILED;
    case ML_STATE_ERROR:
    default:
        return TAILNET_ERROR;
    }
}

/* Polls MicroLink, so no work runs on its coord task (the state callback
 * fires there, and not for every state). Touches no flash, so its stack
 * can live in PSRAM. */
static void monitor_task(void *arg)
{
    (void)arg;
    microlink_state_t last_state = (microlink_state_t)-1;
    uint32_t last_ip = 0;
    char url[TAILNET_URL_MAX];
    char last_url[TAILNET_URL_MAX] = "";
    char name[TAILNET_DNS_NAME_MAX];
    char last_name[TAILNET_DNS_NAME_MAX] = "";
    for (;;) {
        microlink_state_t state = microlink_get_state(s_ml);
        tailnet_phase_t phase = phase_of(state);
        uint32_t ip = state == ML_STATE_CONNECTED ? microlink_get_vpn_ip(s_ml) : 0;
        /* The MagicDNS name (Node.Name, checked by MicroLink), used for the
         * Grok Bot callback URL. Only while connected; "" if not known. */
        name[0] = '\0';
        if (ip != 0 && microlink_get_self_dns_name(s_ml, name, sizeof(name)) != ESP_OK) {
            name[0] = '\0';
        }
        url[0] = '\0';
        if (phase == TAILNET_NEEDS_LOGIN &&
            (microlink_get_auth_url(s_ml, url, sizeof(url)) != ESP_OK || !tailnet_url_ok(url))) {
            url[0] = '\0';
        }

        if (state != last_state || ip != last_ip) {
            char ips[16];
            tailnet_ip_str(ip, ips, sizeof(ips));
            ESP_LOGI(TAG, "state %s (%d)%s%s", tailnet_phase_name(phase), (int)state,
                     ip != 0 ? " ip " : "", ip != 0 ? ips : "");
            groky_log_heap("microlink state");
            last_state = state;
            last_ip = ip;
        }
        /* The login link is not a secret worth hiding from the serial
         * console of the device it adds; it is logged only while pending. */
        if (url[0] != '\0' && strcmp(url, last_url) != 0) {
            ESP_LOGW(TAG, "Tailscale login needed. Open %s (or scan the QR on the screen, "
                          "or GET /tailscale from the LAN)", url);
        } else if (url[0] == '\0' && last_url[0] != '\0') {
            ESP_LOGI(TAG, "login no longer pending");
        }
        snprintf(last_url, sizeof(last_url), "%s", url);
        /* A hostname, not a secret: logged once when it is learned or
         * changes, so the callback URL can be checked from the console. */
        if (name[0] != '\0' && strcmp(name, last_name) != 0) {
            ESP_LOGI(TAG, "tailnet name %s", name);
        }
        snprintf(last_name, sizeof(last_name), "%s", name);

        taskENTER_CRITICAL(&s_mux);
        s_snap->phase = phase;
        s_snap->ip = ip;
        memcpy(s_snap->url, url, sizeof(s_snap->url));
        memcpy(s_snap->dns_name, name, sizeof(s_snap->dns_name));
        s_snap->note[0] = '\0';
        taskEXIT_CRITICAL(&s_mux);

        vTaskDelay(pdMS_TO_TICKS(TAILNET_POLL_MS));
    }
}

/* MicroLink reads and writes NVS (node keys) in init, so this runs on an
 * internal-RAM stack; it exits once MicroLink is up. */
static void start_done(void)
{
    s_starting = false;
}

static void start_task(void *arg)
{
    (void)arg;
    size_t free_int;
    size_t largest_int;
    dma_reserve_ml_release();
    free_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    largest_int = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    ESP_LOGI(TAG, "start attempt %d: wifi %d", s_retry.attempts, wifi_mgr_connected() ? 1 : 0);
    groky_log_heap("microlink before start");
    if (!tailnet_mem_can_start(free_int, largest_int)) {
        ESP_LOGE(TAG, "not starting MicroLink: internal free %u largest %u (need %u / %u)",
                 (unsigned)free_int, (unsigned)largest_int, (unsigned)TAILNET_START_MIN_FREE,
                 (unsigned)TAILNET_START_MIN_LARGEST);
        set_off("Not started: low memory.");
        tailnet_retry_note_fail(&s_retry);
        dma_reserve_ml_reclaim();
        start_done();
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "memory ok: internal free %u largest %u", (unsigned)free_int, (unsigned)largest_int);

    /* Interactive login only: no auth key is compiled in, stored or asked
     * for. MicroLink forces DERP on; STUN and DISCO allow direct paths. */
    const microlink_config_t cfg = {
        .auth_key = NULL,
        .device_name = TAILNET_DEVICE_NAME,
        .enable_derp = true,
        .enable_stun = true,
        .enable_disco = true,
        .max_peers = 0,          /* CONFIG_ML_MAX_PEERS */
        .wifi_tx_power_dbm = 0,  /* leave the radio alone */
    };
    s_ml = microlink_init(&cfg);
    if (s_ml == NULL) {
        ESP_LOGE(TAG, "microlink_init failed; tailnet off, everything else carries on");
        groky_log_heap("microlink init failed");
        set_off("Not started: init failed.");
        tailnet_retry_note_fail(&s_retry);
        dma_reserve_ml_reclaim();
        start_done();
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "init ok");
    esp_err_t err = microlink_start(s_ml);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "microlink_start: %s; tailnet off, everything else carries on", esp_err_to_name(err));
        microlink_destroy(s_ml);
        s_ml = NULL;
        groky_log_heap("microlink start failed");
        set_off("Not started: start failed.");
        tailnet_retry_note_fail(&s_retry);
        dma_reserve_ml_reclaim();
        start_done();
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "start ok");
    vTaskDelay(pdMS_TO_TICKS(TAILNET_SETTLE_MS));
    groky_log_heap("microlink started");

    unsigned dma_largest = (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    unsigned headroom = dma_tls_headroom(dma_largest, dma_reserve_tls_held());
    microlink_state_t ml_state = microlink_get_state(s_ml);
    int registered = ml_state == ML_STATE_REGISTERING || ml_state == ML_STATE_NEEDS_LOGIN ||
                     ml_state == ML_STATE_CONNECTED || ml_state == ML_STATE_RECONNECTING;
    groky_mem_report("microlink started");
    if (!dma_tailnet_keep(headroom, registered)) {
        ESP_LOGE(TAG, "dma headroom %u under %u with MicroLink up; stopping the tailnet to keep TLS headroom",
                 headroom, GROKY_DMA_TLS_MIN);
        microlink_destroy(s_ml);
        s_ml = NULL;
        vTaskDelay(pdMS_TO_TICKS(100));
        dma_reserve_ml_reclaim();
        groky_log_heap("microlink stopped");
        set_off("Stopped: not enough DMA memory left for voice.");
        tailnet_retry_note_fail(&s_retry);
        start_done();
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "dma ok: largest %u headroom %u", dma_largest, headroom);

    if (!s_monitor_started) {
        if (xTaskCreatePinnedToCoreWithCaps(monitor_task, "tailnet_mon", 4096, NULL, 2, NULL, tskNO_AFFINITY,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            ESP_LOGE(TAG, "monitor task failed; MicroLink keeps running without status");
        } else {
            s_monitor_started = true;
            ESP_LOGI(TAG, "monitor started");
        }
    }
    /* The QR needs LVGL; the display comes up in parallel with Wi-Fi. */
    ui_eyes_wait_ready(30000);
    tailnet_ui_start();
    start_done();
    vTaskDelete(NULL);
}

static void keep_task(void *arg)
{
    tailnet_snapshot_t snap;
    int64_t last_stage_ms = 0;
    bool logged_give_up = false;
    (void)arg;
    for (;;) {
        int64_t now_ms = esp_timer_get_time() / 1000;
        if (s_retry_reset) {
            s_retry_reset = false;
            tailnet_retry_reset(&s_retry);
            logged_give_up = false;
            ESP_LOGI(TAG, "retry counter reset");
        }
        tailnet_snapshot(&snap);
        tailnet_ui_start();
        if (snap.phase == TAILNET_CONNECTED && snap.ip != 0) {
            tailnet_retry_note_up(&s_retry);
            logged_give_up = false;
        } else if (tailnet_retry_stage_log_due(last_stage_ms, now_ms)) {
            ESP_LOGW(TAG, "stage %s ip %u wifi %d starting %d running %d attempts %d gave_up %d note %s",
                     tailnet_phase_name(snap.phase), (unsigned)snap.ip, wifi_mgr_connected() ? 1 : 0,
                     s_starting ? 1 : 0, s_ml != NULL ? 1 : 0, s_retry.attempts, s_retry.gave_up ? 1 : 0,
                     snap.note[0] != '\0' ? snap.note : "-");
            last_stage_ms = now_ms;
        }
        if (s_retry.gave_up && !logged_give_up) {
            ESP_LOGE(TAG, "gave up after %d start attempts; tailnet stays off until retry or Wi-Fi change",
                     s_retry.attempts);
            logged_give_up = true;
        }
        if (!s_starting && s_ml == NULL && s_retry.attempts > 0 && !s_retry.gave_up && snap.phase == TAILNET_OFF) {
            tailnet_retry_note_fail(&s_retry);
        }
        if (tailnet_retry_due(&s_retry, now_ms) && tailnet_retry_can_attempt(&s_retry) &&
            tailnet_retry_should_start(snap.phase, wifi_mgr_connected(), s_starting, s_ml != NULL, s_retry.gave_up)) {
            ESP_LOGW(TAG, "retrying start after %s (%s)", tailnet_phase_name(snap.phase),
                     snap.note[0] != '\0' ? snap.note : "no client");
            tailnet_start();
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

static void keep_start(void)
{
    if (s_keep_started) {
        return;
    }
    s_keep_started = true;
    if (xTaskCreatePinnedToCoreWithCaps(keep_task, "tailnet_keep", 4096, NULL, 2, NULL, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        s_keep_started = false;
        ESP_LOGE(TAG, "retry task failed; tailnet will not retry a failed start");
    } else {
        ESP_LOGI(TAG, "retry task started");
    }
}

#endif /* CONFIG_GROKY_TAILNET */

uint32_t tailnet_resolve(const char *name)
{
#if CONFIG_GROKY_TAILNET
    if (s_ml == NULL || name == NULL || name[0] == '\0' || microlink_get_state(s_ml) != ML_STATE_CONNECTED) {
        return 0;
    }
    uint32_t ip = microlink_resolve(s_ml, name);
    return tailnet_ipv4_is_tailnet(ip) ? ip : 0;
#else
    (void)name;
    return 0;
#endif
}

void tailnet_start(void)
{
#if CONFIG_GROKY_TAILNET
    if (s_starting || s_ml != NULL) {
        keep_start();
        return;
    }
    if (s_retry.gave_up || !tailnet_retry_can_attempt(&s_retry)) {
        keep_start();
        return;
    }
    if (s_snap == NULL) {
        s_snap = heap_caps_calloc(1, sizeof(*s_snap), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (s_snap == NULL) {
        ESP_LOGE(TAG, "no PSRAM for the tailnet status; tailnet off");
        set_off("Not started: low memory.");
        tailnet_retry_note_attempt(&s_retry, esp_timer_get_time() / 1000);
        tailnet_retry_note_fail(&s_retry);
        keep_start();
        return;
    }
    set_off("");
    taskENTER_CRITICAL(&s_mux);
    s_snap->phase = TAILNET_STARTING;
    taskEXIT_CRITICAL(&s_mux);
    s_starting = true;
    tailnet_retry_note_attempt(&s_retry, esp_timer_get_time() / 1000);
    ESP_LOGI(TAG, "start attempt %d of %d", s_retry.attempts, TAILNET_RETRY_MAX_ATTEMPTS);
    if (xTaskCreate(start_task, "tailnet", 6144, NULL, 2, NULL) != pdPASS) {
        ESP_LOGE(TAG, "start task failed; tailnet off");
        set_off("Not started: no task.");
        s_starting = false;
        tailnet_retry_note_fail(&s_retry);
    }
    keep_start();
#else
    set_off("Disabled in this build.");
#endif
}

void tailnet_retry_now(void)
{
#if CONFIG_GROKY_TAILNET
    ESP_LOGI(TAG, "manual retry requested");
    s_retry_reset = true;
    if (s_ml == NULL && !s_starting) {
        tailnet_retry_reset(&s_retry);
        s_retry_reset = false;
        tailnet_start();
    } else {
        keep_start();
    }
#endif
}

void tailnet_on_wifi(void)
{
#if CONFIG_GROKY_TAILNET
    ESP_LOGI(TAG, "wifi up: reset tailnet start retries");
    s_retry_reset = true;
    keep_start();
    if (s_ml == NULL && !s_starting) {
        tailnet_retry_reset(&s_retry);
        s_retry_reset = false;
        tailnet_start();
    }
#endif
}

bool tailnet_gave_up(void)
{
#if CONFIG_GROKY_TAILNET
    return s_retry.gave_up;
#else
    return false;
#endif
}

int tailnet_start_attempts(void)
{
#if CONFIG_GROKY_TAILNET
    return s_retry.attempts;
#else
    return 0;
#endif
}

const char *tailnet_link_status(void)
{
    tailnet_snapshot_t snap;
    tailnet_snapshot(&snap);
    return tailnet_link_name(tailnet_link_of(snap.phase == TAILNET_CONNECTED && snap.ip != 0, tailnet_gave_up()));
}
