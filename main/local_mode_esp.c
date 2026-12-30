#include "local_mode_esp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_random.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/md.h"
#include "nvs.h"
#include "sdkconfig.h"

#include "face.h"
#include "grokbot_turns.h"
#include "grokbot_voice.h"
#include "internal_call.h"
#include "key_setup.h"
#include "key_store.h"
#include "local_bots.h"
#include "local_timers.h"
#include "ota_health_esp.h"
#include "tailnet.h"
#include "wifi_mgr.h"
#include "handoff_pace.h"

/* Never log a key, the webhook URL or secret, a client secret or a body.
 * Status codes, times, sizes and heap numbers only. */
static const char *TAG = "local";

/* NVS "groky_local". Only notes_local is read now: the direct Grok Bot
 * post, direct xAI voice and timers on Groky are always used. Saved gb_direct / voice_direct / timers_local /
 * settings_local values are left in NVS and ignored. */
#define NS_LOCAL "groky_local"
#define NVS_NOTES_LOCAL "notes_local"
#define NVS_QUIET_ON "quiet_on"
#define NVS_QUIET_START "quiet_start"
#define NVS_QUIET_END "quiet_end"
#define SECRET_CAP (KEY_SETUP_VALUE_MAX + 1)
#define RESP_MAX 2048
static esp_http_client_handle_t s_token_http;
static SemaphoreHandle_t s_http_mu;
static esp_http_client_handle_t s_hook_http;
static char s_hook_url[SECRET_CAP];
static SemaphoreHandle_t s_hook_mu;
static bool s_hook_reused;
#define TEST_TEXT "Groky direct webhook test. No answer is needed."

static volatile bool s_notes_local;
static push_quiet_t s_quiet = {true, PUSH_QUIET_START_DEFAULT, PUSH_QUIET_END_DEFAULT};
static portMUX_TYPE s_quiet_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int s_gb_test_status;
static QueueHandle_t s_jobs;

/* ---- settings (NVS on an internal stack) ------------------------------ */

static esp_err_t load_job(void *arg)
{
    (void)arg;
    nvs_handle_t h;
    if (nvs_open(NS_LOCAL, NVS_READONLY, &h) != ESP_OK) {
        return ESP_OK; /* never written: notes kept by Grok Bot */
    }
    uint8_t v = 0;
    if (nvs_get_u8(h, NVS_NOTES_LOCAL, &v) == ESP_OK) {
        s_notes_local = v != 0;
    }
    push_quiet_t q = s_quiet;
    uint16_t start = 0;
    uint16_t end = 0;
    if (nvs_get_u8(h, NVS_QUIET_ON, &v) == ESP_OK) {
        q.on = v != 0;
    }
    if (nvs_get_u16(h, NVS_QUIET_START, &start) == ESP_OK && nvs_get_u16(h, NVS_QUIET_END, &end) == ESP_OK) {
        q.start_min = start;
        q.end_min = end;
    }
    if (push_quiet_valid(&q)) {
        taskENTER_CRITICAL(&s_quiet_mux);
        s_quiet = q;
        taskEXIT_CRITICAL(&s_quiet_mux);
    }
    nvs_close(h);
    return ESP_OK;
}

typedef struct {
    const local_mode_req_t *req;
    bool has_quiet;
    push_quiet_t quiet;
} save_req_t;

