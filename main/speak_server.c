#include "speak_server.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include <errno.h>
#include "freertos/FreeRTOS.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "audio_pipeline.h"
#include "groky.h"
#include "dma_budget.h"
#include "dma_reserve.h"
#include "key_setup.h"
#include "key_store.h"
#include "local_mode.h"
#include "local_mode_esp.h"
#include "local_notes_esp.h"
#include "face.h"
#include "face_render.h"
#include "face_cue.h"
#include "face_overlay.h"
#include "grokbot_turns.h"
#include "grokbot_voice.h"
#include "groky.h"
#include "ota_health_esp.h"
#include "ota_policy.h"
#include "health_json.h"
#include "voice_timing.h"
#include "reset_reason.h"
#include "ota_stage.h"
#include "ota_update.h"
#include "settings_ui.h"
#include "version_json.h"
#include "voice_client.h"
#include "groky_alerts.h"
#include "tailnet.h"
#include "tz_setting_esp.h"
#include "bot_store.h"

static const char *TAG = "http";

static bool token_ok(httpd_req_t *req)
{
    const char *want = CONFIG_GROKY_SPEAK_TOKEN;
    if (want[0] == '\0') {
        return false;
    }
    char got[128];
    if (httpd_req_get_hdr_value_str(req, GROKY_SPEAK_HEADER, got, sizeof(got)) != ESP_OK) {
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

static esp_err_t send_json(httpd_req_t *req, const char *status, const char *body)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

static bool admin_auth_ok(httpd_req_t *req, const char *what);
static esp_err_t speak_kind(httpd_req_t *req, const cJSON *root, gb_kind_t kind, const char *text);
static gb_kind_t body_kind(const cJSON *root);
static void apply_cue(const cJSON *root);

static esp_err_t health_get(httpd_req_t *req)
{
    char *body = heap_caps_malloc(HEALTH_JSON_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    voice_timing_snap_t timing;
    audio_playback_stats_t play;
    health_voice_t voice;
    esp_err_t err;
    if (body == NULL) {
        return send_json(req, "500 Internal Server Error", "{\"ok\":false}");
    }
    voice_timing_snapshot(&timing);
    audio_pipeline_playback_stats(&play);
    memset(&voice, 0, sizeof(voice));
    voice.trigger = timing.trigger[0] != '\0' ? timing.trigger : "none";
    voice.token_ms = timing.token_ms;
    voice.dns_ms = timing.dns_ms;
    voice.tcp_ms = timing.tcp_ms;
    voice.tls_ms = timing.tls_ms;
    voice.tls_resumed = timing.tls_resumed;
    voice.ws_ms = timing.ws_ms;
    voice.update_ms = timing.update_ms;
    voice.ready_ms = timing.ready_ms;
    voice.first_mic_ms = timing.first_mic_ms;
    voice.first_play_ms = timing.first_play_ms;
    voice.underruns = play.underruns;
    voice.ring_low_ms = play.low_samples * 1000u / GROKY_SAMPLE_RATE_HZ;
    voice.high_ms = play.high_samples * 1000u / GROKY_SAMPLE_RATE_HZ;
    voice.i2s_timeouts = play.i2s_timeouts;
    voice.i2s_fails = play.i2s_fails;
    face_render_stats(&voice.render_ms, &voice.face_fps);
    voice.face_inv = face_render_idle_inv(esp_timer_get_time() / 1000);
    voice.input_transport = voice_client_input_transport();
    voice.selected_bot = bot_store_selected_id();
    voice.last_session_error = voice_client_last_session_error();
    if (health_json(body, HEALTH_JSON_MAX, reset_reason_last(), reset_reason_uptime_s(), ota_health_last_rollback(),
                    tailnet_link_status(), tailnet_start_attempts(), ota_update_last_error(),
                    ota_update_stage_status(), &voice) < 0) {
        free(body);
        return send_json(req, "500 Internal Server Error", "{\"ok\":false}");
    }
    err = send_json(req, "200 OK", body);
    free(body);
    return err;
}

static esp_err_t read_body(httpd_req_t *req, char *buf, size_t cap, int *out_len)
{
    if (req->content_len <= 0 || (size_t)req->content_len >= cap) {
        return ESP_ERR_INVALID_SIZE;
    }
    int got = 0;
    int timeouts = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, buf + got, (size_t)(req->content_len - got));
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
    buf[got] = '\0';
    *out_len = got;
    return ESP_OK;
}

static esp_err_t config_get(httpd_req_t *req)
{
    if (!admin_auth_ok(req, "GET /config")) {
        return send_json(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }
    char body[96];
    snprintf(body, sizeof(body), "{\"voice\":\"%s\"}", voice_client_get_voice());
    return send_json(req, "200 OK", body);
}

static esp_err_t config_post(httpd_req_t *req)
{
    if (!admin_auth_ok(req, "POST /config")) {
        return send_json(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }
    if (req->content_len <= 0 || req->content_len > 512) {
        return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
    }
    char *raw = malloc((size_t)req->content_len + 1);
    if (raw == NULL) {
        return send_json(req, "500 Internal Server Error", "{\"error\":\"mem\"}");
    }
    int got = 0;
    int timeouts = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, raw + got, (size_t)(req->content_len - got));
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts > 10) {
                free(raw);
                return send_json(req, "408 Request Timeout", "{\"error\":\"timeout\"}");
            }
            continue;
        }
        timeouts = 0;
        if (n <= 0) {
            free(raw);
            return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
        }
        got += n;
    }
    raw[got] = '\0';
    cJSON *root = cJSON_Parse(raw);
    free(raw);
    /* "voice" is the only field; a body without a valid one is a 400. */
    const cJSON *voice = root == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(root, "voice");
    bool ok = cJSON_IsString(voice) && voice->valuestring != NULL && voice_client_set_voice(voice->valuestring);
    cJSON_Delete(root);
    if (!ok) {
        return send_json(req, "400 Bad Request", "{\"error\":\"voice\"}");
    }
    char resp[96];
    snprintf(resp, sizeof(resp), "{\"status\":\"saved\",\"voice\":\"%s\"}", voice_client_get_voice());
    return send_json(req, "200 OK", resp);
}

static esp_err_t show_post(httpd_req_t *req)
{
    if (!admin_auth_ok(req, "POST /show")) {
        return send_json(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }
    if (req->content_len <= 0 || req->content_len > 8192) {
        return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
    }
    char *body = malloc((size_t)req->content_len + 1);
    if (body == NULL) {
        return send_json(req, "500 Internal Server Error", "{\"error\":\"mem\"}");
    }
    int got = 0;
    int timeouts = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, body + got, (size_t)(req->content_len - got));
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts > 10) {
                free(body);
                return send_json(req, "408 Request Timeout", "{\"error\":\"timeout\"}");
            }
            continue;
        }
        timeouts = 0;
        if (n <= 0) {
            free(body);
            return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
        }
        got += n;
    }
    body[got] = '\0';
    cJSON *root = cJSON_Parse(body);
    const cJSON *type = root == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(root, "type");
    const char *kind = cJSON_IsString(type) && type->valuestring != NULL ? type->valuestring : "";
    if (face_cue_show_type(kind)) {
        const cJSON *cue = cJSON_GetObjectItemCaseSensitive(root, "cue");
        bool known = cJSON_IsString(cue) && face_cue_find(cue->valuestring) != NULL;
        if (known) {
            apply_cue(root);
        }
        cJSON_Delete(root);
        free(body);
        return known ? send_json(req, "202 Accepted", "{\"ok\":true}")
                     : send_json(req, "400 Bad Request", "{\"error\":\"cue\"}");
    }
    bool words = root != NULL && !face_overlay_allowed(kind);
    bool has_kind = kind[0] != '\0';
    cJSON_Delete(root);
    if (words) {
        free(body);
        ESP_LOGI(TAG, "POST /show %s refused: no words on the face", has_kind ? "frame" : "body");
        return send_json(req, "400 Bad Request", "{\"error\":\"no_words\"}");
    }
    bool ok = face_submit_show(body);
    free(body);
    if (!ok) {
        return send_json(req, "400 Bad Request", "{\"error\":\"show\"}");
    }
    return send_json(req, "202 Accepted", "{\"ok\":true}");
}

