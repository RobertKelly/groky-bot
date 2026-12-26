#include "tz_setting_esp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

#include "face.h"
#include "internal_call.h"

static const char *TAG = "tz";

/* The local mode namespace; a key of its own (never erased, only set). */
#define NS_TZ "groky_local"
#define NVS_TZ_NAME "tz_name"

static tz_state_t s_state; /* unset (UTC) until a zone is loaded or set */
static SemaphoreHandle_t s_lock;
static StaticSemaphore_t s_lock_buf;

static void lock(void)
{
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
}

static void unlock(void)
{
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

/* setenv("TZ") + tzset(): every localtime_r user (quiet hours, alarms, the
 * face clock) follows from here. Caller holds the lock. */
static void apply_locked(void)
{
    if (s_state.set) {
        setenv("TZ", s_state.posix, 1);
    } else {
        unsetenv("TZ");
    }
    tzset();
}

/* ---- NVS (on an internal stack: NVS disables the flash cache) ---------- */

typedef struct {
    char name[TZ_NAME_MAX];
    bool found;
} tz_nvs_job_t;

static esp_err_t load_job(void *arg)
{
    tz_nvs_job_t *job = arg;
    job->found = false;
    job->name[0] = '\0';
    nvs_handle_t h;
    if (nvs_open(NS_TZ, NVS_READONLY, &h) != ESP_OK) {
        return ESP_OK; /* nothing saved yet */
    }
    size_t len = sizeof(job->name);
    if (nvs_get_str(h, NVS_TZ_NAME, job->name, &len) == ESP_OK) {
        job->found = true;
    } else {
        job->name[0] = '\0';
    }
    nvs_close(h);
    return ESP_OK;
}

static esp_err_t save_job(void *arg)
{
    const tz_nvs_job_t *job = arg;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS_TZ, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    /* Unset is stored as "", never by erasing anything. */
    err = nvs_set_str(h, NVS_TZ_NAME, job->name);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

void tz_setting_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
    }
    tz_nvs_job_t job;
    memset(&job, 0, sizeof(job));
    (void)run_on_internal_stack(load_job, &job);
    lock();
    tz_state_load(job.found ? job.name : NULL, &s_state);
    apply_locked();
    if (s_state.set) {
        ESP_LOGI(TAG, "time zone %s (%s)", s_state.name, s_state.posix);
    } else if (job.found && job.name[0] != '\0') {
        ESP_LOGW(TAG, "saved time zone no longer resolves; using UTC");
    } else {
        ESP_LOGI(TAG, "no time zone set: UTC");
    }
    unlock();
}

esp_err_t tz_setting_change(const char *input, tz_resolve_t *result)
{
    tz_state_t next;
    lock();
    tz_resolve_t r = tz_state_update(&s_state, input, &next);
    if (result != NULL) {
        *result = r;
    }
    if (r == TZ_RESOLVE_INVALID) {
        unlock();
        return ESP_ERR_INVALID_ARG;
    }
    tz_nvs_job_t job;
    memset(&job, 0, sizeof(job));
    snprintf(job.name, sizeof(job.name), "%s", next.set ? next.name : "");
    esp_err_t err = run_on_internal_stack(save_job, &job);
    if (err != ESP_OK) {
        unlock();
        ESP_LOGW(TAG, "time zone save: %s", esp_err_to_name(err));
        return err;
    }
    s_state = next;
    apply_locked();
    if (s_state.set) {
        ESP_LOGI(TAG, "time zone set to %s (%s)", s_state.name, s_state.posix);
    } else {
        ESP_LOGI(TAG, "time zone cleared: UTC");
    }
    unlock();
    face_clock_resync();
    return ESP_OK;
}

void tz_setting_get(tz_state_t *out)
{
    if (out == NULL) {
        return;
    }
    lock();
    *out = s_state;
    unlock();
}

/* Local time now, its abbreviation and offset. Caller holds the lock, so
 * TZ cannot change between localtime_r and reading tzname. */
static bool local_now_locked(time_t utc, struct tm *local, char *abbr, size_t abbr_cap, long *offset)
{
    abbr[0] = '\0';
    *offset = 0;
    if (localtime_r(&utc, local) == NULL) {
        return false;
    }
    /* newlib's struct tm has no tm_zone: tzname holds both names. */
    const char *name = tzname[local->tm_isdst > 0 ? 1 : 0];
    snprintf(abbr, abbr_cap, "%s", s_state.set && name != NULL ? name : "UTC");
    *offset = tz_tm_offset(local, (int64_t)utc);
    return true;
}

bool tz_setting_time_answer(time_t utc, char *out, size_t cap)
{
    struct tm local;
    char abbr[TZ_ABBR_MAX];
    long offset = 0;
    char name[TZ_NAME_MAX];
    lock();
    bool set = s_state.set;
    snprintf(name, sizeof(name), "%s", s_state.name);
    bool ok = local_now_locked(utc, &local, abbr, sizeof(abbr), &offset);
    unlock();
    if (!ok && set) {
        if (out != NULL && cap > 0) {
            out[0] = '\0';
        }
        return false;
    }
    return tz_time_answer((int64_t)utc, ok ? &local : NULL, abbr, offset, set, name, out, cap);
}

int tz_setting_status_json(char *out, size_t cap)
{
    struct tm local;
    char abbr[TZ_ABBR_MAX];
    long offset = 0;
    time_t now = time(NULL);
    lock();
    tz_state_t st = s_state;
    bool ok = local_now_locked(now, &local, abbr, sizeof(abbr), &offset);
    unlock();
    return tz_status_json(st.name, st.posix, st.set, (int64_t)now, ok ? &local : NULL, abbr, offset, out, cap);
}