static esp_err_t save_job(void *arg)
{
    const save_req_t *s = arg;
    const local_mode_req_t *req = s->req;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS_LOCAL, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    if (req->has_notes_local) {
        err = nvs_set_u8(h, NVS_NOTES_LOCAL, req->notes_local ? 1 : 0);
    }
    if (err == ESP_OK && s->has_quiet) {
        err = nvs_set_u8(h, NVS_QUIET_ON, s->quiet.on ? 1 : 0);
        if (err == ESP_OK) {
            err = nvs_set_u16(h, NVS_QUIET_START, (uint16_t)s->quiet.start_min);
        }
        if (err == ESP_OK) {
            err = nvs_set_u16(h, NVS_QUIET_END, (uint16_t)s->quiet.end_min);
        }
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

void local_mode_init(void)
{
    (void)run_on_internal_stack(load_job, NULL);
    ESP_LOGI(TAG, "notes_local %d", s_notes_local);
    push_quiet_t q;
    local_mode_quiet(&q);
    ESP_LOGI(TAG, "quiet hours %s %02d:%02d-%02d:%02d", q.on ? "on" : "off", q.start_min / 60, q.start_min % 60,
             q.end_min / 60, q.end_min % 60);
}

void local_mode_quiet(push_quiet_t *out)
{
    if (out == NULL) {
        return;
    }
    taskENTER_CRITICAL(&s_quiet_mux);
    *out = s_quiet;
    taskEXIT_CRITICAL(&s_quiet_mux);
}

local_mode_settings_t local_mode_settings(void)
{
    /* The direct and local paths are the only ones there are. */
    local_mode_settings_t s = {
        .notes_local = s_notes_local,
    };
    return s;
}

uint32_t local_mode_tailnet(char *name, size_t cap)
{
    if (name != NULL && cap > 0) {
        name[0] = '\0';
    }
    tailnet_snapshot_t *snap = heap_caps_malloc(sizeof(*snap), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (snap == NULL) {
        return 0;
    }
    tailnet_snapshot(snap);
    uint32_t ip = snap->phase == TAILNET_CONNECTED ? snap->ip : 0;
    if (ip != 0 && name != NULL && cap > 0) {
        snprintf(name, cap, "%s", snap->dns_name);
    }
    free(snap);
    return ip;
}

uint32_t local_mode_tailnet_ip(void)
{
    return local_mode_tailnet(NULL, 0);
}

local_route_t local_mode_grokbot_route_now(local_why_t *why, uint32_t *tailnet_ip, char *tailnet_name,
                                           size_t name_cap)
{
    uint32_t ip = local_mode_tailnet(tailnet_name, name_cap);
    if (tailnet_ip != NULL) {
        *tailnet_ip = ip;
    }
    return local_mode_grokbot_route(key_store_is_set(KEY_SETUP_GROKBOT_WEBHOOK_URL),
                                    key_store_is_set(KEY_SETUP_GROKBOT_WEBHOOK_AUTH), ip, why);
}

bool local_mode_xai_key_set(void)
{
    return key_store_is_set(KEY_SETUP_XAI_API_KEY);
}

uint32_t local_mode_xai_key_gen(void)
{
    return key_store_generation();
}

local_route_t local_mode_voice_route_now(local_why_t *why)
{
    return local_mode_voice_route(local_mode_xai_key_set(), why);
}

void local_mode_status(local_mode_status_t *st)
{
    memset(st, 0, sizeof(*st));
    st->settings = local_mode_settings();
    st->key_bits = key_store_status_bits();
    st->tailnet_ip = local_mode_tailnet(st->tailnet_name, sizeof(st->tailnet_name));
    st->compiled_speak_token = CONFIG_GROKY_SPEAK_TOKEN[0] != '\0';
    st->grokbot_route = local_mode_grokbot_route((st->key_bits & (1u << KEY_SETUP_GROKBOT_WEBHOOK_URL)) != 0,
                                                 (st->key_bits & (1u << KEY_SETUP_GROKBOT_WEBHOOK_AUTH)) != 0,
                                                 st->tailnet_ip, &st->grokbot_why);
    st->voice_route = local_mode_voice_route((st->key_bits & (1u << KEY_SETUP_XAI_API_KEY)) != 0, &st->voice_why);
    st->grokbot_test_status = s_gb_test_status;
    voice_client_direct_test_status(&st->voice_test, &st->voice_test_deltas, &st->voice_test_bytes);
    push_quiet_t q;
    local_mode_quiet(&q);
    st->quiet_on = q.on;
    st->quiet_start_min = q.start_min;
    st->quiet_end_min = q.end_min;
    st->quiet_now = push_esp_quiet_now();
    st->pushes_waiting = push_esp_pending();
    st->ota_image = ota_health_image_state();
}

/* ---- HTTPS ------------------------------------------------------------ */

static unsigned dma_largest(void)
{
    return (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
}

static char *psram_alloc(size_t n)
{
    return heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static void wipe_free(char *p, size_t n)
{
    if (p != NULL) {
        key_setup_wipe(p, n);
        free(p);
    }
}

/* POST body to an https URL with the cert bundle. bearer and sig may be
 * NULL. Returns the HTTP status, -1 on a transport error. With resp, up to
 * resp_cap - 1 bytes of the answer are kept (NUL-terminated). */
static int https_exchange(esp_http_client_handle_t client, const char *bearer, const char *sig, const char *body,
                          char *resp, size_t resp_cap)
{
    char *auth = NULL;
    size_t auth_cap = 0;
    int status = -1;
    int len;
    if (client == NULL || body == NULL) {
        return -1;
    }
    esp_http_client_set_header(client, "Content-Type", "application/json");
    if (bearer != NULL) {
        auth_cap = strlen(bearer) + 8;
        auth = psram_alloc(auth_cap);
        if (auth == NULL) {
            return -1;
        }
        snprintf(auth, auth_cap, "Bearer %s", bearer);
        esp_http_client_set_header(client, "Authorization", auth);
    }
    if (sig != NULL) {
        esp_http_client_set_header(client, "X-Hub-Signature-256", sig);
    }
    len = (int)strlen(body);
    if (esp_http_client_open(client, len) == ESP_OK) {
        if (esp_http_client_write(client, body, len) == len) {
            (void)esp_http_client_fetch_headers(client);
            status = esp_http_client_get_status_code(client);
            size_t got = 0;
            char sink[128];
            while (true) {
                char *dst = sink;
                int room = (int)sizeof(sink);
                if (resp != NULL && got + 1 < resp_cap) {
                    dst = resp + got;
                    room = (int)(resp_cap - 1 - got);
                }
                int n = esp_http_client_read(client, dst, room);
                if (n <= 0) {
                    break;
                }
                if (dst != sink) {
                    got += (size_t)n;
                }
            }
            if (resp != NULL && resp_cap > 0) {
                resp[got] = '\0';
            }
        }
        esp_http_client_close(client);
    }
    wipe_free(auth, auth_cap);
    return status;
}

static void hook_drop_locked(void)
{
    if (s_hook_http != NULL) {
        esp_http_client_cleanup(s_hook_http);
        s_hook_http = NULL;
    }
    s_hook_url[0] = '\0';
    s_hook_reused = false;
}

static int https_post(const char *url, const char *bearer, const char *sig, const char *body, char *resp,
                      size_t resp_cap)
{
    if (resp != NULL && resp_cap > 0) {
        resp[0] = '\0';
    }
    if (url == NULL || strncmp(url, "https://", 8) != 0) {
        return -1;
    }
    if (!wifi_mgr_time_ready()) {
        int64_t t_clock = esp_timer_get_time();
        (void)wifi_mgr_wait_time(20000);
        ESP_LOGI(TAG, "handoff: clock wait %lld ms",
                 (long long)handoff_elapsed_ms(t_clock, esp_timer_get_time()));
    }
    bool token = strcmp(url, LOCAL_XAI_SECRET_URL) == 0;
    bool hook = !token;
    if (token) {
        if (s_http_mu == NULL) {
            s_http_mu = xSemaphoreCreateMutex();
        }
        if (s_http_mu != NULL) {
            xSemaphoreTake(s_http_mu, portMAX_DELAY);
        }
    } else {
        if (s_hook_mu == NULL) {
            s_hook_mu = xSemaphoreCreateMutex();
        }
        if (s_hook_mu != NULL) {
            xSemaphoreTake(s_hook_mu, portMAX_DELAY);
        }
    }
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 15000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .disable_auto_redirect = true,
        .keep_alive_enable = hook,
#ifdef CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS
        .save_client_session = true,
#endif
    };
    esp_http_client_handle_t client = NULL;
    s_hook_reused = false;
    if (token && s_token_http != NULL) {
        client = s_token_http;
        (void)esp_http_client_set_url(client, url);
        (void)esp_http_client_set_method(client, HTTP_METHOD_POST);
    } else if (hook && s_hook_http != NULL && handoff_http_reuse(s_hook_url, url)) {
        client = s_hook_http;
        s_hook_reused = true;
        (void)esp_http_client_set_url(client, url);
        (void)esp_http_client_set_method(client, HTTP_METHOD_POST);
    } else {
        if (hook) {
            hook_drop_locked();
        }
        client = esp_http_client_init(&cfg);
        if (token) {
            s_token_http = client;
        } else if (hook && client != NULL) {
            s_hook_http = client;
            snprintf(s_hook_url, sizeof(s_hook_url), "%s", url);
        }
    }
    if (client == NULL) {
        if (token && s_http_mu != NULL) {
            xSemaphoreGive(s_http_mu);
        } else if (hook && s_hook_mu != NULL) {
            xSemaphoreGive(s_hook_mu);
        }
        return -1;
    }
    int status = https_exchange(client, bearer, sig, body, resp, resp_cap);
    if (hook && status < 0 && s_hook_reused) {
        hook_drop_locked();
        client = esp_http_client_init(&cfg);
        if (client != NULL) {
            s_hook_http = client;
            snprintf(s_hook_url, sizeof(s_hook_url), "%s", url);
            s_hook_reused = false;
            status = https_exchange(client, bearer, sig, body, resp, resp_cap);
        }
    }
    if (hook && status < 0) {
        hook_drop_locked();
    }
    if (token && s_http_mu != NULL) {
        xSemaphoreGive(s_http_mu);
    } else if (hook && s_hook_mu != NULL) {
        xSemaphoreGive(s_hook_mu);
    }
    return status;
}

/* ---- Grok Bot webhook ------------------------------------------------- */

/* One webhook post. Returns the HTTP status, -1 transport, -2 setup.
 * The callback URL names Groky by its MagicDNS name when known (the Grok
 * Bot routine only calls back to *.ts.net names), else by tailnet IP.
 * bot (NULL for ask_grok_bot and the test post) adds "bot" to the body for
 * the named-bot tools (local_bots.h); the body is otherwise the same. */
static int post_webhook(const char *request_id, const char *text, const char *bot, uint32_t tailnet_ip,
                        const char *tailnet_name, const char *kind, const char *status_tag)
{
    char cb[LOCAL_CALLBACK_URL_MAX];
    bool by_name = false;
    if (local_mode_callback_url_for(tailnet_name, tailnet_ip, CONFIG_GROKY_HTTP_PORT, cb, sizeof(cb), &by_name) <
        0) {
        return -2;
    }
    ESP_LOGI(TAG, "grokbot direct: callback by %s", by_name ? "tailnet name" : "tailnet ip (no name known)");
    size_t body_cap = strlen(text) * 6 + strlen(request_id) * 6 + (bot != NULL ? strlen(bot) * 6 + 16 : 0) +
                      sizeof(cb) + 128 + GB_TURN_TEXT_MAX * 6 + GB_HISTORY_JSON_MAX + GB_DEVICE_NAME_MAX * 6 + 64;
    char *said = psram_alloc(GB_TURN_TEXT_MAX);
    char *history = psram_alloc(GB_HISTORY_JSON_MAX);
    char device[GB_DEVICE_NAME_MAX];
    (void)gb_device_name(CONFIG_GROKY_DEVICE_NAME, device, sizeof(device));
    char *url = psram_alloc(SECRET_CAP);
    char *secret = psram_alloc(SECRET_CAP);
    char *body = psram_alloc(body_cap);
    int status = -2;
    uint8_t mac[32];
    char sig[80];
    if (url == NULL || secret == NULL || body == NULL || said == NULL || history == NULL) {
        goto out;
    }
    voice_client_turn_context(said, GB_TURN_TEXT_MAX, history, GB_HISTORY_JSON_MAX);
    local_grokbot_ctx_t ctx = {
        .kind = kind,
        .status = status_tag,
        .device = device,
        .transcript = said,
        .history_json = history,
    };
    if (key_store_get(KEY_SETUP_GROKBOT_WEBHOOK_URL, url, SECRET_CAP, NULL) != ESP_OK ||
        key_store_get(KEY_SETUP_GROKBOT_WEBHOOK_AUTH, secret, SECRET_CAP, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "grokbot direct: webhook keys unreadable");
        goto out;
    }
    int n = local_mode_grokbot_body_ctx(request_id, text, cb, &ctx, body, body_cap);
    if (n >= 0 && bot != NULL) {
        n = local_bots_add_bot(body, body_cap, n, bot);
    }
    if (n < 0) {
        goto out;
    }
    /* The body is signed with the webhook secret (GitHub-style
     * X-Hub-Signature-256) and the secret is also sent as a Bearer token;
     * the webhook checks whichever its mode uses. */
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (md == NULL || mbedtls_md_hmac(md, (const unsigned char *)secret, strlen(secret),
                                      (const unsigned char *)body, (size_t)n, mac) != 0 ||
        local_mode_sig_header(mac, sig, sizeof(sig)) < 0) {
        goto out;
    }
    unsigned dma_before = dma_largest();
    int64_t t0 = esp_timer_get_time();
    status = https_post(url, secret, sig, body, NULL, 0);
    ESP_LOGI(TAG, "handoff: webhook status %d in %lld ms reused %d (dma largest %u -> %u)", status,
             (long long)((esp_timer_get_time() - t0) / 1000), s_hook_reused ? 1 : 0, dma_before, dma_largest());
out:
    key_setup_wipe(mac, sizeof(mac));
    key_setup_wipe(sig, sizeof(sig));
    wipe_free(url, SECRET_CAP);
    wipe_free(secret, SECRET_CAP);
    wipe_free(body, body_cap);
    wipe_free(said, GB_TURN_TEXT_MAX);
    wipe_free(history, GB_HISTORY_JSON_MAX);
    return status;
}

char *local_mode_grokbot_ask(const char *request_id, const char *text, int *status)
{
    return local_mode_grokbot_ask_bot(request_id, text, NULL, status);
}

char *local_mode_grokbot_ask_bot(const char *request_id, const char *text, const char *bot, int *status)
{
    if (status != NULL) {
        *status = 0;
    }
    local_why_t why = LOCAL_WHY_OK;
    uint32_t ip = 0;
    char name[TAILNET_DNS_NAME_MAX];
    if (local_mode_grokbot_route_now(&why, &ip, name, sizeof(name)) != LOCAL_ROUTE_DIRECT) {
        ESP_LOGW(TAG, "grokbot webhook not ready (%s), not sent", local_mode_why_name(why));
        return NULL;
    }
    int st = post_webhook(request_id, text, bot, ip, name, NULL, NULL);
    char *ack = malloc(320);
    if (ack == NULL || local_mode_ask_ack(request_id, st, ack, 320) < 0) {
        ESP_LOGW(TAG, "grokbot direct failed (status %d)", st);
        free(ack);
        return NULL;
    }
    if (status != NULL) {
        *status = st;
    }
    return ack;
}

typedef enum {
    JOB_GROKBOT_TEST = 1,
    JOB_FOLLOWUP = 2,
} local_job_t;

typedef struct {
    bool used;
    char rid[GB_RID_MAX];
    char status[16];
    char text[GB_TURN_TEXT_MAX * 2];
} followup_job_t;

static followup_job_t *s_followup;
static portMUX_TYPE s_followup_mux = portMUX_INITIALIZER_UNLOCKED;

static void run_followup(void)
{
    followup_job_t *job = heap_caps_calloc(1, sizeof(*job), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (job == NULL) {
        taskENTER_CRITICAL(&s_followup_mux);
        bool reply = s_followup != NULL && s_followup->used && s_followup->status[0] == '\0';
        if (s_followup != NULL) {
            s_followup->used = false;
        }
        taskEXIT_CRITICAL(&s_followup_mux);
        if (reply) {
            voice_client_followup_posted(-2);
        }
        return;
    }
    taskENTER_CRITICAL(&s_followup_mux);
    if (s_followup != NULL && s_followup->used) {
        *job = *s_followup;
        s_followup->used = false;
    }
    taskEXIT_CRITICAL(&s_followup_mux);
    if (!job->used) {
        free(job);
        return;
    }
    local_why_t why = LOCAL_WHY_OK;
    uint32_t ip = 0;
    char name[TAILNET_DNS_NAME_MAX];
    int st = -2;
    if (local_mode_grokbot_route_now(&why, &ip, name, sizeof(name)) == LOCAL_ROUTE_DIRECT) {
        st = post_webhook(job->rid, job->text, NULL, ip, name, "followup", job->status[0] != '\0' ? job->status : NULL);
    } else {
        ESP_LOGW(TAG, "grokbot follow-up not sent (%s)", local_mode_why_name(why));
    }
    bool reply = job->status[0] == '\0';
    ESP_LOGI(TAG, "grokbot follow-up (%s): status %d", reply ? "reply" : job->status, st);
    key_setup_wipe(job, sizeof(*job));
    free(job);
    if (reply) {
        voice_client_followup_posted(st);
    }
}

static void local_worker(void *arg)
{
    (void)arg;
    while (true) {
        uint8_t job = 0;
        if (xQueueReceive(s_jobs, &job, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (job == JOB_GROKBOT_TEST) {
            char name[TAILNET_DNS_NAME_MAX];
            uint32_t ip = local_mode_tailnet(name, sizeof(name));
            char rid[32];
            snprintf(rid, sizeof(rid), "groky-test-%lld", (long long)(esp_timer_get_time() / 1000));
            int st = post_webhook(rid, TEST_TEXT, NULL, ip, name, NULL, NULL);
            s_gb_test_status = st < 0 ? -1 : st;
            ESP_LOGI(TAG, "grokbot test post: status %d", st);
        } else if (job == JOB_FOLLOWUP) {
            run_followup();
        }
    }
}

static esp_err_t queue_job(uint8_t job)
{
    if (s_jobs == NULL) {
        /* Made on first use. PSRAM stack: HTTPS and key reads only (key
         * reads run on their own internal stack); it never writes flash.
         * It lives forever, so it is never self-deleted. */
        s_jobs = xQueueCreateWithCaps(2, sizeof(uint8_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (s_jobs == NULL ||
            xTaskCreatePinnedToCoreWithCaps(local_worker, "local", 12288, NULL, 3, NULL, tskNO_AFFINITY,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            ESP_LOGW(TAG, "local worker not started");
            if (s_jobs != NULL) {
                vQueueDeleteWithCaps(s_jobs);
                s_jobs = NULL;
            }
            return ESP_ERR_NO_MEM;
        }
    }
    return xQueueSend(s_jobs, &job, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t local_mode_grokbot_followup(const char *request_id, const char *text, const char *status)
{
    if (!gb_rid_ok(request_id) || text == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_followup == NULL) {
        followup_job_t *slot = heap_caps_calloc(1, sizeof(*slot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (slot == NULL) {
            return ESP_ERR_NO_MEM;
        }
        taskENTER_CRITICAL(&s_followup_mux);
        if (s_followup == NULL) {
            s_followup = slot;
            slot = NULL;
        }
        taskEXIT_CRITICAL(&s_followup_mux);
        free(slot);
    }
    taskENTER_CRITICAL(&s_followup_mux);
    s_followup->used = true;
    memcpy(s_followup->rid, request_id, strnlen(request_id, sizeof(s_followup->rid) - 1) + 1);
    s_followup->rid[sizeof(s_followup->rid) - 1] = '\0';
    if (status != NULL) {
        memcpy(s_followup->status, status, strnlen(status, sizeof(s_followup->status) - 1) + 1);
        s_followup->status[sizeof(s_followup->status) - 1] = '\0';
    } else {
        s_followup->status[0] = '\0';
    }
    memcpy(s_followup->text, text, strnlen(text, sizeof(s_followup->text) - 1) + 1);
    s_followup->text[sizeof(s_followup->text) - 1] = '\0';
    taskEXIT_CRITICAL(&s_followup_mux);
    return queue_job(JOB_FOLLOWUP);
}

esp_err_t local_mode_grokbot_test(void)
{
    /* The test needs what an ask needs: both webhook keys and a tailnet
     * address for the callback. */
    local_why_t why = LOCAL_WHY_OK;
    if (local_mode_grokbot_route(key_store_is_set(KEY_SETUP_GROKBOT_WEBHOOK_URL),
                                 key_store_is_set(KEY_SETUP_GROKBOT_WEBHOOK_AUTH), local_mode_tailnet_ip(),
                                 &why) != LOCAL_ROUTE_DIRECT) {
        ESP_LOGW(TAG, "grokbot test not run: %s", local_mode_why_name(why));
        return ESP_ERR_INVALID_STATE;
    }
    s_gb_test_status = 0;
    return queue_job(JOB_GROKBOT_TEST);
}

esp_err_t local_mode_apply(const local_mode_req_t *req)
{
    if (req == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    /* grokbot_direct, voice_direct and timers_local are
     * still accepted, so older callers keep working, but change nothing:
     * those paths are always on. */
    const push_quiet_edit_t edit = {req->has_quiet_hours, req->quiet_hours, req->has_quiet_start,
                                    req->quiet_start_min, req->has_quiet_end,  req->quiet_end_min};
    save_req_t save = {req, push_quiet_edit_any(&edit), {0}};
    if (save.has_quiet) {
        push_quiet_t cur;
        local_mode_quiet(&cur);
        if (!push_quiet_edit(&cur, &edit, &save.quiet)) {
            ESP_LOGW(TAG, "quiet hours refused");
            return ESP_ERR_INVALID_ARG;
        }
    }
    if (req->has_notes_local || save.has_quiet) {
        esp_err_t err = run_on_internal_stack(save_job, &save);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "settings not saved: %s", esp_err_to_name(err));
            return err;
        }
    }
    if (req->has_notes_local) {
        s_notes_local = req->notes_local;
        ESP_LOGI(TAG, "notes_local %d", s_notes_local);
    }
    if (save.has_quiet) {
        taskENTER_CRITICAL(&s_quiet_mux);
        s_quiet = save.quiet;
        taskEXIT_CRITICAL(&s_quiet_mux);
        ESP_LOGI(TAG, "quiet hours %s %02d:%02d-%02d:%02d", save.quiet.on ? "on" : "off", save.quiet.start_min / 60,
                 save.quiet.start_min % 60, save.quiet.end_min / 60, save.quiet.end_min % 60);
    }
    if (req->action == LOCAL_ACTION_GROKBOT_TEST) {
        return local_mode_grokbot_test();
    }
    if (req->action == LOCAL_ACTION_VOICE_TEST) {
        return voice_client_direct_test_start();
    }
    return ESP_OK;
}

/* ---- xAI client secret ------------------------------------------------ */

esp_err_t local_mode_xai_token(char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    char *key = psram_alloc(SECRET_CAP);
    char *resp = psram_alloc(RESP_MAX);
    esp_err_t result = ESP_FAIL;
    if (key == NULL || resp == NULL) {
        result = ESP_ERR_NO_MEM;
        goto out;
    }
    if (key_store_get(KEY_SETUP_XAI_API_KEY, key, SECRET_CAP, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "xai token: no readable xai_api_key");
        result = ESP_ERR_NOT_FOUND;
        goto out;
    }
    unsigned dma_before = dma_largest();
    int64_t t0 = esp_timer_get_time();
    int status = https_post(LOCAL_XAI_SECRET_URL, key, NULL, LOCAL_XAI_SECRET_BODY, resp, RESP_MAX);
    ESP_LOGI(TAG, "xai token: status %d in %lld ms (dma largest %u -> %u)", status,
             (long long)((esp_timer_get_time() - t0) / 1000), dma_before, dma_largest());
    if (status != 200 && status != 201) {
        goto out;
    }
    cJSON *root = cJSON_Parse(resp);
    const cJSON *value = root != NULL ? cJSON_GetObjectItemCaseSensitive(root, "value") : NULL;
    if (!cJSON_IsString(value)) {
        const cJSON *secret = root != NULL ? cJSON_GetObjectItemCaseSensitive(root, "client_secret") : NULL;
        value = cJSON_IsObject(secret) ? cJSON_GetObjectItemCaseSensitive(secret, "value") : NULL;
    }
    if (cJSON_IsString(value) && value->valuestring != NULL && value->valuestring[0] != '\0' &&
        strlen(value->valuestring) < cap) {
        snprintf(out, cap, "%s", value->valuestring);
        result = ESP_OK;
    } else {
        ESP_LOGW(TAG, "xai token: no usable client secret in the answer");
    }
    if (cJSON_IsString(value) && value->valuestring != NULL) {
        key_setup_wipe(value->valuestring, strlen(value->valuestring));
    }
    cJSON_Delete(root);
out:
    wipe_free(key, SECRET_CAP);
    wipe_free(resp, RESP_MAX);
    return result;
}

/* ---- voice timers on Groky -------------------------------------------- */

/* The ids handed out here, for cancel_timer. PSRAM, made on first use; the
 * lock keeps the table whole if two tool calls ever overlap. */
static local_timer_table_t *s_timers;
static portMUX_TYPE s_timers_mux = portMUX_INITIALIZER_UNLOCKED;

static bool timers_table(void)
{
    if (s_timers == NULL) {
        local_timer_table_t *t = heap_caps_calloc(1, sizeof(*t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (t == NULL) {
            return false;
        }
        taskENTER_CRITICAL(&s_timers_mux);
        if (s_timers == NULL) {
            s_timers = t;
            t = NULL;
        }
        taskEXIT_CRITICAL(&s_timers_mux);
        free(t);
    }
    return true;
}

char *local_mode_timer_set(const char *label, int seconds, int *status)
{
    if (status != NULL) {
        *status = 0;
    }
    char *out = psram_alloc(LOCAL_TIMER_JSON_MAX);
    if (out == NULL || !timers_table()) {
        free(out);
        ESP_LOGW(TAG, "local timer: no memory");
        return NULL;
    }
    char clean[LOCAL_TIMER_LABEL_MAX];
    const char *bad = local_timer_check(label, seconds, clean, sizeof(clean));
    if (bad != NULL) {
        /* Bad arguments: 400 with {"error":..}. */
        (void)local_timer_error_json(bad, out, LOCAL_TIMER_JSON_MAX);
        if (status != NULL) {
            *status = 400;
        }
        ESP_LOGI(TAG, "local timer refused: %s", bad);
        return out;
    }
    int64_t now = (int64_t)time(NULL);
    if (now < LOCAL_TIMER_WALL_MIN) {
        /* The face counts "started_at" timers on the wall clock. */
        ESP_LOGW(TAG, "local timer: clock not set");
        free(out);
        return NULL;
    }
    char id[LOCAL_TIMER_ID_MAX];
    bool added = false;
    for (int tries = 0; tries < 4 && !added; tries++) {
        local_timer_id(esp_random(), id);
        taskENTER_CRITICAL(&s_timers_mux);
        added = local_timer_table_add(s_timers, id, clean, now + seconds);
        taskEXIT_CRITICAL(&s_timers_mux);
    }
    if (!added || local_timer_show_json(id, clean, seconds, now, out, LOCAL_TIMER_JSON_MAX) < 0 ||
        !face_submit_show(out)) {
        if (added) {
            taskENTER_CRITICAL(&s_timers_mux);
            (void)local_timer_table_remove(s_timers, id, NULL, 0);
            taskEXIT_CRITICAL(&s_timers_mux);
        }
        ESP_LOGW(TAG, "local timer: face did not take it");
        free(out);
        return NULL;
    }
    if (local_timer_set_json(id, clean, seconds, now, now, out, LOCAL_TIMER_JSON_MAX) < 0) {
        /* The countdown runs; only the model's answer is the generic one. */
        out[0] = '\0';
    }
    if (status != NULL) {
        *status = 200;
    }
    ESP_LOGI(TAG, "local timer %s set for %d s", id, seconds);
    return out;
}

/* Remove id from the table and clear it off the face (a "clear" frame
 * takes a timer off by id, ringing or not). */
static char *cancel_local_id(const char *id, const char *label, int *status)
{
    char *out = psram_alloc(LOCAL_TIMER_JSON_MAX);
    if (out == NULL) {
        return NULL;
    }
    char clear[64];
    if (local_timer_clear_json(id, clear, sizeof(clear)) < 0 || !face_submit_show(clear)) {
        ESP_LOGW(TAG, "local timer %s: face did not take the clear", id);
        free(out);
        return NULL;
    }
    (void)local_timer_cancel_json(id, label, out, LOCAL_TIMER_JSON_MAX);
    if (status != NULL) {
        *status = 200;
    }
    ESP_LOGI(TAG, "local timer %s cancelled", id);
    return out;
}

static char *miss_json(int64_t now, bool many, int *status)
{
    char *out = psram_alloc(LOCAL_TIMER_JSON_MAX);
    if (out == NULL) {
        return NULL;
    }
    local_timer_table_t snap;
    taskENTER_CRITICAL(&s_timers_mux);
    snap = *s_timers;
    taskEXIT_CRITICAL(&s_timers_mux);
    int n = local_timer_cancel_miss_json(&snap, now, many, out, LOCAL_TIMER_JSON_MAX);
    if (n < 0) {
        free(out);
        return NULL;
    }
    if (status != NULL) {
        *status = 404;
    }
    ESP_LOGI(TAG, "local timer cancel matched %s", many ? "several timers" : "nothing");
    return out;
}

char *local_mode_timer_cancel(const char *query, int *status)
{
    if (status != NULL) {
        *status = 0;
    }
    if (query == NULL || !timers_table()) {
        return NULL;
    }
    char label[LOCAL_TIMER_LABEL_MAX];
    char id[LOCAL_TIMER_ID_MAX];
    int64_t now = (int64_t)time(NULL);
    local_timer_table_t snap;
    taskENTER_CRITICAL(&s_timers_mux);
    snap = *s_timers;
    taskEXIT_CRITICAL(&s_timers_mux);
    local_timer_pick_t pick = local_timer_table_pick(&snap, query, now, id, label, sizeof(label));
    if (pick == LOCAL_TIMER_PICK_ONE) {
        taskENTER_CRITICAL(&s_timers_mux);
        (void)local_timer_table_remove(s_timers, id, NULL, 0);
        taskEXIT_CRITICAL(&s_timers_mux);
    }
    switch (pick) {
    case LOCAL_TIMER_PICK_ONE:
        return cancel_local_id(id, label, status);
    case LOCAL_TIMER_PICK_MANY:
        return miss_json(now, true, status);
    case LOCAL_TIMER_PICK_NONE:
        /* A name, or "the timer" with none running. Grok Bot does not
         * know Groky's timers. */
        return miss_json(now, false, status);
    case LOCAL_TIMER_PICK_NOT_LOCAL:
    default:
        /* An id that is not one of Groky's timers: the caller answers
         * "I could not cancel that timer". */
        return NULL;
    }
}

char *local_mode_timer_list(int *status)
{
    if (status != NULL) {
        *status = 0;
    }
    if (!timers_table()) {
        return NULL;
    }
    char *out = psram_alloc(LOCAL_TIMER_JSON_MAX);
    if (out == NULL) {
        return NULL;
    }
    int64_t now = (int64_t)time(NULL);
    local_timer_table_t snap;
    taskENTER_CRITICAL(&s_timers_mux);
    snap = *s_timers;
    taskEXIT_CRITICAL(&s_timers_mux);
    int n = local_timer_list_json(&snap, now, out, LOCAL_TIMER_JSON_MAX);
    int running = local_timer_table_running(&snap, now);
    if (n < 0) {
        free(out);
        return NULL;
    }
    if (status != NULL) {
        *status = 200;
    }
    ESP_LOGI(TAG, "list_timers answered locally, %d running", running);
    return out;
}

bool local_mode_notes_local(void)
{
    return s_notes_local;
}

char *local_mode_timer_request(const char *request, bool *handled, int *status)
{
    if (handled != NULL) {
        *handled = false;
    }
    if (request == NULL) {
        return NULL;
    }
    char target[LOCAL_TIMER_LABEL_MAX * 2];
    local_timer_req_t kind = local_timer_request_kind(request, target, sizeof(target));
    if (kind == LOCAL_TIMER_REQ_NONE) {
        return NULL;
    }
    if (handled != NULL) {
        *handled = true;
    }
    ESP_LOGI(TAG, "ask_grok_bot is a timer %s: answering locally", kind == LOCAL_TIMER_REQ_LIST ? "list" : "cancel");
    return kind == LOCAL_TIMER_REQ_LIST ? local_mode_timer_list(status) : local_mode_timer_cancel(target, status);
}