static esp_err_t speak_json(httpd_req_t *req)
{
    char body[1600];
    int len = 0;
    if (read_body(req, body, sizeof(body), &len) != ESP_OK) {
        return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
    }
    cJSON *root = cJSON_Parse(body);
    const cJSON *text = root == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(root, "text");
    if (!cJSON_IsString(text) || text->valuestring == NULL || text->valuestring[0] == '\0') {
        cJSON_Delete(root);
        return send_json(req, "400 Bad Request", "{\"error\":\"text\"}");
    }
    gb_kind_t kind = body_kind(root);
    if (kind != GB_KIND_ANSWER) {
        esp_err_t sent = speak_kind(req, root, kind, text->valuestring);
        cJSON_Delete(root);
        return sent;
    }
    /* {"text":"GROKY_SAY: ...","request_id":"..."}: the prefix stays in
     * the user turn so the session instructions read it verbatim.
     * request_id is optional and not used. */
    /* A named bot's optional colour / shape for this reply. */
    groky_alerts_bot_look_json(root);
    apply_cue(root);
    esp_err_t err = voice_client_submit_text(text->valuestring);
    cJSON_Delete(root);
    if (err != ESP_OK) {
        return send_json(req, "503 Service Unavailable", "{\"error\":\"voice_offline\"}");
    }
    return send_json(req, "202 Accepted", "{\"status\":\"queued\"}");
}

static esp_err_t speak_pcm(httpd_req_t *req)
{
    if (!audio_pipeline_ready()) {
        /* Drain the body so the connection can close cleanly. */
        char dump[512];
        int left = req->content_len;
        while (left > 0) {
            int n = httpd_req_recv(req, dump, sizeof(dump));
            if (n <= 0) {
                break;
            }
            left -= n;
        }
        return send_json(req, "503 Service Unavailable", "{\"error\":\"audio_offline\"}");
    }
    int16_t frame[512];
    int left = req->content_len;
    int leftover = 0;
    uint8_t odd = 0;
    int timeouts = 0;
    while (left > 0) {
        uint8_t raw[1024];
        int want = left > (int)sizeof(raw) ? (int)sizeof(raw) : left;
        int n = httpd_req_recv(req, (char *)raw, (size_t)want);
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
        left -= n;
        const uint8_t *p = raw;
        int remain = n;
        if (leftover) {
            uint8_t pair[2] = {odd, p[0]};
            (void)audio_pipeline_write((const int16_t *)pair, 1, 2000);
            p++;
            remain--;
            leftover = 0;
        }
        int samples = remain / 2;
        if (samples > 0) {
            memcpy(frame, p, (size_t)samples * sizeof(int16_t));
            /* frame is only 512 samples; write in slices */
            int off = 0;
            while (off < samples) {
                int chunk = samples - off;
                if (chunk > (int)(sizeof(frame) / sizeof(frame[0]))) {
                    chunk = (int)(sizeof(frame) / sizeof(frame[0]));
                }
                memcpy(frame, p + off * sizeof(int16_t), (size_t)chunk * sizeof(int16_t));
                (void)audio_pipeline_write(frame, (size_t)chunk, 2000);
                off += chunk;
            }
        }
        if (remain & 1) {
            odd = p[remain - 1];
            leftover = 1;
        }
    }
    return send_json(req, "200 OK", "{\"status\":\"played\"}");
}

static bool speak_auth_ok(httpd_req_t *req);

static esp_err_t speak_post(httpd_req_t *req)
{
    if (!speak_auth_ok(req)) {
        return send_json(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }
    char ctype[64] = {0};
    httpd_req_get_hdr_value_str(req, "Content-Type", ctype, sizeof(ctype));
    if (strncmp(ctype, "application/json", 16) == 0) {
        return speak_json(req);
    }
    if (strncmp(ctype, "application/octet-stream", 24) == 0 ||
        strncmp(ctype, "audio/", 6) == 0) {
        return speak_pcm(req);
    }
    return send_json(req, "415 Unsupported Media Type", "{\"error\":\"content_type\"}");
}

/* Host-order IPv4 of a socket end; IPv4-mapped IPv6 is unwrapped. Native
 * IPv6 gives 0, which tailnet_lan_client_ok() refuses. */
static uint32_t sock_ipv4(const struct sockaddr_storage *ss)
{
    if (ss->ss_family == AF_INET) {
        return ntohl(((const struct sockaddr_in *)ss)->sin_addr.s_addr);
    }
#if CONFIG_LWIP_IPV6
    if (ss->ss_family == AF_INET6) {
        uint32_t v4 = 0;
        const struct sockaddr_in6 *in6 = (const struct sockaddr_in6 *)ss;
        if (tailnet_ipv4_from_mapped((const uint8_t *)&in6->sin6_addr, &v4)) {
            return v4;
        }
    }
#endif
    return 0;
}

/* GET /tailscale answers only a private-LAN client on the Wi-Fi station
 * address: never over the tailnet (100.64/10), never from a public source. */
static bool tailscale_host_ok(httpd_req_t *req)
{
    char host[128];
    if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK || host[0] == '\0') {
        return false;
    }
    char *colon = strchr(host, ':');
    if (colon != NULL) {
        *colon = '\0';
    }
    struct in_addr ip;
    if (inet_pton(AF_INET, host, &ip) == 1) {
        return true;
    }
    size_t n = strlen(host);
    if (strcasecmp(host, "groky") == 0) {
        return true;
    }
    if (n > 6 && strcasecmp(host + n - 6, ".local") == 0) {
        return true;
    }
    if (n > 7 && strcasecmp(host + n - 7, ".ts.net") == 0) {
        return true;
    }
    return false;
}

static bool tailscale_client_ok(httpd_req_t *req)
{
    if (!tailscale_host_ok(req)) {
        return false;
    }
    int fd = httpd_req_to_sockfd(req);
    struct sockaddr_storage peer;
    struct sockaddr_storage local;
    socklen_t plen = sizeof(peer);
    socklen_t llen = sizeof(local);
    memset(&peer, 0, sizeof(peer));
    memset(&local, 0, sizeof(local));
    if (fd < 0 || getpeername(fd, (struct sockaddr *)&peer, &plen) != 0 ||
        getsockname(fd, (struct sockaddr *)&local, &llen) != 0) {
        return false;
    }
    uint32_t sta = 0;
    esp_netif_ip_info_t info;
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (netif != NULL && esp_netif_get_ip_info(netif, &info) == ESP_OK) {
        sta = ntohl(info.ip.addr);
    }
    uint32_t p = sock_ipv4(&peer);
    bool ok = tailnet_lan_client_ok(p, sock_ipv4(&local), sta);
    if (!ok) {
        char ips[16];
        tailnet_ip_str(p, ips, sizeof(ips));
        ESP_LOGW(TAG, "GET /tailscale refused for %s (LAN only)", ips);
    }
    return ok;
}

