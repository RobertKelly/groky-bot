#include "voice_warm_esp.h"
#include "voice_endpoint.h"

#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "esp_transport_ssl.h"
#include "esp_transport_ws.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "mbedtls/ssl.h"
#include "sdkconfig.h"

#include "dma_reserve.h"
#include "local_mode_esp.h"
#include "voice_timing.h"
#include "wifi_mgr.h"

static const char *TAG = "voice";

static voice_warm_dns_t s_dns;
static SemaphoreHandle_t s_mu;
static volatile bool s_timing;
static int64_t s_connect_us;
static bool s_tls_resumed;
static bool s_dns_logged;
static bool s_tcp_logged;
static bool s_tls_logged;
static int64_t s_tls_t0;
static bool s_tls_started;
static esp_transport_handle_t s_ssl;
static esp_transport_handle_t s_wss;
static esp_transport_handle_t s_warm_ssl;
static bool s_ws_ticket;
static voice_warm_session_t s_session;
static bool s_mu_held;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void lock(void)
{
    if (s_mu != NULL) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
    }
}

static void unlock(void)
{
    if (s_mu != NULL) {
        xSemaphoreGive(s_mu);
    }
}

static void ensure_transport(void)
{
    if (s_wss != NULL) {
        return;
    }
    s_ssl = esp_transport_ssl_init();
    if (s_ssl == NULL) {
        return;
    }
    esp_transport_ssl_crt_bundle_attach(s_ssl, esp_crt_bundle_attach);
    s_wss = esp_transport_ws_init(s_ssl);
    esp_transport_set_default_port(s_ssl, VOICE_WS_PORT);
    esp_transport_set_default_port(s_wss, VOICE_WS_PORT);
}

static void ensure_warm_transport(void)
{
    if (s_warm_ssl != NULL) {
        return;
    }
    s_warm_ssl = esp_transport_ssl_init();
    if (s_warm_ssl == NULL) {
        return;
    }
    esp_transport_ssl_crt_bundle_attach(s_warm_ssl, esp_crt_bundle_attach);
    esp_transport_set_default_port(s_warm_ssl, VOICE_WS_PORT);
}

void voice_warm_esp_transport_lock(void)
{
    lock();
    s_mu_held = true;
    voice_warm_session_lock(&s_session);
}

void voice_warm_esp_transport_unlock(void)
{
    voice_warm_session_unlock(&s_session);
    if (s_mu_held) {
        s_mu_held = false;
        unlock();
    }
}

void voice_warm_esp_transport_release(void)
{
    if (s_mu_held) {
        s_mu_held = false;
        unlock();
    }
}

void voice_warm_esp_note_connect_begin(void)
{
    s_connect_us = esp_timer_get_time();
    s_tls_resumed = s_ws_ticket;
    s_dns_logged = false;
    s_tcp_logged = false;
    s_tls_logged = false;
    s_tls_started = false;
    s_timing = true;
}

void voice_warm_esp_note_connect_end(void)
{
    s_timing = false;
}

int64_t voice_warm_esp_connect_origin_us(void)
{
    return s_connect_us;
}

void voice_warm_esp_log_token(int64_t took_ms, bool cached)
{
    ESP_LOGI(TAG, "voice: connect token %lld ms cached %d", (long long)took_ms, cached ? 1 : 0);
    voice_timing_note_connect((int)took_ms, -1, -1, -1, -1, -1, -1, -1);
}

void voice_warm_esp_resolve(void)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(VOICE_WARM_HOST, "443", &hints, &res) == 0 && res != NULL) {
        struct sockaddr_in *in = (struct sockaddr_in *)res->ai_addr;
        if (in != NULL) {
            lock();
            (void)voice_warm_dns_store(&s_dns, VOICE_WARM_HOST, in->sin_addr.s_addr, now_ms(), VOICE_WARM_DNS_TTL_MS);
            unlock();
        }
        freeaddrinfo(res);
    }
}

void voice_warm_esp_ws_bind(esp_transport_handle_t ssl)
{
    (void)ssl;
    ensure_transport();
}

