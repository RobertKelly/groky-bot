#include "bot_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"

#include "bot_avatar.h"
#include "groky_panel.h"
#include "internal_call.h"

static const char *TAG = "bots";

#define BOTS_JSON "/storage/bots.json"
#define BOTS_JSON_TMP "/storage/bots.tmp"
#define BOTS_AVATAR_DIR "/storage/bots"

static SemaphoreHandle_t s_mu;
static portMUX_TYPE s_mu_init = portMUX_INITIALIZER_UNLOCKED;
static bot_registry_t *s_reg;
static uint8_t *s_face;
static uint8_t *s_ring[BOT_REG_MAX];
static int s_face_px;
static int s_ring_px;
static bool s_dirty;
static bool s_loaded;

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
    if (s_mu != NULL) {
        xSemaphoreGive(s_mu);
    }
}

static void *psram(size_t n)
{
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static int64_t now_epoch(void)
{
    time_t t = time(NULL);
    return t > 1700000000 ? (int64_t)t : 0;
}

static void sha_hex(const uint8_t *data, size_t n, char out[BOT_SHA_HEX])
{
    uint8_t dig[32];
    mbedtls_sha256(data, n, dig, 0);
    for (int i = 0; i < 32; i++) {
        snprintf(out + i * 2, 3, "%02x", dig[i]);
    }
}

static void avatar_path(char *out, size_t cap, const char *id)
{
    snprintf(out, cap, "%s/%s.img", BOTS_AVATAR_DIR, id);
}

typedef struct {
    const char *path;
    const void *data;
    size_t len;
    bool ok;
} file_job_t;

static esp_err_t write_job(void *arg)
{
    file_job_t *job = arg;
    FILE *f = fopen(job->path, "wb");
    job->ok = false;
    if (f == NULL) {
        return ESP_FAIL;
    }
    job->ok = fwrite(job->data, 1, job->len, f) == job->len && fflush(f) == 0;
    fclose(f);
    return job->ok ? ESP_OK : ESP_FAIL;
}

static bool write_file(const char *path, const void *data, size_t len)
{
    file_job_t job = {.path = path, .data = data, .len = len, .ok = false};
    return run_on_internal_stack(write_job, &job) == ESP_OK && job.ok;
}

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    bool ok;
} read_job_t;

static esp_err_t read_json_job(void *arg)
{
    read_job_t *job = arg;
    FILE *f = fopen(BOTS_JSON, "rb");
    job->ok = false;
    job->len = 0;
    if (f == NULL) {
        job->ok = true;
        return ESP_OK;
    }
    job->len = fread(job->buf, 1, job->cap - 1, f);
    job->ok = !ferror(f);
    fclose(f);
    job->buf[job->len] = '\0';
    return job->ok ? ESP_OK : ESP_FAIL;
}

typedef struct {
    const char *path;
    uint8_t *buf;
    size_t cap;
    size_t len;
    bool exists;
    bool ok;
} blob_job_t;

static esp_err_t read_blob_job(void *arg)
{
    blob_job_t *job = arg;
    FILE *f = fopen(job->path, "rb");
    job->ok = false;
    job->exists = false;
    job->len = 0;
    if (f == NULL) {
        job->ok = true;
        return ESP_OK;
    }
    job->exists = true;
    if (job->buf != NULL && job->cap > 0) {
        job->len = fread(job->buf, 1, job->cap, f);
        job->ok = !ferror(f);
    } else {
        job->ok = true;
    }
    fclose(f);
    return job->ok ? ESP_OK : ESP_FAIL;
}

static bool file_exists(const char *path)
{
    blob_job_t job = {.path = path, .buf = NULL, .cap = 0, .len = 0, .exists = false, .ok = false};
    return run_on_internal_stack(read_blob_job, &job) == ESP_OK && job.ok && job.exists;
}

static bool read_blob(const char *path, uint8_t *buf, size_t cap, size_t *len)
{
    blob_job_t job = {.path = path, .buf = buf, .cap = cap, .len = 0, .exists = false, .ok = false};
    if (run_on_internal_stack(read_blob_job, &job) != ESP_OK || !job.ok || !job.exists) {
        return false;
    }
    if (len != NULL) {
        *len = job.len;
    }
    return true;
}

