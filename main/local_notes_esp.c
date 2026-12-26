#include "local_notes_esp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "internal_call.h"
#include "local_mode_esp.h"
#include "local_notes.h"

/* Note text is never logged: counts, sizes and status codes only. */
static const char *TAG = "notes";

#define NOTES_DIR "/storage"
/* Before 2023-11 the clock is not set: created_at 0, as the design says. */
#define NOTES_CLOCK_MIN 1700000000LL
#define ADD_JSON_MAX (LOCAL_NOTE_TEXT_BYTES * 6 + 256)
#define DELETE_JSON_MAX 128
/* Used only when the change is saved but the full answer could not be built. */
#define ADD_MIN_JSON "{\"ok\":true,\"function_call_output\":\"Noted. Confirm in a few words.\"}"
#define DELETE_MIN_JSON "{\"ok\":true}"

static SemaphoreHandle_t s_mu;
static portMUX_TYPE s_mu_init = portMUX_INITIALIZER_UNLOCKED;
static local_notes_t *s_store; /* PSRAM, loaded on first use */

static bool lock(void)
{
    if (s_mu == NULL) {
        SemaphoreHandle_t m = xSemaphoreCreateMutex();
        taskENTER_CRITICAL(&s_mu_init);
        if (s_mu == NULL) {
            s_mu = m;
            m = NULL;
        }
        taskEXIT_CRITICAL(&s_mu_init);
        if (m != NULL) {
            vSemaphoreDelete(m);
        }
    }
    return s_mu != NULL && xSemaphoreTake(s_mu, portMAX_DELAY) == pdTRUE;
}

static void unlock(void)
{
    xSemaphoreGive(s_mu);
}