static esp_err_t tailscale_get(httpd_req_t *req)
{
    if (!tailscale_client_ok(req)) {
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_sendstr(req, "LAN only\n");
    }
    tailnet_snapshot_t *snap = heap_caps_malloc(sizeof(*snap), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    const size_t cap = 4096;
    char *page = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (snap == NULL || page == NULL) {
        free(snap);
        free(page);
        return httpd_resp_send_500(req);
    }
    tailnet_snapshot(snap);
    tailnet_view_t view = {
        .phase = snap->phase,
        .ip = snap->ip,
        .url = snap->url, /* shown only while the login is pending */
        .note = snap->note,
    };
    int n = tailnet_page_html(&view, page, cap);
    free(snap);
    esp_err_t err;
    if (n < 0) {
        err = httpd_resp_send_500(req);
    } else {
        httpd_resp_set_type(req, "text/html; charset=utf-8");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
        err = httpd_resp_send(req, page, n);
    }
    free(page);
    return err;
}

/* ---- /v1/keys: tailnet-only API key setup (docs/KEY_SETUP.md) --------
 * Checks, in this order: the client must be a tailnet peer that reached
 * the tailnet address (else 403), then X-Groky-Setup-Token must match
 * (else 401), then size / JSON / allowlist (else 400). Responses carry
 * set-status booleans only; there is no way to read a value back. Values
 * are never logged. */

#define KEYS_TOKEN_HEADER "X-Groky-Setup-Token"

static void conn_ipv4(httpd_req_t *req, uint32_t *peer_ip, uint32_t *local_ip)
{
    *peer_ip = 0;
    *local_ip = 0;
    int fd = httpd_req_to_sockfd(req);
    struct sockaddr_storage peer;
    struct sockaddr_storage local;
    socklen_t plen = sizeof(peer);
    socklen_t llen = sizeof(local);
    memset(&peer, 0, sizeof(peer));
    memset(&local, 0, sizeof(local));
    if (fd < 0 || getpeername(fd, (struct sockaddr *)&peer, &plen) != 0 ||
        getsockname(fd, (struct sockaddr *)&local, &llen) != 0) {
        return;
    }
    *peer_ip = sock_ipv4(&peer);
    *local_ip = sock_ipv4(&local);
}

/* 0 if allowed, else the HTTP status already sent. Uses the same
 * key_setup_authorize() rule as tests/test_key_setup.c. */
static int keys_auth(httpd_req_t *req, key_setup_auth_t *auth, char *got, size_t got_cap,
                     char *want, size_t want_cap)
{
    const char *uri = req->uri; /* "/v1/keys" or "/v1/local": exact matches only */
    memset(auth, 0, sizeof(*auth));
    conn_ipv4(req, &auth->peer, &auth->local);
    if (!key_setup_source_ok(auth->peer, auth->local)) {
        char ips[16];
        tailnet_ip_str(auth->peer, ips, sizeof(ips));
        ESP_LOGW(TAG, "%s refused for %s (tailnet only)", uri, ips);
        send_json(req, "403 Forbidden", "{\"error\":\"forbidden\"}");
        return 403;
    }
    if (!key_store_ready() || key_store_copy_setup_token(want, want_cap) != ESP_OK) {
        send_json(req, "503 Service Unavailable", "{\"error\":\"key_store\"}");
        return 503;
    }
    got[0] = '\0';
    size_t hl = httpd_req_get_hdr_value_len(req, KEYS_TOKEN_HEADER);
    if (hl > 0 && hl < got_cap &&
        httpd_req_get_hdr_value_str(req, KEYS_TOKEN_HEADER, got, got_cap) != ESP_OK) {
        got[0] = '\0';
    }
    auth->got_token = got;
    auth->setup_token = want;
    int st = key_setup_authorize(auth);
    if (st == 403) {
        send_json(req, "403 Forbidden", "{\"error\":\"forbidden\"}");
    } else if (st != 0) {
        char ips[16];
        tailnet_ip_str(auth->peer, ips, sizeof(ips));
        ESP_LOGW(TAG, "%s bad setup token from %s", uri, ips);
        send_json(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }
    return st;
}

static esp_err_t keys_status(httpd_req_t *req)
{
    char body[200];
    if (key_setup_status_json(key_store_status_bits(), body, sizeof(body)) < 0) {
        return send_json(req, "500 Internal Server Error", "{\"error\":\"status\"}");
    }
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return send_json(req, "200 OK", body);
}

static esp_err_t keys_get(httpd_req_t *req)
{
    key_setup_auth_t auth;
    char got[KEY_SETUP_TOKEN_MAX + 8];
    char want[KEY_SETUP_TOKEN_MAX + 1];
    int st = keys_auth(req, &auth, got, sizeof(got), want, sizeof(want));
    key_setup_wipe(got, sizeof(got));
    key_setup_wipe(want, sizeof(want));
    if (st != 0) {
        return ESP_OK;
    }
    return keys_status(req);
}

/* PUT or POST {"name":"value"|null,...}: null clears the key. */
static esp_err_t keys_put(httpd_req_t *req)
{
    key_setup_auth_t auth;
    char got[KEY_SETUP_TOKEN_MAX + 8];
    char want[KEY_SETUP_TOKEN_MAX + 1];
    int st = keys_auth(req, &auth, got, sizeof(got), want, sizeof(want));
    if (st != 0) {
        key_setup_wipe(got, sizeof(got));
        key_setup_wipe(want, sizeof(want));
        return ESP_OK;
    }
    if (req->content_len <= 0 || req->content_len > KEY_SETUP_BODY_MAX) {
        key_setup_wipe(got, sizeof(got));
        key_setup_wipe(want, sizeof(want));
        return send_json(req, "400 Bad Request", "{\"error\":\"size\"}");
    }
    size_t cap = (size_t)req->content_len + 1;
    char *body = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (body == NULL) {
        key_setup_wipe(got, sizeof(got));
        key_setup_wipe(want, sizeof(want));
        return send_json(req, "500 Internal Server Error", "{\"error\":\"mem\"}");
    }
    int have = 0;
    int timeouts = 0;
    while (have < req->content_len) {
        int n = httpd_req_recv(req, body + have, (size_t)(req->content_len - have));
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts > 10) {
                break;
            }
            continue;
        }
        timeouts = 0;
        if (n <= 0) {
            break;
        }
        have += n;
    }
    key_setup_req_t parsed;
    const char *why = "body";
    if (have == req->content_len) {
        /* Same decision as the host tests: source, token, size, body. */
        st = key_setup_decide(&auth, req->content_len, body, &parsed, &why);
    } else {
        st = 400;
    }
    key_setup_wipe(got, sizeof(got));
    key_setup_wipe(want, sizeof(want));
    esp_err_t stored = ESP_FAIL;
    if (st == 0) {
        stored = key_store_apply(&parsed);
    }
    key_setup_wipe(body, cap);
    free(body);
    memset(&parsed, 0, sizeof(parsed));
    if (st != 0) {
        char resp[48];
        snprintf(resp, sizeof(resp), "{\"error\":\"%s\"}", why);
        return send_json(req, st == 401 ? "401 Unauthorized" : st == 403 ? "403 Forbidden" : "400 Bad Request",
                         resp);
    }
    if (stored != ESP_OK) {
        ESP_LOGW(TAG, "/v1/keys store: %s", esp_err_to_name(stored));
        return send_json(req, "500 Internal Server Error", "{\"error\":\"store\"}");
    }
    ESP_LOGI(TAG, "/v1/keys updated (%d of %d set)", __builtin_popcount(key_store_status_bits()),
             KEY_SETUP_COUNT);
    return keys_status(req);
}

/* ---- local mode (docs/LOCAL_MODE.md) ----------------------------------
 * POST /speak also takes the stored speak_token (X-Groky-Token, any
 * source) or the setup token (X-Groky-Setup-Token, tailnet only).
 * POST /v1/grokbot/callback takes a Grok Bot answer (tailnet only).
 * GET/PUT /v1/local reads / switches the local-mode settings (tailnet +
 * setup token, like /v1/keys). The decisions are local_mode.c (host
 * tested); secrets are compared in constant time and never logged. */

#define HDR_VALUE_CAP (KEY_SETUP_VALUE_MAX + 1)

/* Header value into got, or "" when it is missing or too long. */
static void hdr_copy(httpd_req_t *req, const char *name, char *got, size_t cap)
{
    got[0] = '\0';
    size_t hl = httpd_req_get_hdr_value_len(req, name);
    if (hl == 0 || hl >= cap || httpd_req_get_hdr_value_str(req, name, got, cap) != ESP_OK) {
        got[0] = '\0';
    }
}

/* Check the stored-secret headers of one request (local_auth_in_t). The
 * compiled token is the caller's job. Header copies live in PSRAM and are
 * wiped. False when out of memory. */
