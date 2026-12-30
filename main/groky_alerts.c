#include "groky_alerts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"

#include "alarm_store.h"
#include "groky.h"
#include "bot_style.h"
#include "earcon.h"
#include "face_gesture.h"
#include "face_player.h"
#include "internal_call.h"

static const char *TAG = "groky_alerts";

#define ALARM_NVS_NS "groky_alarm"
#define ALARM_NVS_KEY "state"

typedef enum {
    WORK_SAVE_ALARMS = 1,
} work_kind_t;

typedef struct {
    uint8_t kind;
} work_t;

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static QueueHandle_t s_work;
static bool s_started;

/* Keep alarm and bot-look state in PSRAM rather than internal DMA .bss. */
typedef struct {
    alarm_store_t alarms;
    bot_pulse_t pulse;
} groky_alerts_state_t;

static groky_alerts_state_t *s_state;

/* Guarded by s_lock. */
static bool s_recovered;
static int s_take_cursor;
static bool s_look_req;
static uint32_t s_look_rgb;
static bool s_look_has_color;
static int s_look_shape;
static bool s_look_on;
static int64_t s_last_alarm_tick_ms;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static const char *jstr(const cJSON *root, const char *key)
{
    const cJSON *item = root != NULL ? cJSON_GetObjectItemCaseSensitive(root, key) : NULL;
    return (cJSON_IsString(item) && item->valuestring != NULL) ? item->valuestring : NULL;
}

static void post_work(work_kind_t kind)
{
    work_t w = {.kind = (uint8_t)kind};
    if (s_work == NULL || xQueueSend(s_work, &w, 0) != pdTRUE) {
        ESP_LOGW(TAG, "work %d dropped", (int)kind);
    }
}

/* ---- persistence (worker) ------------------------------------------------ */

typedef struct {
    const uint8_t *blob;
    size_t len;
} alarm_nvs_job_t;