static char *psram(size_t n)
{
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static char *dup_answer(const char *json, int len)
{
    if (len < 0) {
        return NULL;
    }
    char *out = malloc((size_t)len + 1);
    if (out != NULL) {
        memcpy(out, json, (size_t)len + 1);
    }
    return out;
}

/* ---- file jobs (internal stack: LittleFS reads and writes flash) ------- */

static local_notes_file_t s_load_result;

static esp_err_t load_job(void *arg)
{
    s_load_result = local_notes_file_load(NOTES_DIR, arg);
    return ESP_OK;
}

static bool s_save_ok;

static esp_err_t save_job(void *arg)
{
    s_save_ok = local_notes_file_save(NOTES_DIR, arg);
    return s_save_ok ? ESP_OK : ESP_FAIL;
}

/* Caller holds the lock. True when the store is usable. */
static bool ensure_loaded(void)
{
    if (s_store != NULL) {
        return true;
    }
    local_notes_t *s = heap_caps_calloc(1, sizeof(*s), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s == NULL) {
        return false;
    }
    local_notes_init(s);
    if (run_on_internal_stack(load_job, s) != ESP_OK) {
        free(s);
        return false;
    }
    if (s_load_result == LOCAL_NOTES_FILE_BAD || s_load_result == LOCAL_NOTES_FILE_IO) {
        ESP_LOGW(TAG, "notes store not loaded (%s)",
                 s_load_result == LOCAL_NOTES_FILE_BAD ? "bad file" : "io");
        local_notes_free(s);
        free(s);
        return false;
    }
    ESP_LOGI(TAG, "notes store loaded: %u notes%s", (unsigned)s->count,
             s_load_result == LOCAL_NOTES_FILE_MISSING ? " (new)" : "");
    s_store = s;
    return true;
}

/* Caller holds the lock. On failure the store is dropped, so the next use
 * reloads what is on flash. */
static bool save_locked(void)
{
    bool ok = run_on_internal_stack(save_job, s_store) == ESP_OK && s_save_ok;
    if (!ok) {
        ESP_LOGW(TAG, "notes store not saved");
        local_notes_free(s_store);
        free(s_store);
        s_store = NULL;
    }
    return ok;
}

static int64_t now_or_zero(void)
{
    int64_t now = (int64_t)time(NULL);
    return now >= NOTES_CLOCK_MIN ? now : 0;
}

/* ---- operations on the loaded store (caller holds the lock) ----------- */

typedef struct {
    int status;
    char *answer; /* malloc'd */
    bool store_failed;
} op_result_t;

static void op_add(const char *body, size_t len, op_result_t *r)
{
    char *text = NULL;
    int rc = local_notes_body_text(body, len, &text);
    if (rc == 400) {
        r->status = 400;
        r->answer = dup_answer("{\"error\":\"body\"}", 16);
        return;
    }
    if (rc != 0) {
        r->store_failed = true;
        return;
    }
    const local_note_t *added = NULL;
    uint64_t rnd = ((uint64_t)esp_random() << 32) | esp_random();
    local_note_result_t res = local_notes_add(s_store, text, now_or_zero(), rnd, &added);
    free(text);
    if (res == LOCAL_NOTE_EMPTY) {
        r->status = 400;
        r->answer = dup_answer("{\"error\":\"text\"}", 16);
        return;
    }
    if (res != LOCAL_NOTE_OK || added == NULL) {
        r->store_failed = true;
        return;
    }
    char *buf = psram(ADD_JSON_MAX);
    int n = buf != NULL ? local_notes_add_json(added, buf, ADD_JSON_MAX) : -1;
    /* Copy the answer before saving: a save failure drops the store. */
    r->answer = dup_answer(buf, n);
    free(buf);
    if (!save_locked()) {
        free(r->answer);
        r->answer = NULL;
        r->store_failed = true;
        return;
    }
    r->status = 201;
    if (r->answer == NULL) {
        /* Saved, but no memory for the full answer. Still a success: a NULL
         * here would report a failure for a note that was saved. */
        r->answer = dup_answer(ADD_MIN_JSON, (int)strlen(ADD_MIN_JSON));
    }
    if (r->answer == NULL) {
        r->store_failed = true;
    }
}

static void op_list(op_result_t *r)
{
    size_t cap = 1024;
    char *buf = NULL;
    int n = -1;
    for (int tries = 0; tries < 12 && n < 0; tries++) {
        free(buf);
        buf = psram(cap);
        if (buf == NULL) {
            break;
        }
        n = local_notes_list_json(s_store, buf, cap);
        cap *= 2;
    }
    r->answer = n >= 0 ? dup_answer(buf, n) : NULL;
    free(buf);
    r->status = 200;
    r->store_failed = r->answer == NULL;
}

static void op_delete(const char *id, op_result_t *r)
{
    if (!local_notes_remove(s_store, id)) {
        r->status = 404;
        r->answer = dup_answer("{\"error\":\"unknown_note\"}", 24);
        return;
    }
    char buf[DELETE_JSON_MAX];
    int n = local_notes_delete_json(id, buf, sizeof(buf));
    if (!save_locked()) {
        r->store_failed = true;
        return;
    }
    r->answer = dup_answer(buf, n);
    if (r->answer == NULL) {
        r->answer = dup_answer(DELETE_MIN_JSON, (int)strlen(DELETE_MIN_JSON));
    }
    r->status = 200;
    r->store_failed = r->answer == NULL;
}

/* ---- callers ------------------------------------------------------------ */

char *local_notes_voice(bool get, const char *path, const char *body, int *status)
{
    local_notes_call_t call = local_notes_voice_call(local_mode_notes_local(), get, path);
    if (call == LOCAL_NOTES_CALL_NONE) {
        return NULL;
    }
    if (!lock()) {
        return NULL;
    }
    op_result_t r = {0};
    if (!ensure_loaded()) {
        r.store_failed = true;
    } else if (call == LOCAL_NOTES_CALL_ADD) {
        op_add(body != NULL ? body : "", body != NULL ? strlen(body) : 0, &r);
    } else {
        op_list(&r);
    }
    size_t count = s_store != NULL ? s_store->count : 0;
    unlock();
    if (r.store_failed || r.answer == NULL) {
        free(r.answer);
        ESP_LOGW(TAG, "%s could not be answered: notes store failed", call == LOCAL_NOTES_CALL_ADD ? "note" : "read_notes");
        return NULL;
    }
    ESP_LOGI(TAG, "%s answered locally, status %d, %u notes", call == LOCAL_NOTES_CALL_ADD ? "note" : "read_notes",
             r.status, (unsigned)count);
    if (status != NULL) {
        *status = r.status;
    }
    return r.answer;
}

int local_notes_http(local_notes_http_t op, const char *body, size_t len, const char *id, char **answer)
{
    *answer = NULL;
    if (op == LOCAL_NOTES_HTTP_NONE) {
        return 404;
    }
    if (!lock()) {
        return 503;
    }
    op_result_t r = {0};
    if (!ensure_loaded()) {
        r.store_failed = true;
    } else if (op == LOCAL_NOTES_HTTP_ADD) {
        op_add(body != NULL ? body : "", len, &r);
    } else if (op == LOCAL_NOTES_HTTP_DELETE) {
        op_delete(id != NULL ? id : "", &r);
    } else {
        op_list(&r);
    }
    unlock();
    if (r.store_failed || r.answer == NULL) {
        free(r.answer);
        return 503;
    }
    *answer = r.answer;
    return r.status;
}