static esp_err_t mkdir_job(void *arg)
{
    (void)arg;
    (void)mkdir(BOTS_AVATAR_DIR, 0755);
    return ESP_OK;
}

typedef struct {
    const char *from;
    const char *to;
    bool ok;
} rename_job_t;

static esp_err_t rename_job(void *arg)
{
    rename_job_t *job = arg;
    remove(job->to);
    job->ok = rename(job->from, job->to) == 0;
    return job->ok ? ESP_OK : ESP_FAIL;
}

typedef struct {
    const uint8_t *src;
    size_t n;
    uint8_t *dst;
    int px;
    bool ok;
    SemaphoreHandle_t done;
} decode_job_t;

static void decode_task(void *arg)
{
    decode_job_t *job = arg;
    job->ok = bot_avatar_decode(job->src, job->n, job->dst, job->px);
    xSemaphoreGive(job->done);
    vTaskDelete(NULL);
}

static bool decode_pixels(const uint8_t *src, size_t n, uint8_t *dst, int px)
{
    decode_job_t job = {
        .src = src,
        .n = n,
        .dst = dst,
        .px = px,
        .ok = false,
        .done = xSemaphoreCreateBinary(),
    };
    if (job.done == NULL) {
        return false;
    }
    if (xTaskCreatePinnedToCoreWithCaps(decode_task, "botimg", 32768, &job, 4, NULL, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        vSemaphoreDelete(job.done);
        return false;
    }
    xSemaphoreTake(job.done, portMAX_DELAY);
    vSemaphoreDelete(job.done);
    return job.ok;
}

static bool decode_slot(int index)
{
    char path[64];
    uint8_t *raw;
    size_t n = 0;
    const bot_entry_t *bot;
    int face_px = s_face_px > 0 ? s_face_px : GROKY_PANEL_PX;
    int ring_px = GROKY_PX(BOT_RING_PX);
    if (s_reg == NULL || index < 0 || index >= s_reg->count) {
        return false;
    }
    bot = &s_reg->bots[index];
    if (s_ring[index] == NULL) {
        s_ring[index] = psram(bot_avatar_bytes(ring_px));
    }
    if (s_ring[index] != NULL) {
        bot_avatar_placeholder(s_ring[index], ring_px, bot->name[0]);
    }
    if (index == s_reg->selected && s_face != NULL) {
        bot_avatar_placeholder(s_face, face_px, bot->name[0]);
    }
    if (!bot->has_avatar) {
        return true;
    }
    avatar_path(path, sizeof(path), bot->id);
    raw = psram(BOT_AVATAR_MAX);
    if (raw == NULL) {
        return false;
    }
    if (!read_blob(path, raw, BOT_AVATAR_MAX, &n)) {
        free(raw);
        return false;
    }
    if (s_ring[index] != NULL) {
        (void)decode_pixels(raw, n, s_ring[index], ring_px);
    }
    if (index == s_reg->selected && s_face != NULL) {
        (void)decode_pixels(raw, n, s_face, face_px);
    }
    free(raw);
    return true;
}

static void ensure_face_buf(void)
{
    size_t bytes;
    s_face_px = GROKY_PANEL_PX - GROKY_PX(36);
    if (s_face_px < 64) {
        s_face_px = GROKY_PANEL_PX;
    }
    bytes = bot_avatar_bytes(s_face_px);
    if (s_face == NULL) {
        s_face = psram(bytes);
    }
}

static bool decode_selected_face(void)
{
    char path[64];
    uint8_t *raw;
    size_t n = 0;
    const bot_entry_t *bot;
    ensure_face_buf();
    if (s_reg == NULL || s_face == NULL) {
        return false;
    }
    bot = bot_registry_selected(s_reg);
    if (bot == NULL) {
        return false;
    }
    bot_avatar_placeholder(s_face, s_face_px, bot->name[0]);
    if (!bot->has_avatar) {
        s_dirty = true;
        return true;
    }
    avatar_path(path, sizeof(path), bot->id);
    raw = psram(BOT_AVATAR_MAX);
    if (raw == NULL) {
        return false;
    }
    if (!read_blob(path, raw, BOT_AVATAR_MAX, &n)) {
        free(raw);
        s_dirty = true;
        return false;
    }
    (void)decode_pixels(raw, n, s_face, s_face_px);
    free(raw);
    s_dirty = true;
    return true;
}

static void refresh_images(void)
{
    s_ring_px = GROKY_PX(BOT_RING_PX);
    ensure_face_buf();
    for (int i = 0; i < BOT_REG_MAX; i++) {
        if (i >= s_reg->count && s_ring[i] != NULL) {
            free(s_ring[i]);
            s_ring[i] = NULL;
        }
    }
    for (int i = 0; i < s_reg->count; i++) {
        (void)decode_slot(i);
    }
    s_dirty = true;
}

static bool save_locked(void)
{
    char *json = psram(BOT_GET_JSON_MAX);
    int n;
    bool ok;
    rename_job_t ren = {.from = BOTS_JSON_TMP, .to = BOTS_JSON, .ok = false};
    if (json == NULL) {
        return false;
    }
    n = bot_registry_get_json(s_reg, json, BOT_GET_JSON_MAX);
    ok = n > 0 && write_file(BOTS_JSON_TMP, json, (size_t)n);
    free(json);
    if (!ok) {
        return false;
    }
    return run_on_internal_stack(rename_job, &ren) == ESP_OK && ren.ok;
}

static bool ensure_locked(void)
{
    read_job_t job;
    if (s_loaded && s_reg != NULL) {
        return true;
    }
    if (s_reg == NULL) {
        s_reg = psram(sizeof(*s_reg));
        if (s_reg == NULL) {
            return false;
        }
    }
    bot_registry_init(s_reg);
    (void)run_on_internal_stack(mkdir_job, NULL);
    job.buf = psram(BOT_GET_JSON_MAX);
    job.cap = BOT_GET_JSON_MAX;
    job.len = 0;
    job.ok = false;
    if (job.buf == NULL) {
        return false;
    }
    if (run_on_internal_stack(read_json_job, &job) == ESP_OK && job.ok && job.len > 0) {
        if (bot_registry_parse_saved(s_reg, job.buf, job.len) != 0) {
            ESP_LOGW(TAG, "bots.json did not parse, starting with Groky only");
            bot_registry_init(s_reg);
        }
    }
    free(job.buf);
    for (int i = 1; i < s_reg->count; i++) {
        char path[64];
        avatar_path(path, sizeof(path), s_reg->bots[i].id);
        s_reg->bots[i].has_avatar = file_exists(path);
    }
    refresh_images();
    s_loaded = true;
    ESP_LOGI(TAG, "bot registry loaded: %d", s_reg->count);
    return true;
}

void bot_store_init(void)
{
    if (!lock()) {
        return;
    }
    (void)ensure_locked();
    unlock();
}

bool bot_store_ready(void)
{
    bool ok;
    if (!lock()) {
        return false;
    }
    ok = ensure_locked();
    unlock();
    return ok;
}

int bot_store_replace(const char *json, size_t len, char *answer, size_t cap)
{
    int n;
    if (!lock()) {
        return 503;
    }
    if (!ensure_locked()) {
        unlock();
        return 503;
    }
    if (bot_registry_parse_list(s_reg, json, len) != 0) {
        unlock();
        return 400;
    }
    for (int i = 1; i < s_reg->count; i++) {
        char path[64];
        avatar_path(path, sizeof(path), s_reg->bots[i].id);
        s_reg->bots[i].has_avatar = file_exists(path);
    }
    refresh_images();
    if (!save_locked()) {
        unlock();
        return 500;
    }
    n = bot_registry_get_json(s_reg, answer, cap);
    unlock();
    return n > 0 ? 200 : 500;
}

int bot_store_status(const char *id, const char *json, size_t len, char *answer, size_t cap)
{
    char *text;
    int64_t epoch = 0;
    int n;
    if (!lock()) {
        return 503;
    }
    if (!ensure_locked()) {
        unlock();
        return 503;
    }
    if (bot_registry_find(s_reg, id) <= 0) {
        unlock();
        return 404;
    }
    text = psram(BOT_SNAPSHOT_MAX);
    if (text == NULL) {
        unlock();
        return 503;
    }
    if (bot_registry_parse_status(json, len, text, BOT_SNAPSHOT_MAX, &epoch) != 0) {
        free(text);
        unlock();
        return 400;
    }
    if (epoch <= 0) {
        epoch = now_epoch();
    }
    if (!bot_registry_update_status(s_reg, id, text, epoch) || !save_locked()) {
        free(text);
        unlock();
        return 500;
    }
    free(text);
    n = bot_registry_get_json(s_reg, answer, cap);
    unlock();
    return n > 0 ? 200 : 500;
}

int bot_store_avatar(const char *id, const uint8_t *data, size_t len, char *answer, size_t cap)
{
    char path[64];
    char hex[BOT_SHA_HEX];
    int index;
    int n;
    if (!bot_avatar_size_ok(len) || bot_avatar_kind(data, len) == BOT_AVATAR_NONE) {
        return 400;
    }
    if (!lock()) {
        return 503;
    }
    if (!ensure_locked()) {
        unlock();
        return 503;
    }
    index = bot_registry_find(s_reg, id);
    if (index <= 0) {
        unlock();
        return 404;
    }
    avatar_path(path, sizeof(path), id);
    if (!write_file(path, data, len)) {
        unlock();
        return 500;
    }
    sha_hex(data, len, hex);
    (void)bot_registry_set_avatar_sha(s_reg, id, hex, true);
    (void)decode_slot(index);
    s_dirty = true;
    if (!save_locked()) {
        unlock();
        return 500;
    }
    n = snprintf(answer, cap, "{\"ok\":true,\"id\":\"%s\",\"avatar_sha256\":\"%s\",\"bytes\":%u}", id, hex,
                 (unsigned)len);
    unlock();
    return n > 0 && (size_t)n < cap ? 200 : 500;
}

int bot_store_get_json(char *out, size_t cap)
{
    int n;
    if (!lock()) {
        return -1;
    }
    if (!ensure_locked()) {
        unlock();
        return -1;
    }
    n = bot_registry_get_json(s_reg, out, cap);
    unlock();
    return n;
}

const char *bot_store_selected_id(void)
{
    static char id[BOT_ID_MAX];
    if (!lock()) {
        return BOT_GROKY_ID;
    }
    if (!ensure_locked()) {
        unlock();
        return BOT_GROKY_ID;
    }
    snprintf(id, sizeof(id), "%s", bot_registry_selected(s_reg)->id);
    unlock();
    return id;
}

const char *bot_store_selected_name(void)
{
    static char name[BOT_NAME_MAX];
    if (!lock()) {
        return BOT_GROKY_NAME;
    }
    if (!ensure_locked()) {
        unlock();
        return BOT_GROKY_NAME;
    }
    snprintf(name, sizeof(name), "%s", bot_registry_selected(s_reg)->name);
    unlock();
    return name;
}

int bot_store_selected_index(void)
{
    int index;
    if (!lock()) {
        return 0;
    }
    if (!ensure_locked()) {
        unlock();
        return 0;
    }
    index = s_reg->selected;
    unlock();
    return index;
}

bool bot_store_selected_has_avatar(void)
{
    bool has;
    if (!lock()) {
        return false;
    }
    if (!ensure_locked()) {
        unlock();
        return false;
    }
    has = bot_registry_selected(s_reg)->has_avatar;
    unlock();
    return has;
}

bool bot_store_copy_name(int index, char *out, size_t cap)
{
    bool ok = false;
    if (out == NULL || cap == 0 || !lock()) {
        return false;
    }
    if (!ensure_locked()) {
        unlock();
        return false;
    }
    if (index >= 0 && index < s_reg->count) {
        snprintf(out, cap, "%s", s_reg->bots[index].name);
        ok = true;
    }
    unlock();
    return ok;
}

const char *bot_store_webhook_bot(void)
{
    static char id[BOT_ID_MAX];
    const char *bot;
    if (!lock()) {
        return NULL;
    }
    if (!ensure_locked()) {
        unlock();
        return NULL;
    }
    bot = bot_registry_webhook_bot(s_reg);
    if (bot == NULL) {
        unlock();
        return NULL;
    }
    snprintf(id, sizeof(id), "%s", bot);
    unlock();
    return id;
}

bool bot_store_is_groky(void)
{
    bool groky;
    if (!lock()) {
        return true;
    }
    if (!ensure_locked()) {
        unlock();
        return true;
    }
    groky = bot_registry_is_groky(s_reg);
    unlock();
    return groky;
}

void bot_store_note_talk(void)
{
    if (!lock()) {
        return;
    }
    if (!ensure_locked()) {
        unlock();
        return;
    }
    bot_registry_note_talk(s_reg, now_ms());
    unlock();
}

bool bot_store_select_spoken(const char *spoken)
{
    bool ok;
    if (!lock()) {
        return false;
    }
    if (!ensure_locked()) {
        unlock();
        return false;
    }
    ok = bot_registry_select_spoken(s_reg, spoken, now_ms());
    if (ok) {
        (void)decode_selected_face();
    }
    unlock();
    return ok;
}

bool bot_store_select_index(int index)
{
    bool ok;
    if (!lock()) {
        return false;
    }
    if (!ensure_locked()) {
        unlock();
        return false;
    }
    ok = bot_registry_select_index(s_reg, index, now_ms());
    if (ok) {
        (void)decode_selected_face();
    }
    unlock();
    return ok;
}

bool bot_store_tick(bool talking)
{
    bool reverted = false;
    if (!lock()) {
        return false;
    }
    if (!ensure_locked()) {
        unlock();
        return false;
    }
    reverted = bot_registry_tick(s_reg, now_ms(), talking);
    if (reverted) {
        (void)decode_selected_face();
    }
    unlock();
    return reverted;
}

int bot_store_count(void)
{
    int n;
    if (!lock()) {
        return 1;
    }
    if (!ensure_locked()) {
        unlock();
        return 1;
    }
    n = s_reg->count;
    unlock();
    return n;
}

bool bot_store_copy_entry(int index, bot_entry_t *out)
{
    bool ok = false;
    if (out == NULL || !lock()) {
        return false;
    }
    if (!ensure_locked()) {
        unlock();
        return false;
    }
    if (index >= 0 && index < s_reg->count) {
        *out = s_reg->bots[index];
        ok = true;
    }
    unlock();
    return ok;
}

int bot_store_instructions(char *out, size_t cap)
{
    int n;
    if (!lock()) {
        return -1;
    }
    if (!ensure_locked()) {
        unlock();
        return -1;
    }
    n = bot_registry_instructions(s_reg, now_epoch(), out, cap);
    unlock();
    return n;
}

static bool copy_pixels(uint8_t *dst, size_t cap, const uint8_t *src, int px, int *out_px)
{
    size_t bytes = bot_avatar_bytes(px);
    if (dst == NULL || src == NULL || px <= 0 || bytes == 0 || cap < bytes) {
        return false;
    }
    memcpy(dst, src, bytes);
    if (out_px != NULL) {
        *out_px = px;
    }
    return true;
}

bool bot_store_copy_face(uint8_t *dst, size_t cap, int *px)
{
    bool ok;
    if (!lock()) {
        return false;
    }
    if (!ensure_locked()) {
        unlock();
        return false;
    }
    ok = copy_pixels(dst, cap, s_face, s_face_px, px);
    unlock();
    return ok;
}

bool bot_store_copy_ring(int index, uint8_t *dst, size_t cap, int *px)
{
    bool ok = false;
    if (!lock()) {
        return false;
    }
    if (!ensure_locked()) {
        unlock();
        return false;
    }
    if (index >= 0 && index < s_reg->count) {
        ok = copy_pixels(dst, cap, s_ring[index], s_ring_px, px);
    }
    unlock();
    return ok;
}

bool bot_store_take_dirty(void)
{
    bool dirty;
    if (!lock()) {
        return false;
    }
    dirty = s_dirty;
    s_dirty = false;
    unlock();
    return dirty;
}
