#include "cpu_watch.h"

#include <stdio.h>
#include <string.h>

#include "driver/gptimer.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

/* Core 0 sampler: a gptimer interrupt every 7.3 ms, allocated on core 0,
 * so it keeps sampling while a task hogs core 0 and IDLE0 is starved.
 *
 * Run from the FreeRTOS tick hook, in flash, it would panic with a Cache
 * error while a flash access has the cache off. The ISR path is
 * IRAM code and DRAM data only, and the gptimer interrupt is not cache-safe
 * (CONFIG_GPTIMER_ISR_CACHE_SAFE is off), so it is held off while the cache
 * is off. It keeps the handle as a number and never dereferences it, since
 * a TCB can live in PSRAM. Names come from the report task, which matches
 * handles against xTaskGetHandle on known names, so a deleted task's stale
 * handle is never read.
 *
 * The LVGL tick esp_timer fires in phase with the 10 ms tick. 7.3 ms walks
 * across it. */

static const char *TAG = "cpu0";
static DRAM_ATTR cpu_watch_t s_watch;
static DRAM_ATTR portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static DRAM_ATTR TaskHandle_t s_idle0;

static IRAM_ATTR bool on_sample(gptimer_handle_t timer, const gptimer_alarm_event_data_t *edata, void *ctx)
{
    TaskHandle_t h = xTaskGetCurrentTaskHandleForCore(0);
    bool idle = h == NULL || h == s_idle0;
    portENTER_CRITICAL_ISR(&s_mux);
    cpu_watch_sample(&s_watch, (uintptr_t)h, idle);
    portEXIT_CRITICAL_ISR(&s_mux);
    (void)timer;
    (void)edata;
    (void)ctx;
    return false;
}

static const char *const KNOWN[] = {
    "lvgl", "audio", "face", "wake", "voice", "grok", "state", "ui",
    "sounds", "player", "console", "net", "http", "httpd", "esp_timer", "ipc0", "ipc1",
    "tiT", "sys_evt", "sdio_read", "sdio_write", "sdio_rx", "sdio_process_rx", "wifi", "ota",
    "cpu0watch", "main", "IDLE1",
};
#define KNOWN_N ((int)(sizeof(KNOWN) / sizeof(KNOWN[0])))
static TaskHandle_t s_known[KNOWN_N];

void cpu_watch_copy(cpu_watch_t *out)
{
    if (out == NULL) {
        return;
    }
    portENTER_CRITICAL(&s_mux);
    *out = s_watch;
    portEXIT_CRITICAL(&s_mux);
}

uint32_t cpu_watch_seq(void)
{
    uint32_t total;
    portENTER_CRITICAL(&s_mux);
    total = s_watch.total;
    portEXIT_CRITICAL(&s_mux);
    return total;
}

static void refresh_known(void)
{
    int i;
    for (i = 0; i < KNOWN_N; i++) {
        s_known[i] = xTaskGetHandle(KNOWN[i]);
    }
}

static void name_of(uintptr_t id, char *out, uint32_t out_len)
{
    int i;
    if (id == 0) {
        snprintf(out, out_len, "irq");
        return;
    }
    for (i = 0; i < KNOWN_N; i++) {
        if (s_known[i] != NULL && (uintptr_t)s_known[i] == id) {
            snprintf(out, out_len, "%s", KNOWN[i]);
            return;
        }
    }
    snprintf(out, out_len, "task%04lx", (unsigned long)(id & 0xffffu));
}

static void report_task(void *arg)
{
    int64_t last_us = esp_timer_get_time();
    (void)arg;
    while (true) {
        static cpu_watch_t win;
        char name[CPU_WATCH_NAME];
        char line[200];
        uintptr_t id = 0;
        uint32_t ticks = 0;
        bool stall;
        vTaskDelay(pdMS_TO_TICKS(500));
        portENTER_CRITICAL(&s_mux);
        stall = cpu_watch_take_stall(&s_watch, &id, &ticks);
        portEXIT_CRITICAL(&s_mux);
        if (stall) {
            refresh_known();
            name_of(id, name, sizeof(name));
            ESP_LOGW(TAG, "core 0 went %lu ms without idle, mostly %s", (unsigned long)CPU_WATCH_MS(ticks), name);
        }
        if (esp_timer_get_time() - last_us >= (int64_t)CPU_WATCH_REPORT_MS * 1000) {
            last_us = esp_timer_get_time();
            portENTER_CRITICAL(&s_mux);
            cpu_watch_take_window(&s_watch, &win);
            portEXIT_CRITICAL(&s_mux);
            refresh_known();
            cpu_watch_format(&win, name_of, line, sizeof(line));
            ESP_LOGI(TAG, "%s", line);
        }
    }
}

/* The gptimer interrupt lands on the core that registers the callback,
 * so this runs pinned to core 0 and then exits. */
static void setup_task(void *arg)
{
    gptimer_handle_t timer = NULL;
    gptimer_config_t cfg = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000,
    };
    gptimer_event_callbacks_t cbs = {
        .on_alarm = on_sample,
    };
    gptimer_alarm_config_t alarm = {
        .alarm_count = CPU_WATCH_SAMPLE_US,
        .reload_count = 0,
        .flags.auto_reload_on_alarm = true,
    };
    esp_err_t err = gptimer_new_timer(&cfg, &timer);
    if (err == ESP_OK) {
        err = gptimer_register_event_callbacks(timer, &cbs, NULL);
    }
    if (err == ESP_OK) {
        err = gptimer_set_alarm_action(timer, &alarm);
    }
    if (err == ESP_OK) {
        err = gptimer_enable(timer);
    }
    if (err == ESP_OK) {
        err = gptimer_start(timer);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "sampler timer not started: %s", esp_err_to_name(err));
    } else if (xTaskCreatePinnedToCoreWithCaps(report_task, "cpu0watch", 3072, NULL, 2, NULL, 1,
                                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW(TAG, "report task not started");
    } else {
        ESP_LOGI(TAG, "sampling core 0 every %u us from IRAM, snapshot every %u s",
                 (unsigned)CPU_WATCH_SAMPLE_US, (unsigned)(CPU_WATCH_REPORT_MS / 1000));
    }
    (void)arg;
    vTaskDeleteWithCaps(NULL);
}

void cpu_watch_start(void)
{
    cpu_watch_reset(&s_watch);
    s_idle0 = xTaskGetIdleTaskHandleForCore(0);
    if (xTaskCreatePinnedToCoreWithCaps(setup_task, "cpu0setup", 3072, NULL, 5, NULL, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW(TAG, "sampler setup task not started");
    }
}