esp_transport_handle_t voice_warm_esp_ws_transport(void)
{
    ensure_transport();
    return s_wss;
}

void voice_warm_esp_ws_prepare(const char *path, const char *headers)
{
    ensure_transport();
    if (s_wss == NULL) {
        return;
    }
    if (path != NULL) {
        esp_transport_ws_set_path(s_wss, path);
    }
    if (headers != NULL) {
        (void)esp_transport_ws_set_headers(s_wss, headers);
    }
    {
        esp_transport_ws_config_t cfg = {
            .ws_path = path,
            .headers = headers,
            .propagate_control_frames = true,
        };
        (void)esp_transport_ws_set_config(s_wss, &cfg);
    }
}

void voice_warm_esp_ws_use_ticket(void)
{
#ifdef CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS
    ensure_transport();
    if (s_ssl != NULL && s_ws_ticket) {
        (void)esp_transport_ssl_session_ticket_operation(s_ssl, ESP_TRANSPORT_SESSION_TICKET_USE);
        s_tls_resumed = true;
    }
#endif
}

void voice_warm_esp_ws_save_ticket(void)
{
#ifdef CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS
    if (s_ssl != NULL &&
        esp_transport_ssl_session_ticket_operation(s_ssl, ESP_TRANSPORT_SESSION_TICKET_SAVE) == ESP_OK) {
        s_ws_ticket = true;
    }
#endif
}

bool voice_warm_esp_tls_resumed(void)
{
    return s_tls_resumed;
}

void voice_warm_esp_log_ws(int64_t took_ms)
{
    ESP_LOGI(TAG, "voice: connect ws %lld ms", (long long)took_ms);
    voice_timing_note_connect(-1, -1, -1, -1, s_tls_resumed ? 1 : 0, (int)took_ms, -1, -1);
}

void voice_warm_esp_log_update(int64_t took_ms)
{
    ESP_LOGI(TAG, "voice: connect session.update sent %lld ms", (long long)took_ms);
    voice_timing_note_connect(-1, -1, -1, -1, -1, -1, (int)took_ms, -1);
}

void voice_warm_esp_log_ready(int64_t took_ms)
{
    ESP_LOGI(TAG, "voice: connect session.updated %lld ms", (long long)took_ms);
    voice_timing_note_connect(-1, -1, -1, -1, -1, -1, -1, (int)took_ms);
}

int __real_lwip_getaddrinfo(const char *nodename, const char *servname, const struct addrinfo *hints,
                            struct addrinfo **res);
int __real_lwip_connect(int s, const struct sockaddr *name, socklen_t namelen);
int __real_mbedtls_ssl_handshake(mbedtls_ssl_context *ssl);

int __wrap_lwip_getaddrinfo(const char *nodename, const char *servname, const struct addrinfo *hints,
                            struct addrinfo **res)
{
    int64_t t0 = esp_timer_get_time();
    int rc = __real_lwip_getaddrinfo(nodename, servname, hints, res);
    if (s_timing && !s_dns_logged && nodename != NULL && strcmp(nodename, VOICE_WARM_HOST) == 0) {
        bool hit = false;
        lock();
        hit = voice_warm_dns_lookup(&s_dns, VOICE_WARM_HOST, now_ms(), NULL);
        unlock();
        ESP_LOGI(TAG, "voice: connect dns %lld ms cached %d", (long long)((esp_timer_get_time() - t0) / 1000),
                 hit ? 1 : 0);
        voice_timing_note_connect(-1, (int)((esp_timer_get_time() - t0) / 1000), -1, -1, -1, -1, -1, -1);
        s_dns_logged = true;
        if (rc == 0 && res != NULL && *res != NULL && (*res)->ai_addr != NULL) {
            struct sockaddr_in *in = (struct sockaddr_in *)(*res)->ai_addr;
            lock();
            (void)voice_warm_dns_store(&s_dns, VOICE_WARM_HOST, in->sin_addr.s_addr, now_ms(), VOICE_WARM_DNS_TTL_MS);
            unlock();
        }
    }
    return rc;
}