static bool local_auth_fill(httpd_req_t *req, local_auth_in_t *in, bool webhook)
{
    conn_ipv4(req, &in->peer, &in->local);
    char *got = heap_caps_malloc(HDR_VALUE_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char *tok = heap_caps_malloc(HDR_VALUE_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (got == NULL || tok == NULL) {
        free(got);
        free(tok);
        return false;
    }
    hdr_copy(req, GROKY_SPEAK_HEADER, got, HDR_VALUE_CAP);
    if (got[0] != '\0') {
        in->stored_ok = key_store_value_eq(KEY_SETUP_SPEAK_TOKEN, got);
    }
    hdr_copy(req, KEYS_TOKEN_HEADER, got, HDR_VALUE_CAP);
    if (got[0] != '\0') {
        in->setup_ok = key_store_setup_token_ok(got);
    }
    if (webhook) {
        hdr_copy(req, "Authorization", got, HDR_VALUE_CAP);
        if (local_mode_bearer(got, tok, HDR_VALUE_CAP)) {
            in->webhook_ok = key_store_value_eq(KEY_SETUP_GROKBOT_WEBHOOK_AUTH, tok);
        }
    }
    key_setup_wipe(got, HDR_VALUE_CAP);
    key_setup_wipe(tok, HDR_VALUE_CAP);
    free(got);
    free(tok);
    return true;
}

/* POST /speak: compiled token (unchanged), else a stored secret. */
static bool speak_auth_ok(httpd_req_t *req)
{
    local_auth_in_t in;
    memset(&in, 0, sizeof(in));
    in.compiled_ok = token_ok(req);
    if (!local_auth_fill(req, &in, false)) {
        return false;
    }
    local_auth_t how = local_mode_speak_auth(&in);
    if (how != LOCAL_AUTH_NONE && how != LOCAL_AUTH_COMPILED) {
        ESP_LOGI(TAG, "POST /speak accepted (%s)", local_mode_auth_name(how));
    }
    return how != LOCAL_AUTH_NONE;
}

static bool admin_auth_ok(httpd_req_t *req, const char *what)
{
    local_auth_in_t in;
    memset(&in, 0, sizeof(in));
    in.compiled_ok = token_ok(req);
    if (!in.compiled_ok && !local_auth_fill(req, &in, false)) {
        return false;
    }
    local_auth_t how = local_mode_admin_auth(&in);
    if (how == LOCAL_AUTH_NONE) {
        char ips[16];
        tailnet_ip_str(in.peer, ips, sizeof(ips));
        ESP_LOGW(TAG, "%s refused for %s (compiled token, or setup token over the tailnet)", what, ips);
    } else if (how != LOCAL_AUTH_COMPILED) {
        ESP_LOGI(TAG, "%s accepted (%s)", what, local_mode_auth_name(how));
    }
    return how != LOCAL_AUTH_NONE;
}

static gb_kind_t body_kind(const cJSON *root)
{
    const cJSON *kind = cJSON_GetObjectItemCaseSensitive(root, "kind");
    const cJSON *push = cJSON_GetObjectItemCaseSensitive(root, "push");
    if ((kind != NULL && !cJSON_IsString(kind) && !cJSON_IsNull(kind)) || (push != NULL && !cJSON_IsBool(push))) {
        return GB_KIND_BAD;
    }
    return gb_kind_parse(cJSON_IsString(kind) ? kind->valuestring : NULL, cJSON_IsTrue(push));
}

static void apply_cue(const cJSON *root)
{
    if (cJSON_GetObjectItemCaseSensitive(root, "color") != NULL ||
        cJSON_GetObjectItemCaseSensitive(root, "shape") != NULL) {
        return;
    }
    const cJSON *cue = cJSON_GetObjectItemCaseSensitive(root, "cue");
    char look[96];
    if (!cJSON_IsString(cue) || face_cue_look_json(cue->valuestring, look, sizeof(look)) < 0) {
        return;
    }
    cJSON *obj = cJSON_Parse(look);
    if (obj != NULL) {
        groky_alerts_bot_look_json(obj);
        cJSON_Delete(obj);
    }
}

#define KIND_LINE_MAX 1700

static esp_err_t speak_kind(httpd_req_t *req, const cJSON *root, gb_kind_t kind, const char *text)
{
    if (kind == GB_KIND_BAD || kind == GB_KIND_ANSWER) {
        return send_json(req, "400 Bad Request", "{\"error\":\"kind\"}");
    }
    char *line = heap_caps_malloc(KIND_LINE_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (line == NULL) {
        return send_json(req, "500 Internal Server Error", "{\"error\":\"mem\"}");
    }
    if (text == NULL || !local_mode_callback_line(text, "ok", line, KIND_LINE_MAX)) {
        free(line);
        return send_json(req, "400 Bad Request", "{\"error\":\"text\"}");
    }
    char resp[96];
    const char *status = "202 Accepted";
    const char *why = "queued";
    if (kind == GB_KIND_PROGRESS) {
        int r = voice_client_submit_progress(line, &why);
        if (r < 0) {
            status = "503 Service Unavailable";
            snprintf(resp, sizeof(resp), "{\"error\":\"voice_offline\"}");
        } else if (r == 0) {
            apply_cue(root);
            snprintf(resp, sizeof(resp), "{\"status\":\"queued\",\"kind\":\"progress\"}");
        } else {
            snprintf(resp, sizeof(resp), "{\"status\":\"ignored\",\"why\":\"%s\"}", why);
        }
    } else if (kind == GB_KIND_QUESTION) {
        const cJSON *rid = cJSON_GetObjectItemCaseSensitive(root, "request_id");
        int r = voice_client_submit_question(line, cJSON_IsString(rid) ? rid->valuestring : NULL, &why);
        if (r < 0) {
            status = "503 Service Unavailable";
            snprintf(resp, sizeof(resp), "{\"error\":\"voice_offline\"}");
        } else if (r == 2) {
            status = "400 Bad Request";
            snprintf(resp, sizeof(resp), "{\"error\":\"request_id\"}");
        } else {
            apply_cue(root);
            snprintf(resp, sizeof(resp), "{\"status\":\"queued\",\"kind\":\"%s\"%s}", r == 0 ? "question" : "answer",
                     r == 0 ? "" : ",\"why\":\"question_limit\"");
        }
    } else {
        const cJSON *urgent = cJSON_GetObjectItemCaseSensitive(root, "urgent");
        const cJSON *priority = cJSON_GetObjectItemCaseSensitive(root, "priority");
        const cJSON *ttl = cJSON_GetObjectItemCaseSensitive(root, "ttl_s");
        bool hurry = cJSON_IsTrue(urgent) ||
                     (cJSON_IsString(priority) && strcmp(priority->valuestring, "urgent") == 0);
        push_admit_t a = push_esp_submit(line, hurry, cJSON_IsNumber(ttl) ? ttl->valueint : 0);
        if (a == PUSH_ADMIT_OK) {
            snprintf(resp, sizeof(resp), "{\"status\":\"queued\",\"kind\":\"push\"}");
        } else {
            status = a == PUSH_ADMIT_QUIET  ? "409 Conflict"
                     : a == PUSH_ADMIT_FULL ? "429 Too Many Requests"
                                            : "400 Bad Request";
            snprintf(resp, sizeof(resp), "{\"error\":\"%s\"}", push_admit_name(a));
        }
    }
    ESP_LOGI(TAG, "%s line: %s", gb_kind_name(kind), status);
    free(line);
    return send_json(req, status, resp);
}

#define CALLBACK_BODY_MAX 4096

/* POST /v1/grokbot/callback {"request_id","text","status"}: a Grok Bot
 * answer to a direct ask, spoken like a device-link "answer" frame. */
static esp_err_t grokbot_callback_post(httpd_req_t *req)
{
    local_auth_in_t in;
    memset(&in, 0, sizeof(in));
    if (!local_auth_fill(req, &in, true)) {
        return send_json(req, "500 Internal Server Error", "{\"error\":\"mem\"}");
    }
    local_auth_t how = LOCAL_AUTH_NONE;
    int st = local_mode_callback_auth(&in, &how);
    if (st != 0) {
        char ips[16];
        tailnet_ip_str(in.peer, ips, sizeof(ips));
        ESP_LOGW(TAG, "grokbot callback refused for %s (%d)", ips, st);
        return st == 403 ? send_json(req, "403 Forbidden", "{\"error\":\"forbidden\"}")
                         : send_json(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }
    if (req->content_len <= 0 || req->content_len > CALLBACK_BODY_MAX) {
        return send_json(req, "400 Bad Request", "{\"error\":\"size\"}");
    }
    char *raw = heap_caps_malloc(CALLBACK_BODY_MAX + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char *line = heap_caps_malloc(CALLBACK_BODY_MAX + 16, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    int len = 0;
    if (raw == NULL || line == NULL) {
        free(raw);
        free(line);
        return send_json(req, "500 Internal Server Error", "{\"error\":\"mem\"}");
    }
    if (read_body(req, raw, CALLBACK_BODY_MAX + 1, &len) != ESP_OK) {
        free(raw);
        free(line);
        return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
    }
    cJSON *root = cJSON_Parse(raw);
    free(raw);
    const cJSON *text = root == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(root, "text");
    const cJSON *status = root == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(root, "status");
    gb_kind_t kind = root == NULL ? GB_KIND_ANSWER : body_kind(root);
    if (kind != GB_KIND_ANSWER) {
        free(line);
        esp_err_t sent = speak_kind(req, root, kind, cJSON_IsString(text) ? text->valuestring : NULL);
        cJSON_Delete(root);
        return sent;
    }
    bool say = root != NULL &&
               local_mode_callback_line(cJSON_IsString(text) ? text->valuestring : NULL,
                                        cJSON_IsString(status) ? status->valuestring : NULL, line,
                                        CALLBACK_BODY_MAX + 16);
    if (!say) {
        cJSON_Delete(root);
        free(line);
        return send_json(req, "400 Bad Request", "{\"error\":\"text\"}");
    }
    /* Named bot: its colour / shape for this reply (optional). */
    groky_alerts_bot_look_json(root);
    apply_cue(root);
    cJSON_Delete(root);
    unsigned chars = (unsigned)strlen(line);
    int64_t t_cb = esp_timer_get_time();
    esp_err_t err = voice_client_submit_text(line);
    ESP_LOGI(TAG, "handoff: callback in %lld ms, %u chars, %s",
             (long long)((esp_timer_get_time() - t_cb) / 1000), chars,
             err == ESP_OK ? "queued" : "voice offline");
    ESP_LOGI(TAG, "grokbot callback (%s): %u chars, %s", local_mode_auth_name(how), chars,
             err == ESP_OK ? "queued" : "voice offline");
    free(line);
    if (err != ESP_OK) {
        return send_json(req, "503 Service Unavailable", "{\"error\":\"voice_offline\"}");
    }
    return send_json(req, "202 Accepted", "{\"status\":\"queued\"}");
}

static esp_err_t local_status_reply(httpd_req_t *req)
{
    /* The status holds the tailnet name: PSRAM, not the httpd stack. */
    local_mode_status_t *st = heap_caps_malloc(sizeof(*st), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char *body = heap_caps_malloc(LOCAL_STATUS_JSON_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (st == NULL || body == NULL) {
        free(st);
        free(body);
        return send_json(req, "500 Internal Server Error", "{\"error\":\"mem\"}");
    }
    local_mode_status(st);
    esp_err_t err;
    int len = local_mode_status_json(st, body, LOCAL_STATUS_JSON_MAX);
    free(st);
    if (len < 0) {
        err = send_json(req, "500 Internal Server Error", "{\"error\":\"status\"}");
    } else {
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        err = send_json(req, "200 OK", body);
    }
    free(body);
    return err;
}

static esp_err_t local_get(httpd_req_t *req)
{
    key_setup_auth_t auth;
    char got[KEY_SETUP_TOKEN_MAX + 8];
    char want[KEY_SETUP_TOKEN_MAX + 1];
    int st = keys_auth(req, &auth, got, sizeof(got), want, sizeof(want));
    key_setup_wipe(got, sizeof(got));
    key_setup_wipe(want, sizeof(want));
    if (st != 0) {
        return ESP_OK;
    }
    return local_status_reply(req);
}

/* PUT or POST {"grokbot_direct":bool,"voice_direct":bool,"action":...}. */
static esp_err_t local_put(httpd_req_t *req)
{
    key_setup_auth_t auth;
    char got[KEY_SETUP_TOKEN_MAX + 8];
    char want[KEY_SETUP_TOKEN_MAX + 1];
    int st = keys_auth(req, &auth, got, sizeof(got), want, sizeof(want));
    key_setup_wipe(got, sizeof(got));
    key_setup_wipe(want, sizeof(want));
    if (st != 0) {
        return ESP_OK;
    }
    if (req->content_len <= 0 || req->content_len > LOCAL_BODY_MAX) {
        return send_json(req, "400 Bad Request", "{\"error\":\"size\"}");
    }
    char body[LOCAL_BODY_MAX + 1];
    int len = 0;
    if (read_body(req, body, sizeof(body), &len) != ESP_OK) {
        return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
    }
    local_mode_req_t parsed;
    const char *why = "json";
    if (local_mode_parse(body, (size_t)len, &parsed, &why) != 0) {
        char resp[48];
        snprintf(resp, sizeof(resp), "{\"error\":\"%s\"}", why);
        return send_json(req, "400 Bad Request", resp);
    }
    esp_err_t err = local_mode_apply(&parsed);
    if (err == ESP_ERR_INVALID_ARG) {
        return send_json(req, "400 Bad Request", "{\"error\":\"value\"}");
    }
    if (err == ESP_ERR_INVALID_STATE) {
        return send_json(req, "409 Conflict", "{\"error\":\"not_ready\"}");
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "/v1/local: %s", esp_err_to_name(err));
        return send_json(req, "500 Internal Server Error", "{\"error\":\"store\"}");
    }
    return local_status_reply(req);
}

static void ota_need_tailnet(void)
{
    ota_health_need_tailnet(true);
}

static esp_err_t ota_tailnet_start(const char *url, bool auto_apply)
{
    ota_url_t *u = heap_caps_malloc(sizeof(*u), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char *fetch = heap_caps_malloc(OTA_URL_MAX + 32, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    esp_err_t err = ESP_ERR_NO_MEM;
    if (u != NULL && fetch != NULL) {
        ota_url_why_t why = ota_url_parse(url, u);
        uint32_t ip = why != OTA_URL_OK ? 0 : u->host_is_ip ? u->ip : tailnet_resolve(u->host);
        if (why != OTA_URL_OK || ip == 0 || ota_url_with_ip(u, ip, fetch, OTA_URL_MAX + 32) < 0) {
            ESP_LOGW(TAG, "POST /ota refused: %s", why != OTA_URL_OK ? ota_url_why_name(why) : "not a tailnet peer");
            err = ESP_ERR_INVALID_ARG;
        } else {
            ota_update_opts_t opts = {
                .url = fetch,
                .common_name = u->https && !u->host_is_ip ? u->host : NULL,
                .tailnet_only = true,
                .auto_apply = auto_apply,
                .before_restart = ota_need_tailnet,
            };
            err = ota_update_start_opts(&opts);
            ESP_LOGI(TAG, "POST /ota from a tailnet %s: %s", u->host_is_ip ? "address" : "name", esp_err_to_name(err));
        }
    }
    free(u);
    free(fetch);
    return err;
}

#define HTTP_RECV_WAIT_S 5
#define HTTP_SEND_WAIT_S 10
#define OTA_RECV_IDLE_MS 60000
#define OTA_DRAIN_IDLE_MS 3000
#define OTA_RECV_BYTES 16384

static void close_session(httpd_req_t *req)
{
    int fd = httpd_req_to_sockfd(req);
    if (fd >= 0) {
        (void)httpd_sess_trigger_close(req->handle, fd);
    }
}

static int drain_body(httpd_req_t *req)
{
    char dump[512];
    int left = req->content_len;
    int idle_ms = 0;
    while (left > 0) {
        int n = httpd_req_recv(req, dump, left > (int)sizeof(dump) ? (int)sizeof(dump) : left);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            idle_ms += HTTP_RECV_WAIT_S * 1000;
            if (idle_ms >= OTA_DRAIN_IDLE_MS) {
                ESP_LOGW(TAG, "POST /ota drain timeout with %d bytes left", left);
                close_session(req);
                return -1;
            }
            continue;
        }
        if (n <= 0) {
            ESP_LOGW(TAG, "POST /ota drain recv %d with %d bytes left", n, left);
            close_session(req);
            return -1;
        }
        idle_ms = 0;
        left -= n;
    }
    return 0;
}

static const char *ota_upload_status(esp_err_t err)
{
    if (err == ESP_ERR_NO_MEM) {
        return "500 Internal Server Error";
    }
    if (err == ESP_ERR_INVALID_STATE) {
        return "409 Conflict";
    }
    return "400 Bad Request";
}

static const char *ota_upload_reason(esp_err_t err)
{
    const char *why = ota_update_last_error();
    if (why != NULL && why[0] != '\0') {
        if (strcmp(why, "sha_mismatch") == 0) {
            return "sha256";
        }
        return why;
    }
    if (err == ESP_ERR_INVALID_CRC) {
        return "sha256";
    }
    if (err == ESP_ERR_INVALID_SIZE) {
        return "size";
    }
    if (err == ESP_ERR_TIMEOUT) {
        return "recv_timeout";
    }
    if (err == ESP_ERR_NO_MEM) {
        return "mem";
    }
    if (err == ESP_ERR_INVALID_STATE) {
        return "busy";
    }
    return "ota";
}

static esp_err_t ota_upload_fail(httpd_req_t *req, esp_err_t err, const char *why, int drained)
{
    char body[64];
    if (why == NULL || why[0] == '\0') {
        why = ota_upload_reason(err);
    }
    if (err != ESP_ERR_INVALID_STATE) {
        ota_update_note_error(why);
    }
    snprintf(body, sizeof(body), "{\"error\":\"%s\"}", why);
    ESP_LOGE(TAG, "POST /ota upload failed: %s (%s)", why, esp_err_to_name(err));
    esp_err_t sent = send_json(req, ota_upload_status(err), body);
    if (drained != 0) {
        close_session(req);
    }
    return sent;
}

static bool ota_req_auto_apply(httpd_req_t *req)
{
    char value[16];
    hdr_copy(req, "X-Groky-Auto-Apply", value, sizeof(value));
    return ota_auto_apply_text(value);
}

static void ota_close_after_reply(httpd_req_t *req)
{
    int fd = httpd_req_to_sockfd(req);
    httpd_resp_set_hdr(req, "Connection", "close");
    if (fd >= 0) {
        (void)shutdown(fd, SHUT_WR);
    }
}

static void ota_restart_after_reply(httpd_req_t *req)
{
    ota_close_after_reply(req);
    ota_update_restart_after_reply();
}

static esp_err_t ota_send_stage(httpd_req_t *req)
{
    char body[OTA_STAGE_JSON_MAX];
    if (ota_update_stage_json(body, sizeof(body)) < 0) {
        return send_json(req, "500 Internal Server Error", "{\"error\":\"ota\"}");
    }
    return send_json(req, "200 OK", body);
}

static esp_err_t ota_apply_now(httpd_req_t *req)
{
    esp_err_t err;
    esp_err_t sent;

    ota_need_tailnet();
    err = ota_update_apply();
    if (err != ESP_OK) {
        return ota_upload_fail(req, err, NULL, 0);
    }
    httpd_resp_set_hdr(req, "Connection", "close");
    sent = send_json(req, "200 OK", "{\"status\":\"updating\"}");
    ESP_LOGI(TAG, "POST /ota apply written and verified, restarting");
    ota_restart_after_reply(req);
    return sent;
}

static esp_err_t ota_upload(httpd_req_t *req)
{
    char sha_hex[OTA_SHA256_HEX_LEN + 8];
    uint8_t expect[32];
    bool auto_apply = ota_req_auto_apply(req);
    hdr_copy(req, "X-Groky-Sha256", sha_hex, sizeof(sha_hex));
    if (!ota_sha256_hex_parse(sha_hex, expect)) {
        ESP_LOGW(TAG, "POST /ota upload rejected: sha256 header");
        return ota_upload_fail(req, ESP_ERR_INVALID_ARG, "sha256", drain_body(req));
    }
    if (!ota_update_layout_ok()) {
        ESP_LOGW(TAG, "POST /ota upload rejected: layout");
        return ota_upload_fail(req, ESP_ERR_INVALID_SIZE, "layout", drain_body(req));
    }
    if (req->content_len <= 0 || !ota_image_fits_slot((size_t)req->content_len, ota_update_slot_bytes())) {
        ESP_LOGW(TAG, "POST /ota upload rejected: size %d", req->content_len);
        return ota_upload_fail(req, ESP_ERR_INVALID_SIZE, "size", drain_body(req));
    }
    if (ota_update_busy()) {
        ESP_LOGW(TAG, "POST /ota upload rejected: busy");
        return ota_upload_fail(req, ESP_ERR_INVALID_STATE, "busy", drain_body(req));
    }
    esp_err_t err = ota_update_stage_begin((size_t)req->content_len, auto_apply);
    if (err != ESP_OK) {
        return ota_upload_fail(req, err, NULL, drain_body(req));
    }
    uint8_t *buf = heap_caps_malloc(OTA_RECV_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL) {
        ota_update_stage_abort();
        ESP_LOGE(TAG, "POST /ota upload abort: mem");
        return ota_upload_fail(req, ESP_ERR_NO_MEM, "mem", drain_body(req));
    }
    int left = req->content_len;
    int idle_ms = 0;
    while (left > 0) {
        int want = left > OTA_RECV_BYTES ? OTA_RECV_BYTES : left;
        int n = httpd_req_recv(req, (char *)buf, (size_t)want);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            idle_ms += HTTP_RECV_WAIT_S * 1000;
            ESP_LOGW(TAG, "POST /ota upload recv timeout, %d bytes left, idle %d ms", left, idle_ms);
            if (idle_ms >= OTA_RECV_IDLE_MS) {
                free(buf);
                ota_update_note_error("recv_timeout");
                ota_update_stage_abort();
                ESP_LOGE(TAG, "POST /ota upload abort: recv_timeout");
                return ota_upload_fail(req, ESP_ERR_TIMEOUT, "recv_timeout", -1);
            }
            continue;
        }
        if (n <= 0) {
            int fd = httpd_req_to_sockfd(req);
            int sock_err = 0;
            socklen_t sock_len = sizeof(sock_err);
            if (fd >= 0) {
                (void)getsockopt(fd, SOL_SOCKET, SO_ERROR, &sock_err, &sock_len);
            }
            free(buf);
            ota_update_note_error("recv");
            ota_update_stage_abort();
            ESP_LOGE(TAG, "POST /ota upload abort: recv %d errno %d sock_err %d with %d bytes left", n, errno,
                     sock_err, left);
            return ota_upload_fail(req, ESP_FAIL, "recv", -1);
        }
        idle_ms = 0;
        err = ota_update_stage_write(buf, (size_t)n);
        if (err != ESP_OK) {
            free(buf);
            ota_update_stage_abort();
            ESP_LOGE(TAG, "POST /ota upload abort: write %s", esp_err_to_name(err));
            return ota_upload_fail(req, err, NULL, drain_body(req));
        }
        left -= n;
    }
    free(buf);
    err = ota_update_stage_finish(expect);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "POST /ota upload abort: finish %s", ota_update_last_error());
        return ota_upload_fail(req, err, NULL, 0);
    }
    if (auto_apply) {
        return ota_apply_now(req);
    }
    ESP_LOGI(TAG, "POST /ota upload staged");
    return ota_send_stage(req);
}

static esp_err_t ota_get(httpd_req_t *req)
{
    if (!admin_auth_ok(req, "GET /ota")) {
        return send_json(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }
    return ota_send_stage(req);
}

static esp_err_t ota_apply_post(httpd_req_t *req)
{
    if (!admin_auth_ok(req, "POST /ota/apply")) {
        return send_json(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }
    if (ota_update_busy()) {
        return send_json(req, "409 Conflict", "{\"error\":\"busy\"}");
    }
    if (!ota_update_staged()) {
        return send_json(req, "409 Conflict", "{\"error\":\"not_staged\"}");
    }
    return ota_apply_now(req);
}

static esp_err_t ota_delete(httpd_req_t *req)
{
    if (!admin_auth_ok(req, "DELETE /ota")) {
        return send_json(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }
    if (ota_update_busy()) {
        return send_json(req, "409 Conflict", "{\"error\":\"busy\"}");
    }
    ota_update_discard();
    return send_json(req, "200 OK", "{\"status\":\"idle\"}");
}

static esp_err_t ota_post(httpd_req_t *req)
{
    if (!admin_auth_ok(req, "POST /ota")) {
        return send_json(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }
    char ctype[64] = {0};
    httpd_req_get_hdr_value_str(req, "Content-Type", ctype, sizeof(ctype));
    if (ota_upload_type(ctype)) {
        return ota_upload(req);
    }
    char body[320];
    int len = 0;
    bool auto_apply = ota_req_auto_apply(req);
    if (read_body(req, body, sizeof(body), &len) != ESP_OK) {
        return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
    }
    cJSON *root = cJSON_Parse(body);
    const cJSON *url = root == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(root, "url");
    const cJSON *apply = root == NULL ? NULL : cJSON_GetObjectItemCaseSensitive(root, "auto_apply");
    if (cJSON_IsTrue(apply)) {
        auto_apply = true;
    }
    if (!cJSON_IsString(url) || url->valuestring == NULL) {
        cJSON_Delete(root);
        return send_json(req, "400 Bad Request", "{\"error\":\"url\"}");
    }
    esp_err_t err = ota_tailnet_start(url->valuestring, auto_apply);
    cJSON_Delete(root);
    if (err == ESP_ERR_INVALID_STATE) {
        return send_json(req, "409 Conflict", "{\"error\":\"busy\"}");
    }
    if (err == ESP_ERR_INVALID_ARG) {
        return send_json(req, "400 Bad Request", "{\"error\":\"not_tailnet\"}");
    }
    if (err == ESP_ERR_INVALID_SIZE && ota_update_last_error() != NULL &&
        strcmp(ota_update_last_error(), "layout") == 0) {
        return send_json(req, "400 Bad Request", "{\"error\":\"layout\"}");
    }
    if (err != ESP_OK) {
        return send_json(req, "400 Bad Request", "{\"error\":\"ota\"}");
    }
    return send_json(req, "202 Accepted", "{\"status\":\"staging\"}");
}

static esp_err_t version_get(httpd_req_t *req)
{
    if (!admin_auth_ok(req, "GET /version")) {
        return send_json(req, "401 Unauthorized", "{\"error\":\"unauthorized\"}");
    }
    char body[384];
    if (!version_cache_ready() ||
        version_cache_json(body, sizeof(body), ota_health_pending_verify(), ota_health_last_rollback()) < 0) {
        return send_json(req, "500 Internal Server Error", "{\"error\":\"version\"}");
    }
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return send_json(req, "200 OK", body);
}

/* ---- /v1/local/notes: notes kept on Groky (docs/LOCAL_NOTES.md) ---------
 * GET /v1/local/notes lists, POST /v1/local/notes {"text"} adds, DELETE
 * /v1/local/notes/<id> deletes. Same guard as /v1/keys and /v1/local:
 * tailnet source only, then X-Groky-Setup-Token. Answers have the
 * /v1/notes shape the voice tools use. They work whatever notes_local says; the switch only
 * decides where the voice tools go. Note text is never logged. */

#define NOTES_HTTP_BODY_MAX 65536

static esp_err_t notes_reply(httpd_req_t *req, int status, const char *body)
{
    const char *line = status == 201   ? "201 Created"
                       : status == 200 ? "200 OK"
                       : status == 400 ? "400 Bad Request"
                       : status == 404 ? "404 Not Found"
                                       : "503 Service Unavailable";
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return send_json(req, line, body != NULL ? body : "{\"error\":\"notes_store\"}");
}

static bool notes_authed(httpd_req_t *req)
{
    key_setup_auth_t auth;
    char got[KEY_SETUP_TOKEN_MAX + 8];
    char want[KEY_SETUP_TOKEN_MAX + 1];
    int st = keys_auth(req, &auth, got, sizeof(got), want, sizeof(want));
    key_setup_wipe(got, sizeof(got));
    key_setup_wipe(want, sizeof(want));
    return st == 0;
}

static esp_err_t notes_get(httpd_req_t *req)
{
    if (!notes_authed(req)) {
        return ESP_OK;
    }
    char *answer = NULL;
    int st = local_notes_http(LOCAL_NOTES_HTTP_LIST, NULL, 0, NULL, &answer);
    esp_err_t err = notes_reply(req, st, answer);
    free(answer);
    return err;
}

static esp_err_t notes_post(httpd_req_t *req)
{
    if (!notes_authed(req)) {
        return ESP_OK;
    }
    if (req->content_len > NOTES_HTTP_BODY_MAX) {
        return send_json(req, "413 Payload Too Large", "{\"error\":\"body\"}");
    }
    char *body = heap_caps_malloc((size_t)req->content_len + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (body == NULL) {
        return send_json(req, "500 Internal Server Error", "{\"error\":\"mem\"}");
    }
    int len = 0;
    body[0] = '\0';
    if (req->content_len > 0 && read_body(req, body, (size_t)req->content_len + 1, &len) != ESP_OK) {
        free(body);
        return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
    }
    char *answer = NULL;
    int st = local_notes_http(LOCAL_NOTES_HTTP_ADD, body, (size_t)len, NULL, &answer);
    free(body);
    esp_err_t err = notes_reply(req, st, answer);
    free(answer);
    return err;
}

static esp_err_t notes_delete(httpd_req_t *req)
{
    if (!notes_authed(req)) {
        return ESP_OK;
    }
    char id[LOCAL_NOTE_ID_MAX * 3];
    local_notes_http_t op = local_notes_http_route("DELETE", req->uri, id, sizeof(id));
    if (op != LOCAL_NOTES_HTTP_DELETE) {
        return send_json(req, "404 Not Found", "{\"error\":\"unknown_note\"}");
    }
    char *answer = NULL;
    int st = local_notes_http(op, NULL, 0, id, &answer);
    esp_err_t err = notes_reply(req, st, answer);
    free(answer);
    return err;
}

/* ---- /v1/timezone: the time zone setting (docs/TIMEZONE.md) ------------
 * GET reads it, PUT or POST {"timezone":"America/Chicago"} sets it (""
 * "unset" or null clears it back to UTC). Same guard as /v1/keys and
 * /v1/local, checked before the body is read: tailnet source only, then
 * X-Groky-Setup-Token. */

static esp_err_t timezone_reply(httpd_req_t *req)
{
    char body[TZ_STATUS_JSON_MAX];
    if (tz_setting_status_json(body, sizeof(body)) < 0) {
        return send_json(req, "500 Internal Server Error", "{\"error\":\"status\"}");
    }
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return send_json(req, "200 OK", body);
}

static esp_err_t timezone_get(httpd_req_t *req)
{
    key_setup_auth_t auth;
    char got[KEY_SETUP_TOKEN_MAX + 8];
    char want[KEY_SETUP_TOKEN_MAX + 1];
    int st = keys_auth(req, &auth, got, sizeof(got), want, sizeof(want));
    key_setup_wipe(got, sizeof(got));
    key_setup_wipe(want, sizeof(want));
    if (st != 0) {
        return ESP_OK;
    }
    return timezone_reply(req);
}

static esp_err_t timezone_put(httpd_req_t *req)
{
    key_setup_auth_t auth;
    char got[KEY_SETUP_TOKEN_MAX + 8];
    char want[KEY_SETUP_TOKEN_MAX + 1];
    int st = keys_auth(req, &auth, got, sizeof(got), want, sizeof(want));
    key_setup_wipe(got, sizeof(got));
    key_setup_wipe(want, sizeof(want));
    if (st != 0) {
        return ESP_OK;
    }
    if (req->content_len <= 0 || req->content_len > TZ_BODY_MAX) {
        return send_json(req, "400 Bad Request", "{\"error\":\"size\"}");
    }
    char body[TZ_BODY_MAX + 1];
    int len = 0;
    if (read_body(req, body, sizeof(body), &len) != ESP_OK) {
        return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
    }
    char value[TZ_NAME_MAX];
    const char *why = tz_body_value(body, (size_t)len, value, sizeof(value));
    if (why != NULL) {
        char resp[48];
        snprintf(resp, sizeof(resp), "{\"error\":\"%s\"}", why);
        return send_json(req, "400 Bad Request", resp);
    }
    esp_err_t err = tz_setting_change(value, NULL);
    if (err == ESP_ERR_INVALID_ARG) {
        return send_json(req, "400 Bad Request", "{\"error\":\"invalid_timezone\"}");
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "/v1/timezone: %s", esp_err_to_name(err));
        return send_json(req, "500 Internal Server Error", "{\"error\":\"store\"}");
    }
    return timezone_reply(req);
}

static bool bots_path_id(const char *uri, const char *suffix, char *id, size_t cap)
{
    const char *p;
    const char *slash;
    size_t n;
    if (uri == NULL || suffix == NULL || id == NULL || cap == 0) {
        return false;
    }
    id[0] = '\0';
    if (strncmp(uri, "/v1/bots/", 9) != 0) {
        return false;
    }
    p = uri + 9;
    slash = strchr(p, '/');
    if (slash == NULL || strcmp(slash, suffix) != 0 || slash == p) {
        return false;
    }
    n = (size_t)(slash - p);
    if (n == 0 || n >= cap) {
        return false;
    }
    memcpy(id, p, n);
    id[n] = '\0';
    return bot_id_ok(id);
}

static esp_err_t bots_reply(httpd_req_t *req, int st, const char *answer)
{
    if (st == 200) {
        return send_json(req, "200 OK", answer != NULL ? answer : "{\"ok\":true}");
    }
    if (st == 400) {
        return send_json(req, "400 Bad Request", "{\"error\":\"bots\"}");
    }
    if (st == 404) {
        return send_json(req, "404 Not Found", "{\"error\":\"unknown_bot\"}");
    }
    if (st == 413) {
        return send_json(req, "413 Payload Too Large", "{\"error\":\"size\"}");
    }
    return send_json(req, "503 Service Unavailable", "{\"error\":\"store\"}");
}

static esp_err_t bots_get(httpd_req_t *req)
{
    char *answer;
    int n;
    if (!notes_authed(req)) {
        return ESP_OK;
    }
    answer = heap_caps_malloc(BOT_GET_JSON_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (answer == NULL) {
        return send_json(req, "500 Internal Server Error", "{\"error\":\"mem\"}");
    }
    n = bot_store_get_json(answer, BOT_GET_JSON_MAX);
    if (n < 0) {
        free(answer);
        return bots_reply(req, 503, NULL);
    }
    {
        esp_err_t err = send_json(req, "200 OK", answer);
        free(answer);
        return err;
    }
}

static esp_err_t bots_post(httpd_req_t *req)
{
    char *body;
    char *answer;
    int len = 0;
    int st;
    if (!notes_authed(req)) {
        return ESP_OK;
    }
    if (req->content_len <= 0 || req->content_len >= BOT_LIST_JSON_MAX) {
        return send_json(req, "400 Bad Request", "{\"error\":\"size\"}");
    }
    body = heap_caps_malloc((size_t)req->content_len + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    answer = heap_caps_malloc(BOT_GET_JSON_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (body == NULL || answer == NULL) {
        free(body);
        free(answer);
        return send_json(req, "500 Internal Server Error", "{\"error\":\"mem\"}");
    }
    if (read_body(req, body, (size_t)req->content_len + 1, &len) != ESP_OK) {
        free(body);
        free(answer);
        return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
    }
    st = bot_store_replace(body, (size_t)len, answer, BOT_GET_JSON_MAX);
    free(body);
    if (st == 200) {
        voice_client_refresh_session();
    }
    {
        esp_err_t err = bots_reply(req, st, answer);
        free(answer);
        return err;
    }
}

static esp_err_t bots_status_post(httpd_req_t *req)
{
    char id[BOT_ID_MAX];
    char *body;
    char *answer;
    int len = 0;
    int st;
    if (!notes_authed(req)) {
        return ESP_OK;
    }
    if (!bots_path_id(req->uri, "/status", id, sizeof(id))) {
        return send_json(req, "404 Not Found", "{\"error\":\"unknown_bot\"}");
    }
    if (req->content_len <= 0 || req->content_len >= BOT_STATUS_JSON_MAX) {
        return send_json(req, "400 Bad Request", "{\"error\":\"size\"}");
    }
    body = heap_caps_malloc((size_t)req->content_len + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    answer = heap_caps_malloc(BOT_GET_JSON_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (body == NULL || answer == NULL) {
        free(body);
        free(answer);
        return send_json(req, "500 Internal Server Error", "{\"error\":\"mem\"}");
    }
    if (read_body(req, body, (size_t)req->content_len + 1, &len) != ESP_OK) {
        free(body);
        free(answer);
        return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
    }
    st = bot_store_status(id, body, (size_t)len, answer, BOT_GET_JSON_MAX);
    free(body);
    if (st == 200 && strcmp(bot_store_selected_id(), id) == 0) {
        voice_client_refresh_session();
    }
    {
        esp_err_t err = bots_reply(req, st, answer);
        free(answer);
        return err;
    }
}

static esp_err_t bots_avatar_put(httpd_req_t *req)
{
    char id[BOT_ID_MAX];
    uint8_t *body;
    char answer[192];
    int got = 0;
    int timeouts = 0;
    int st;
    if (!notes_authed(req)) {
        return ESP_OK;
    }
    if (!bots_path_id(req->uri, "/avatar", id, sizeof(id))) {
        return send_json(req, "404 Not Found", "{\"error\":\"unknown_bot\"}");
    }
    if (req->content_len <= 0 || req->content_len > BOT_AVATAR_MAX) {
        return send_json(req, "400 Bad Request", "{\"error\":\"size\"}");
    }
    body = heap_caps_malloc((size_t)req->content_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (body == NULL) {
        return send_json(req, "500 Internal Server Error", "{\"error\":\"mem\"}");
    }
    while (got < req->content_len) {
        int n = httpd_req_recv(req, (char *)body + got, (size_t)(req->content_len - got));
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts > 10) {
                free(body);
                return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
            }
            continue;
        }
        timeouts = 0;
        if (n <= 0) {
            free(body);
            return send_json(req, "400 Bad Request", "{\"error\":\"body\"}");
        }
        got += n;
    }
    st = bot_store_avatar(id, body, (size_t)got, answer, sizeof(answer));
    free(body);
    return bots_reply(req, st, answer);
}

void speak_server_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = CONFIG_GROKY_HTTP_PORT;
    config.stack_size = 10240;
    config.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    config.max_uri_handlers = 32;
    config.uri_match_fn = httpd_uri_match_wildcard; /* DELETE /v1/local/notes/<id> */
    config.lru_purge_enable = true;
    config.max_open_sockets = 7;
    config.recv_wait_timeout = HTTP_RECV_WAIT_S;
    config.send_wait_timeout = HTTP_SEND_WAIT_S;
    config.backlog_conn = 5;

    httpd_handle_t server = NULL;
    esp_err_t started = ESP_FAIL;
    for (int attempt = 0; attempt < 5 && started != ESP_OK; attempt++) {
        started = httpd_start(&server, &config);
        if (started != ESP_OK) {
            ESP_LOGW(TAG, "httpd_start %s, retry %d", esp_err_to_name(started), attempt + 1);
            vTaskDelay(pdMS_TO_TICKS(200));
        }
    }
    if (started != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return;
    }

    const httpd_uri_t health = {
        .uri = "/health",
        .method = HTTP_GET,
        .handler = health_get,
    };
    const httpd_uri_t speak = {
        .uri = "/speak",
        .method = HTTP_POST,
        .handler = speak_post,
    };
    const httpd_uri_t ota = {
        .uri = "/ota",
        .method = HTTP_POST,
        .handler = ota_post,
    };
    const httpd_uri_t ota_read = {
        .uri = "/ota",
        .method = HTTP_GET,
        .handler = ota_get,
    };
    const httpd_uri_t ota_apply = {
        .uri = "/ota/apply",
        .method = HTTP_POST,
        .handler = ota_apply_post,
    };
    const httpd_uri_t ota_drop = {
        .uri = "/ota",
        .method = HTTP_DELETE,
        .handler = ota_delete,
    };
    const httpd_uri_t version = {
        .uri = "/version",
        .method = HTTP_GET,
        .handler = version_get,
    };
    const httpd_uri_t show = {
        .uri = "/show",
        .method = HTTP_POST,
        .handler = show_post,
    };
    const httpd_uri_t config_read = {
        .uri = "/config",
        .method = HTTP_GET,
        .handler = config_get,
    };
    const httpd_uri_t config_write = {
        .uri = "/config",
        .method = HTTP_POST,
        .handler = config_post,
    };
    httpd_register_uri_handler(server, &health);
    httpd_register_uri_handler(server, &speak);
    httpd_register_uri_handler(server, &ota);
    httpd_register_uri_handler(server, &ota_read);
    httpd_register_uri_handler(server, &ota_apply);
    httpd_register_uri_handler(server, &ota_drop);
    httpd_register_uri_handler(server, &version);
    ota_update_set_prompt(settings_ui_prompt_ota);
    ota_update_set_dismiss(settings_ui_dismiss_ota);
    httpd_register_uri_handler(server, &show);
    httpd_register_uri_handler(server, &config_read);
    httpd_register_uri_handler(server, &config_write);
    const httpd_uri_t tailscale = {
        .uri = "/tailscale",
        .method = HTTP_GET,
        .handler = tailscale_get,
    };
    httpd_register_uri_handler(server, &tailscale);
    /* Tailnet-only API key setup: status booleans and writes, never values. */
    const httpd_uri_t keys_read = {
        .uri = "/v1/keys",
        .method = HTTP_GET,
        .handler = keys_get,
    };
    const httpd_uri_t keys_write = {
        .uri = "/v1/keys",
        .method = HTTP_PUT,
        .handler = keys_put,
    };
    const httpd_uri_t keys_write_post = {
        .uri = "/v1/keys",
        .method = HTTP_POST,
        .handler = keys_put,
    };
    httpd_register_uri_handler(server, &keys_read);
    httpd_register_uri_handler(server, &keys_write);
    httpd_register_uri_handler(server, &keys_write_post);
    /* Local mode: Grok Bot answers over the tailnet, and the settings. */
    const httpd_uri_t grokbot_callback = {
        .uri = LOCAL_CALLBACK_PATH,
        .method = HTTP_POST,
        .handler = grokbot_callback_post,
    };
    const httpd_uri_t local_read = {
        .uri = "/v1/local",
        .method = HTTP_GET,
        .handler = local_get,
    };
    const httpd_uri_t local_write = {
        .uri = "/v1/local",
        .method = HTTP_PUT,
        .handler = local_put,
    };
    const httpd_uri_t local_write_post = {
        .uri = "/v1/local",
        .method = HTTP_POST,
        .handler = local_put,
    };
    httpd_register_uri_handler(server, &grokbot_callback);
    httpd_register_uri_handler(server, &local_read);
    httpd_register_uri_handler(server, &local_write);
    httpd_register_uri_handler(server, &local_write_post);
    /* Notes on Groky: tailnet + setup token, like /v1/local. */
    const httpd_uri_t notes_read = {
        .uri = "/v1/local/notes",
        .method = HTTP_GET,
        .handler = notes_get,
    };
    const httpd_uri_t notes_add = {
        .uri = "/v1/local/notes",
        .method = HTTP_POST,
        .handler = notes_post,
    };
    const httpd_uri_t notes_delete_uri = {
        .uri = "/v1/local/notes/*",
        .method = HTTP_DELETE,
        .handler = notes_delete,
    };
    httpd_register_uri_handler(server, &notes_read);
    httpd_register_uri_handler(server, &notes_add);
    httpd_register_uri_handler(server, &notes_delete_uri);
    const httpd_uri_t timezone_read = {
        .uri = "/v1/timezone",
        .method = HTTP_GET,
        .handler = timezone_get,
    };
    const httpd_uri_t timezone_write = {
        .uri = "/v1/timezone",
        .method = HTTP_PUT,
        .handler = timezone_put,
    };
    const httpd_uri_t timezone_write_post = {
        .uri = "/v1/timezone",
        .method = HTTP_POST,
        .handler = timezone_put,
    };
    httpd_register_uri_handler(server, &timezone_read);
    httpd_register_uri_handler(server, &timezone_write);
    httpd_register_uri_handler(server, &timezone_write_post);
    {
        const httpd_uri_t bots_read = {
            .uri = "/v1/bots",
            .method = HTTP_GET,
            .handler = bots_get,
        };
        const httpd_uri_t bots_write = {
            .uri = "/v1/bots",
            .method = HTTP_POST,
            .handler = bots_post,
        };
        const httpd_uri_t bots_status = {
            .uri = "/v1/bots/*",
            .method = HTTP_POST,
            .handler = bots_status_post,
        };
        const httpd_uri_t bots_avatar = {
            .uri = "/v1/bots/*",
            .method = HTTP_PUT,
            .handler = bots_avatar_put,
        };
        httpd_register_uri_handler(server, &bots_read);
        httpd_register_uri_handler(server, &bots_write);
        httpd_register_uri_handler(server, &bots_status);
        httpd_register_uri_handler(server, &bots_avatar);
    }
    ESP_LOGI(TAG, "listening on :%d (POST /speak, POST /ota, GET /version)", CONFIG_GROKY_HTTP_PORT);
    ota_health_note_http(true);
    unsigned dma_largest = (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    unsigned headroom = dma_tls_headroom(dma_largest, dma_reserve_tls_held());
    groky_mem_report("after http");
    if (!dma_largest_ok(headroom)) {
        ESP_LOGE(TAG, "dma headroom after http %u is under %u", headroom, GROKY_DMA_TLS_MIN);
    }
}
