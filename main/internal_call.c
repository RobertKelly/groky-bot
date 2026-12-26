#include "internal_call.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

typedef struct {
    esp_err_t (*fn)(void *);
    void *arg;
    esp_err_t result;
    SemaphoreHandle_t done;
} internal_job_t;

static void internal_job(void *arg)
{
    internal_job_t *job = arg;
    job->result = job->fn(job->arg);
    xSemaphoreGive(job->done);
    vTaskDelete(NULL);
}

esp_err_t run_on_internal_stack(esp_err_t (*fn)(void *), void *arg)
{
    internal_job_t job = {
        .fn = fn,
        .arg = arg,
        .result = ESP_FAIL,
        .done = xSemaphoreCreateBinary(),
    };
    if (job.done == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(internal_job, "intcall", 8192, &job, 4, NULL) != pdPASS) {
        vSemaphoreDelete(job.done);
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(job.done, portMAX_DELAY);
    vSemaphoreDelete(job.done);
    return job.result;
}