int __wrap_lwip_connect(int s, const struct sockaddr *name, socklen_t namelen)
{
    int64_t t0 = esp_timer_get_time();
    int rc = __real_lwip_connect(s, name, namelen);
    if (s_timing && !s_tcp_logged) {
        ESP_LOGI(TAG, "voice: connect tcp %lld ms", (long long)((esp_timer_get_time() - t0) / 1000));
        voice_timing_note_connect(-1, -1, (int)((esp_timer_get_time() - t0) / 1000), -1, -1, -1, -1, -1);
        s_tcp_logged = true;
    }
    return rc;
}

int __wrap_mbedtls_ssl_handshake(mbedtls_ssl_context *ssl)
{
    int rc;
    if (s_timing && !s_tls_logged && !s_tls_started) {
        s_tls_t0 = esp_timer_get_time();
        s_tls_started = true;
    }
    dma_reserve_tls_release();
    rc = __real_mbedtls_ssl_handshake(ssl);
    dma_reserve_tls_reclaim();
    if (s_timing && !s_tls_logged && rc == 0) {
        ESP_LOGI(TAG, "voice: connect tls %lld ms resumed %d",
                 (long long)((esp_timer_get_time() - s_tls_t0) / 1000), s_tls_resumed ? 1 : 0);
        voice_timing_note_connect(-1, -1, -1, (int)((esp_timer_get_time() - s_tls_t0) / 1000),
                                  s_tls_resumed ? 1 : 0, -1, -1, -1);
        s_tls_logged = true;
    }
    return rc;
}

static void warm_tls_ticket(void)
{
    lock();
    if (!voice_warm_refresh_allowed(&s_session)) {
        unlock();
        return;
    }
    ensure_warm_transport();
    if (s_warm_ssl == NULL) {
        unlock();
        return;
    }
#ifdef CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS
    if (s_ws_ticket) {
        (void)esp_transport_ssl_session_ticket_operation(s_warm_ssl, ESP_TRANSPORT_SESSION_TICKET_USE);
    }
#endif
    if (esp_transport_connect(s_warm_ssl, VOICE_WARM_HOST, VOICE_WS_PORT, 8000) == 0) {
#ifdef CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS
        if (esp_transport_ssl_session_ticket_operation(s_warm_ssl, ESP_TRANSPORT_SESSION_TICKET_SAVE) == ESP_OK) {
            s_ws_ticket = true;
        }
#endif
        (void)esp_transport_close(s_warm_ssl);
    }
    unlock();
}

static void refresh_live_ticket(void)
{
    lock();
    if (!voice_warm_refresh_allowed(&s_session)) {
        unlock();
        return;
    }
    ensure_transport();
    if (s_ssl == NULL) {
        unlock();
        return;
    }
    voice_warm_esp_ws_use_ticket();
    if (esp_transport_connect(s_ssl, VOICE_WARM_HOST, VOICE_WS_PORT, 8000) == 0) {
        voice_warm_esp_ws_save_ticket();
        (void)esp_transport_close(s_ssl);
    }
    unlock();
}

static void warm_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (wifi_mgr_connected() && local_mode_xai_key_set()) {
            voice_warm_esp_resolve();
            voice_client_prefetch_token();
            if (voice_warm_refresh_allowed(&s_session)) {
                warm_tls_ticket();
                refresh_live_ticket();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(VOICE_WARM_DNS_TTL_MS - VOICE_WARM_DNS_REFRESH_MS));
    }
}

void voice_warm_esp_start(void)
{
    if (s_mu != NULL) {
        return;
    }
    s_mu = xSemaphoreCreateMutex();
    voice_warm_dns_init(&s_dns);
    voice_warm_session_reset(&s_session);
    (void)xTaskCreatePinnedToCoreWithCaps(warm_task, "voice_warm", 8192, NULL, 3, NULL, tskNO_AFFINITY,
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