static esp_err_t write_alarms_nvs(void *arg)
{
    const alarm_nvs_job_t *job = arg;
    nvs_handle_t h;
    esp_err_t err = job->len > 0 ? nvs_open(ALARM_NVS_NS, NVS_READWRITE, &h) : ESP_ERR_INVALID_SIZE;
    if (err == ESP_OK) {
        err = nvs_set_blob(h, ALARM_NVS_KEY, job->blob, job->len);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    return err;
}

static void save_alarms(void)
{
    if (s_state == NULL) {
        return;
    }
    /* Keep the 1 KiB NVS blob in internal RAM so flash writes with the
     * cache disabled never read from PSRAM. */
    uint8_t *blob = heap_caps_malloc(ALARM_BLOB_MAX, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (blob == NULL) {
        taskENTER_CRITICAL(&s_lock);
        s_state->alarms.dirty = true;
        taskEXIT_CRITICAL(&s_lock);
        ESP_LOGW(TAG, "alarm save: internal blob alloc failed");
        return;
    }
    taskENTER_CRITICAL(&s_lock);
    size_t len = alarm_store_encode(&s_state->alarms, blob, ALARM_BLOB_MAX);
    s_state->alarms.dirty = false;
    taskEXIT_CRITICAL(&s_lock);
    alarm_nvs_job_t job = {.blob = blob, .len = len};
    /* Worker stack is in PSRAM; run the rare NVS write on a short-lived internal stack. */
    esp_err_t err = ESP_FAIL;
    for (int attempt = 0; attempt < 3; attempt++) {
        err = run_on_internal_stack(write_alarms_nvs, &job);
        if (err == ESP_OK || err != ESP_ERR_NO_MEM) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    free(blob);
    if (err != ESP_OK) {
        taskENTER_CRITICAL(&s_lock);
        s_state->alarms.dirty = true;
        taskEXIT_CRITICAL(&s_lock);
        ESP_LOGW(TAG, "alarm save: %s", esp_err_to_name(err));
    }
}

static void load_alarms(void)
{
    if (s_state == NULL) {
        return;
    }
    /* Internal RAM buffer for NVS flash read (short-lived, freed right after decode). */
    uint8_t *blob = heap_caps_malloc(ALARM_BLOB_MAX, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    alarm_store_init(&s_state->alarms);
    nvs_handle_t h;
    if (blob != NULL && nvs_open(ALARM_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t len = ALARM_BLOB_MAX;
        if (nvs_get_blob(h, ALARM_NVS_KEY, blob, &len) == ESP_OK &&
            !alarm_store_decode(&s_state->alarms, blob, len)) {
            ESP_LOGW(TAG, "alarm blob rejected (%u bytes), starting empty", (unsigned)len);
        }
        nvs_close(h);
    }
    free(blob);
    ESP_LOGI(TAG, "%d alarms loaded", alarm_store_alarm_count(&s_state->alarms));
}

static void worker(void *arg)
{
    (void)arg;
    while (true) {
        work_t w;
        if (xQueueReceive(s_work, &w, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (w.kind == WORK_SAVE_ALARMS) {
            save_alarms();
        }
    }
}

void groky_alerts_start(void)
{
    if (s_started) {
        return;
    }
    s_state = heap_caps_calloc(1, sizeof(*s_state), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_state == NULL) {
        ESP_LOGE(TAG, "state alloc failed");
        return;
    }
    bot_pulse_init(&s_state->pulse);
    load_alarms();
    s_work = xQueueCreate(8, sizeof(work_t));
    /* Stack in PSRAM; rare NVS writes hop onto run_on_internal_stack(). */
    if (s_work == NULL ||
        xTaskCreatePinnedToCoreWithCaps(worker, "groky_alerts", 4096, NULL, 2, NULL, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "worker failed");
    }
    s_started = true;
}

/* ---- bot look ------------------------------------------------------------ */

void groky_alerts_bot_look_json(const cJSON *root)
{
    uint32_t rgb = 0;
    bool has_color = bot_style_parse_color(jstr(root, "color"), &rgb);
    int shape = bot_style_shape(jstr(root, "shape"));
    if (!has_color && shape < 0) {
        return;
    }
    taskENTER_CRITICAL(&s_lock);
    s_look_req = true;
    s_look_rgb = rgb;
    s_look_has_color = has_color;
    s_look_shape = shape;
    taskEXIT_CRITICAL(&s_lock);
}

/* ---- alarms -------------------------------------------------------------- */

void groky_alerts_timer_saved(const char *id, int64_t target_epoch, int seconds)
{
    if (s_state == NULL) {
        return;
    }
    taskENTER_CRITICAL(&s_lock);
    bool ok = alarm_store_timer_set(&s_state->alarms, id, target_epoch, seconds);
    taskEXIT_CRITICAL(&s_lock);
    if (ok) {
        post_work(WORK_SAVE_ALARMS);
    }
}

void groky_alerts_timer_cleared(const char *id)
{
    if (s_state == NULL) {
        return;
    }
    taskENTER_CRITICAL(&s_lock);
    bool ok = alarm_store_timer_clear(&s_state->alarms, id);
    taskEXIT_CRITICAL(&s_lock);
    if (ok) {
        post_work(WORK_SAVE_ALARMS);
    }
}

void groky_alerts_timers_cleared(void)
{
    if (s_state == NULL) {
        return;
    }
    bool any = false;
    taskENTER_CRITICAL(&s_lock);
    for (int i = 0; i < ALARM_MAX_TIMERS; i++) {
        any = any || s_state->alarms.timers[i].active;
    }
    alarm_store_timer_clear_all(&s_state->alarms);
    taskEXIT_CRITICAL(&s_lock);
    if (any) {
        post_work(WORK_SAVE_ALARMS);
    }
}

bool groky_alerts_take_timer(char *id, size_t id_len, int64_t *target_epoch, int *seconds)
{
    if (s_state == NULL) {
        return false;
    }
    bool got = false;
    taskENTER_CRITICAL(&s_lock);
    while (s_recovered && s_take_cursor < ALARM_MAX_TIMERS && !got) {
        const alarm_timer_t *t = alarm_store_timer_at(&s_state->alarms, s_take_cursor++);
        if (t != NULL) {
            size_t n = 0;
            if (id != NULL && id_len > 0) {
                while (t->id[n] != '\0' && n + 1 < id_len) {
                    id[n] = t->id[n];
                    n++;
                }
                id[n] = '\0';
            }
            *target_epoch = t->target_epoch;
            *seconds = (int)t->seconds;
            got = true;
        }
    }
    taskEXIT_CRITICAL(&s_lock);
    return got;
}

static void tick_alarms(void)
{
    int64_t ms = now_ms();
    if (ms - s_last_alarm_tick_ms < 1000) {
        return;
    }
    s_last_alarm_tick_ms = ms;
    time_t wall = time(NULL);
    struct tm parts;
    if (!alarm_clock_valid((int64_t)wall) || localtime_r(&wall, &parts) == NULL) {
        return;
    }
    alarm_now_t now = alarm_now_make((int64_t)wall, parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday,
                                     parts.tm_wday, parts.tm_hour, parts.tm_min);
    taskENTER_CRITICAL(&s_lock);
    if (!s_recovered) {
        /* First valid clock since boot: drop what ended long ago. */
        (void)alarm_store_recover(&s_state->alarms, now.epoch);
        s_recovered = true;
        s_take_cursor = 0;
    }
    alarm_event_t ev = alarm_store_tick(&s_state->alarms, &now);
    bool dirty = s_state->alarms.dirty;
    taskEXIT_CRITICAL(&s_lock);
    if (ev == ALARM_EV_FIRE) {
        ESP_LOGI(TAG, "alarm ringing");
        earcon_post(EARCON_TIMER);
    } else if (ev == ALARM_EV_TIMEOUT) {
        ESP_LOGI(TAG, "alarm stopped after %d s unanswered", ALARM_RING_TIMEOUT_S);
    }
    if (dirty) {
        post_work(WORK_SAVE_ALARMS);
    }
}

/* ---- LVGL tick and gestures --------------------------------------------- */

static void tick_look(int voice_state)
{
    bool req = false;
    uint32_t rgb = 0;
    bool has_color = false;
    int shape = -1;
    taskENTER_CRITICAL(&s_lock);
    if (s_look_req) {
        req = true;
        rgb = s_look_rgb;
        has_color = s_look_has_color;
        shape = s_look_shape;
        s_look_req = false;
    }
    taskEXIT_CRITICAL(&s_lock);
    int64_t ms = now_ms();
    if (req) {
        face_player_look_override(has_color ? bot_style_face_color(rgb) : NULL,
                                  shape >= 0 ? face_shape_name(shape) : NULL);
        bot_pulse_begin(&s_state->pulse, has_color ? rgb : 0, shape, ms);
        s_look_on = true;
    }
    int phase = voice_state <= GROKY_STATE_SPEAKING ? voice_state : GROKY_STATE_IDLE;
    if (bot_pulse_step(&s_state->pulse, phase, ms) == BOT_PULSE_RESTORE || (s_look_on && !bot_pulse_active(&s_state->pulse))) {
        face_player_look_restore();
        s_look_on = false;
    }
}

void groky_alerts_tick(int voice_state, groky_alerts_view_t *view)
{
    if (s_state == NULL) {
        if (view != NULL) {
            memset(view, 0, sizeof(*view));
        }
        return;
    }
    if (!s_started || view == NULL) {
        return;
    }
    memset(view, 0, sizeof(*view));
    tick_alarms();
    tick_look(voice_state);
    taskENTER_CRITICAL(&s_lock);
    view->alarm_ringing = alarm_store_ringing(&s_state->alarms);
    taskEXIT_CRITICAL(&s_lock);
}

bool groky_alerts_alarm_ringing(void)
{
    if (s_state == NULL) {
        return false;
    }
    taskENTER_CRITICAL(&s_lock);
    bool ringing = alarm_store_ringing(&s_state->alarms);
    taskEXIT_CRITICAL(&s_lock);
    return ringing;
}

bool groky_alerts_tap(int voice_state)
{
    (void)voice_state;
    if (s_state == NULL) {
        return false;
    }
    time_t wall = time(NULL);
    taskENTER_CRITICAL(&s_lock);
    bool snoozed = alarm_store_snooze(&s_state->alarms, (int64_t)wall);
    taskEXIT_CRITICAL(&s_lock);
    if (snoozed) {
        ESP_LOGI(TAG, "tap snoozes the alarm %d min", ALARM_SNOOZE_S / 60);
        post_work(WORK_SAVE_ALARMS);
        return true;
    }
    return false;
}

static bool dismiss_alarm(const char *why)
{
    taskENTER_CRITICAL(&s_lock);
    bool done = alarm_store_dismiss(&s_state->alarms);
    taskEXIT_CRITICAL(&s_lock);
    if (done) {
        ESP_LOGI(TAG, "%s dismisses the alarm", why);
        post_work(WORK_SAVE_ALARMS);
    }
    return done;
}

bool groky_alerts_double_tap(int voice_state)
{
    (void)voice_state;
    if (s_state == NULL) {
        return false;
    }
    return dismiss_alarm("double tap");
}

bool groky_alerts_long_press(void)
{
    if (s_state == NULL) {
        return false;
    }
    return dismiss_alarm("long press");
}

/* ---- voice tools ----------------------------------------------------------- */

tool_plan_t *groky_alerts_tool_plan(const char *name, const cJSON *args, const char **error)
{
    *error = NULL;
    if (tool_plan_lookup(name) == TOOL_PLAN_NONE) {
        return NULL;
    }
    tool_plan_t *plan = calloc(1, sizeof(*plan));
    if (plan == NULL) {
        *error = "{\"ok\":false,\"error\":\"memory\"}";
        return NULL;
    }
    tool_args_t a = {
        .bot = jstr(args, "bot"),
        .request = jstr(args, "request"),
        .text = jstr(args, "text"),
        .when = jstr(args, "when"),
    };
    if (!tool_plan_make(name, &a, plan)) {
        *error = plan->error != NULL ? plan->error : "{\"ok\":false,\"error\":\"arguments\"}";
        free(plan);
        return NULL;
    }
    return plan;
}

void groky_alerts_tool_result(const char *path, bool get, int status, const char *response, char *out, size_t out_len)
{
    (void)path;
    (void)get;
    bool ok = status >= 200 && status < 300 && response != NULL;
    cJSON *root = response != NULL ? cJSON_Parse(response) : NULL;
    const char *fn = jstr(root, "function_call_output");
    if (ok && fn != NULL && fn[0] != '\0') {
        snprintf(out, out_len, "%s", fn);
    } else if (ok) {
        snprintf(out, out_len, "%s", response);
    } else {
        snprintf(out, out_len, "That did not work. Say that briefly.");
    }
    cJSON_Delete(root);
}
