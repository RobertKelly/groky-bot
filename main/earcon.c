#include "earcon.h"

#include <stdint.h>
#include <stdlib.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "audio_pipeline.h"
#include "groky.h"
#include "sounds.h"
#include "state_machine.h"
#include "ux_prefs.h"

static const char *TAG = "earcon";

static QueueHandle_t s_queue;
static int16_t *s_pcm;

static bool mic_open(void)
{
    return state_machine_state() == GROKY_STATE_LISTENING;
}

static void play(earcon_kind_t kind)
{
    if (!earcon_allowed((int)state_machine_state(), mic_open())) {
        ESP_LOGD(TAG, "earcon %d skipped: mic is open", (int)kind);
        return;
    }
    if (kind == EARCON_TIMER) {
        sounds_play_why("timer", "timer ringing");
        return;
    }
    /* A tick queued behind a reply would play after it; the new level is
     * already audible in the reply itself. */
    if (kind == EARCON_TICK && audio_pipeline_playback_busy()) {
        return;
    }
    if (s_pcm == NULL) {
        return;
    }
    int n = earcon_synth(kind, ux_prefs()->earcon_level, s_pcm, EARCON_MAX_SAMPLES);
    if (n > 0) {
        (void)audio_pipeline_write(s_pcm, (size_t)n, 200);
    }
}

static void earcon_task(void *arg)
{
    (void)arg;
    while (true) {
        uint8_t kind = 0;
        if (xQueueReceive(s_queue, &kind, portMAX_DELAY) == pdTRUE) {
            play((earcon_kind_t)kind);
        }
    }
}

void earcon_start(void)
{
    if (s_queue != NULL) {
        return;
    }
    s_pcm = heap_caps_malloc(EARCON_MAX_SAMPLES * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_pcm == NULL) {
        s_pcm = malloc(EARCON_MAX_SAMPLES * sizeof(int16_t));
    }
    s_queue = xQueueCreate(8, sizeof(uint8_t));
    if (s_queue == NULL) {
        ESP_LOGE(TAG, "queue failed");
        return;
    }
    /* Internal stack: the timer sound is read from LittleFS, and a flash
     * read with the cache off cannot run on a PSRAM stack. Priority 2,
     * under the audio, wake and state tasks. */
    if (xTaskCreate(earcon_task, "earcon", 4096, NULL, 2, NULL) != pdPASS) {
        ESP_LOGE(TAG, "task failed");
        vQueueDelete(s_queue);
        s_queue = NULL;
    }
}

bool earcon_post(earcon_kind_t kind)
{
    uint8_t k = (uint8_t)kind;
    if (s_queue == NULL || kind == EARCON_NONE) {
        return false;
    }
    return xQueueSend(s_queue, &k, 0) == pdTRUE;
}
