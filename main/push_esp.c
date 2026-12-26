#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "earcon.h"
#include "face_ux.h"
#include "grokbot_voice.h"
#include "voice_client.h"

static const char *TAG = "push";

static push_queue_t *s_queue;
static StaticSemaphore_t s_mu_buf;
static SemaphoreHandle_t s_mu;
static TaskHandle_t s_task;

static bool quiet_now(void)
{
    push_quiet_t q;
    local_mode_quiet(&q);
    time_t wall = time(NULL);
    struct tm parts;
    bool valid = wall > 1700000000 && localtime_r(&wall, &parts) != NULL;
    int minute = valid ? parts.tm_hour * 60 + parts.tm_min : -1;
    return push_quiet_now(&q, valid, minute) || face_ux_dnd();
}

bool push_esp_quiet_now(void)
{
    return quiet_now();
}

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void push_task(void *arg)
{
    (void)arg;
    push_item_t *item = heap_caps_malloc(sizeof(*item), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    while (item != NULL) {
        if (push_esp_pending() == 0) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000));
            continue;
        }
        push_in_t in = {
            .conversation = voice_client_conversation_active(),
            .quiet = quiet_now(),
        };
        xSemaphoreTake(s_mu, portMAX_DELAY);
        push_act_t act = push_step_take(s_queue, &in, now_ms(), item);
        esp_err_t err = ESP_OK;
        bool back = false;
        if (act == PUSH_ACT_SPEAK) {
            err = voice_client_submit_push(item->text);
            back = err == ESP_ERR_NOT_FINISHED && push_put_back(s_queue, item, now_ms());
        }
        xSemaphoreGive(s_mu);
        if (act == PUSH_ACT_CHIME) {
            ESP_LOGI(TAG, "pushed line: chime first");
            (void)earcon_post(EARCON_NOTIFY);
        } else if (act == PUSH_ACT_SPEAK && back) {
            ESP_LOGI(TAG, "pushed line waits for a clear moment");
        } else if (act == PUSH_ACT_SPEAK) {
            ESP_LOGI(TAG, "pushed line spoken: %s", esp_err_to_name(err));
        } else if (act == PUSH_ACT_DROP_STALE) {
            ESP_LOGW(TAG, "pushed line expired before a clear moment, dropped");
        } else if (act == PUSH_ACT_DROP_QUIET) {
            ESP_LOGI(TAG, "pushed line dropped: quiet hours began while it waited");
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    ESP_LOGE(TAG, "no memory for the push line");
    vTaskSuspend(NULL);
}

void push_esp_start(void)
{
    if (s_mu != NULL) {
        return;
    }
    s_queue = heap_caps_calloc(1, sizeof(*s_queue), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_queue == NULL) {
        ESP_LOGE(TAG, "no memory for pushed lines");
        return;
    }
    push_queue_init(s_queue);
    s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
    if (xTaskCreatePinnedToCoreWithCaps(push_task, "push", 6144, NULL, 3, &s_task, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "push task not started");
        s_task = NULL;
    }
}

push_admit_t push_esp_submit(const char *line, bool urgent, int ttl_s)
{
    if (s_mu == NULL || s_queue == NULL || s_task == NULL) {
        return PUSH_ADMIT_BAD;
    }
    bool quiet = quiet_now();
    xSemaphoreTake(s_mu, portMAX_DELAY);
    push_admit_t a = push_admit(s_queue, line, urgent, quiet, ttl_s, now_ms());
    xSemaphoreGive(s_mu);
    ESP_LOGI(TAG, "pushed line%s: %s", urgent ? " (urgent)" : "", push_admit_name(a));
    if (a == PUSH_ADMIT_OK) {
        xTaskNotifyGive(s_task);
    }
    return a;
}

int push_esp_pending(void)
{
    if (s_mu == NULL || s_queue == NULL) {
        return 0;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int n = push_pending(s_queue);
    xSemaphoreGive(s_mu);
    return n;
}
