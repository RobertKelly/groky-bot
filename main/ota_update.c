#include "ota_update.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"

#include "audio_pipeline.h"
#include "dpi_scanout.h"
#include "internal_call.h"
#include "ota_flags.h"
#include "ota_health_esp.h"
#include "ota_policy.h"
#include "ota_quiet.h"
#include "ota_stage.h"
#include "ota_view.h"
#include "sounds.h"
#include "wifi_mgr.h"

static const char *TAG = "ota";

#define OTA_READ_BUF 16384
#define OTA_TASK_STACK 8192
#define OTA_TASK_PRIO 3
#define OTA_TASK_CORE 1
#define OTA_ERROR_MAX 40
#define OTA_STAGE_PATH "/storage/ota.stage"
#define OTA_RESTART_DELAY_MS 1500
#define OTA_BOUNCE_BYTES 4096

static ota_flags_t s_flags = {
    .progress = -1,
};
static char s_last_error[OTA_ERROR_MAX];
static ota_stage_t s_stage;
static SemaphoreHandle_t s_mu;
static uint8_t *s_image;
static FILE *s_file;
static uint8_t *s_bounce;
static void (*s_prompt)(void);
static void (*s_dismiss)(void);
static void (*s_before_restart)(void);
static mbedtls_sha256_context s_recv_sha;
static int s_recv_sha_on;

typedef struct {
    char *url;
    char *common_name;
    bool tailnet_only;
    bool auto_apply;
    void (*before_restart)(void);
} ota_job_t;

typedef struct {
    const esp_partition_t *part;
    esp_ota_handle_t handle;
    mbedtls_sha256_context sha;
    size_t size;
    size_t wrote;
    bool open;
    void (*before_restart)(void);
} ota_stream_t;

static ota_stream_t s_stream;

static bool stack_internal(void)
{
    int probe = 0;
    return esp_ptr_internal(&probe);
}

static esp_err_t on_flash_stack(esp_err_t (*fn)(void *), void *arg)
{
    if (stack_internal()) {
        return fn(arg);
    }
    return run_on_internal_stack(fn, arg);
}

void ota_update_init(void)
{
    if (s_mu == NULL) {
        s_mu = xSemaphoreCreateMutex();
    }
    ota_flags_init(&s_flags);
}

static void lock_stage(void)
{
    if (s_mu != NULL) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
    }
}

static void unlock_stage(void)
{
    if (s_mu != NULL) {
        xSemaphoreGive(s_mu);
    }
}

static void note_error(const char *why)
{
    if (why == NULL || why[0] == '\0') {
        why = "ota";
    }
    snprintf(s_last_error, sizeof(s_last_error), "%s", why);
    ESP_LOGE(TAG, "OTA abort: %s", s_last_error);
}

static void clear_error(void)
{
    s_last_error[0] = '\0';
}

const char *ota_update_last_error(void)
{
    return s_last_error;
}

void ota_update_note_error(const char *why)
{
    note_error(why);
}

void ota_update_set_prompt(void (*prompt)(void))
{
    s_prompt = prompt;
}

void ota_update_set_dismiss(void (*dismiss)(void))
{
    s_dismiss = dismiss;
}

static void dismiss_prompt(void)
{
    if (s_dismiss != NULL) {
        s_dismiss();
    }
}

static void publish_progress_locked(void)
{
    ota_flags_publish(&s_flags, &s_stage, ota_stage_progress(&s_stage), ota_flags_flashing(&s_flags));
}

static void drop_recv_sha(void)
{
    if (s_recv_sha_on) {
        mbedtls_sha256_free(&s_recv_sha);
        s_recv_sha_on = 0;
    }
}

static void close_stage_file_locked(void)
{
    if (s_file != NULL) {
        fclose(s_file);
        s_file = NULL;
    }
}

static esp_err_t unlink_stage_file_job(void *arg)
{
    (void)arg;
    (void)remove(OTA_STAGE_PATH);
    return ESP_OK;
}

static void release_store_locked(void)
{
    close_stage_file_locked();
    free(s_image);
    s_image = NULL;
    drop_recv_sha();
    (void)on_flash_stack(unlink_stage_file_job, NULL);
}

static void clear_stage_locked(void)
{
    release_store_locked();
    ota_stage_discard(&s_stage);
    ota_flags_publish(&s_flags, &s_stage, -1, false);
}

static esp_err_t stream_reset_job(void *arg)
{
    (void)arg;
    if (s_stream.open) {
        mbedtls_sha256_free(&s_stream.sha);
        (void)esp_ota_abort(s_stream.handle);
    }
    memset(&s_stream, 0, sizeof(s_stream));
    return ESP_OK;
}

static void stream_reset(void)
{
    (void)on_flash_stack(stream_reset_job, NULL);
}

size_t ota_update_slot_bytes(void)
{
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (part == NULL) {
        return 0;
    }
    return part->size;
}

bool ota_update_layout_ok(void)
{
    return ota_layout_slot_ok(ota_update_slot_bytes());
}

static esp_err_t stream_open(size_t image_size, void (*before_restart)(void))
{
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (part == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    if (!ota_layout_slot_ok(part->size)) {
        note_error("layout");
        return ESP_ERR_INVALID_SIZE;
    }
    if (image_size > 0 && !ota_image_fits_slot(image_size, part->size)) {
        return ESP_ERR_INVALID_SIZE;
    }
    memset(&s_stream, 0, sizeof(s_stream));
    s_stream.part = part;
    s_stream.size = image_size;
    s_stream.before_restart = before_restart;
    esp_err_t err = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &s_stream.handle);
    if (err != ESP_OK) {
        memset(&s_stream, 0, sizeof(s_stream));
        return err;
    }
    mbedtls_sha256_init(&s_stream.sha);
    if (mbedtls_sha256_starts(&s_stream.sha, 0) != 0) {
        (void)esp_ota_abort(s_stream.handle);
        memset(&s_stream, 0, sizeof(s_stream));
        return ESP_FAIL;
    }
    s_stream.open = true;
    ESP_LOGI(TAG, "writing %s at 0x%lx", part->label, (unsigned long)part->address);
    return ESP_OK;
}

static void ota_yield(void)
{
    vTaskDelay(1);
}

static void publish_write_progress(void)
{
    size_t denom = s_stream.size > 0 ? s_stream.size : s_stream.part->size;
    if (denom > 0) {
        long long p = (long long)s_stream.wrote * 1000 / (long long)denom;
        int next = (int)(p > 999 ? 999 : p);
        int shown = ota_quiet_shown_progress(next, ota_flags_progress(&s_flags));
        lock_stage();
        if (s_stage.status == OTA_STAGE_APPLYING) {
            s_stage.received = s_stream.wrote;
        }
        ota_flags_publish(&s_flags, &s_stage, shown, ota_flags_flashing(&s_flags));
        unlock_stage();
    }
}

static esp_err_t write_chunk(const void *data, size_t len)
{
    const void *src = data;
    if (!esp_ptr_internal(data)) {
        if (s_bounce == NULL) {
            s_bounce = heap_caps_malloc(OTA_BOUNCE_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        }
        if (s_bounce == NULL || len > OTA_BOUNCE_BYTES) {
            return ESP_ERR_NO_MEM;
        }
        memcpy(s_bounce, data, len);
        src = s_bounce;
    }
    esp_err_t err = esp_ota_write(s_stream.handle, src, len);
    if (err == ESP_OK && mbedtls_sha256_update(&s_stream.sha, src, len) != 0) {
        err = ESP_FAIL;
    }
    if (err != ESP_OK) {
        return err;
    }
    s_stream.wrote += len;
    publish_write_progress();
    ota_yield();
    return ESP_OK;
}

static esp_err_t stream_write(const void *data, size_t len)
{
    if (!s_stream.open || data == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (len == 0) {
        return ESP_OK;
    }
    if (s_stream.wrote + len > s_stream.part->size) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (s_stream.size > 0 && s_stream.wrote + len > s_stream.size) {
        return ESP_ERR_INVALID_SIZE;
    }
    size_t off = 0;
    while (off < len) {
        size_t chunk = ota_quiet_write_chunk(len - off);
        esp_err_t err = write_chunk((const uint8_t *)data + off, chunk);
        if (err != ESP_OK) {
            return err;
        }
        off += chunk;
    }
    return ESP_OK;
}

static esp_err_t stream_finish(const uint8_t expect[32])
{
    uint8_t digest[32];
    char got_hex[65];
    if (!s_stream.open) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_stream.wrote == 0 || (s_stream.size > 0 && s_stream.wrote != s_stream.size)) {
        stream_reset();
        return ESP_ERR_INVALID_SIZE;
    }
    if (mbedtls_sha256_finish(&s_stream.sha, digest) != 0) {
        stream_reset();
        return ESP_FAIL;
    }
    mbedtls_sha256_free(&s_stream.sha);
    s_stream.open = false;
    ota_sha256_hex(digest, got_hex);
    ESP_LOGI(TAG, "download complete, %u bytes, sha256 %s", (unsigned)s_stream.wrote, got_hex);
    if (expect != NULL && !ota_sha256_eq(digest, expect)) {
        ESP_LOGE(TAG, "sha256 mismatch, staying on the current image");
        (void)esp_ota_abort(s_stream.handle);
        memset(&s_stream, 0, sizeof(s_stream));
        return ESP_ERR_INVALID_CRC;
    }
    ESP_LOGI(TAG, "verifying written image");
    esp_err_t err = esp_ota_end(s_stream.handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "image verify failed: %s", esp_err_to_name(err));
        memset(&s_stream, 0, sizeof(s_stream));
        return err;
    }
    err = esp_ota_set_boot_partition(s_stream.part);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set boot partition failed: %s", esp_err_to_name(err));
        memset(&s_stream, 0, sizeof(s_stream));
        return err;
    }
    ota_flags_publish(&s_flags, &s_stage, 1000, ota_flags_flashing(&s_flags));
    if (s_stream.before_restart != NULL) {
        s_stream.before_restart();
    }
    memset(&s_stream, 0, sizeof(s_stream));
    return ESP_OK;
}

typedef struct {
    const char *mode;
    size_t want;
    size_t got;
    uint8_t *dst;
    const uint8_t *src;
    FILE *file;
    esp_err_t err;
} file_io_t;

static esp_err_t file_open_write_job(void *arg)
{
    file_io_t *io = arg;
    io->file = fopen(OTA_STAGE_PATH, "wb");
    io->err = io->file != NULL ? ESP_OK : ESP_FAIL;
    return io->err;
}

static esp_err_t file_open_read_job(void *arg)
{
    file_io_t *io = arg;
    io->file = fopen(OTA_STAGE_PATH, "rb");
    io->err = io->file != NULL ? ESP_OK : ESP_FAIL;
    return io->err;
}

static esp_err_t file_write_job(void *arg)
{
    file_io_t *io = arg;
    io->got = fwrite(io->src, 1, io->want, io->file);
    io->err = io->got == io->want ? ESP_OK : ESP_FAIL;
    return io->err;
}

static esp_err_t file_read_job(void *arg)
{
    file_io_t *io = arg;
    io->got = fread(io->dst, 1, io->want, io->file);
    io->err = ESP_OK;
    return ESP_OK;
}

static esp_err_t file_close_job(void *arg)
{
    file_io_t *io = arg;
    if (io->file != NULL) {
        fclose(io->file);
        io->file = NULL;
    }
    return ESP_OK;
}

static bool start_recv_sha(void)
{
    drop_recv_sha();
    mbedtls_sha256_init(&s_recv_sha);
    if (mbedtls_sha256_starts(&s_recv_sha, 0) != 0) {
        mbedtls_sha256_free(&s_recv_sha);
        return false;
    }
    s_recv_sha_on = 1;
    return true;
}

esp_err_t ota_update_stage_begin(size_t image_size, bool auto_apply)
{
    ota_store_t store = OTA_STORE_PSRAM;
    file_io_t io;

    if (!ota_update_layout_ok()) {
        note_error("layout");
        return ESP_ERR_INVALID_SIZE;
    }
    if (image_size > 0 && !ota_image_fits_slot(image_size, ota_update_slot_bytes())) {
        note_error("size");
        return ESP_ERR_INVALID_SIZE;
    }
    lock_stage();
    if (ota_stage_busy(&s_stage)) {
        unlock_stage();
        return ESP_ERR_INVALID_STATE;
    }
    if (s_stage.status == OTA_STAGE_STAGED) {
        clear_stage_locked();
    }
    if (image_size == 0) {
        image_size = ota_update_slot_bytes();
    }
    s_image = heap_caps_malloc(image_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_image == NULL) {
        memset(&io, 0, sizeof(io));
        if (on_flash_stack(file_open_write_job, &io) != ESP_OK) {
            unlock_stage();
            note_error("mem");
            return ESP_ERR_NO_MEM;
        }
        s_file = io.file;
        store = OTA_STORE_STORAGE;
    }
    if (!ota_stage_begin(&s_stage, image_size, store, auto_apply) || !start_recv_sha()) {
        clear_stage_locked();
        unlock_stage();
        note_error("mem");
        return ESP_ERR_NO_MEM;
    }
    publish_progress_locked();
    unlock_stage();
    dpi_backlight_ota_hold();
    ESP_LOGI(TAG, "staging %u bytes in %s", (unsigned)image_size, ota_stage_store_name(store));
    return ESP_OK;
}

esp_err_t ota_update_stage_write(const void *data, size_t len)
{
    file_io_t io;
    size_t at;

    if (data == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (len == 0) {
        return ESP_OK;
    }
    lock_stage();
    if (s_stage.status != OTA_STAGE_RECEIVING) {
        unlock_stage();
        return ESP_ERR_INVALID_STATE;
    }
    at = s_stage.received;
    if (at + len > s_stage.size) {
        unlock_stage();
        note_error("size");
        return ESP_ERR_INVALID_SIZE;
    }
    if (s_image != NULL) {
        memcpy(s_image + at, data, len);
    } else if (s_file != NULL) {
        memset(&io, 0, sizeof(io));
        io.file = s_file;
        io.src = data;
        io.want = len;
        ota_flags_publish(&s_flags, &s_stage, ota_flags_progress(&s_flags), true);
        if (on_flash_stack(file_write_job, &io) != ESP_OK) {
            ota_flags_publish(&s_flags, &s_stage, ota_flags_progress(&s_flags), false);
            unlock_stage();
            note_error("storage");
            return ESP_FAIL;
        }
        ota_flags_publish(&s_flags, &s_stage, ota_flags_progress(&s_flags), false);
    } else {
        unlock_stage();
        return ESP_ERR_INVALID_STATE;
    }
    if (s_recv_sha_on && mbedtls_sha256_update(&s_recv_sha, data, len) != 0) {
        unlock_stage();
        note_error("sha256");
        return ESP_FAIL;
    }
    if (!ota_stage_add(&s_stage, len)) {
        unlock_stage();
        note_error("size");
        return ESP_ERR_INVALID_SIZE;
    }
    publish_progress_locked();
    unlock_stage();
    return ESP_OK;
}

static bool hash_staged_locked(uint8_t digest[32], char version[OTA_STAGE_VERSION_MAX])
{
    version[0] = '\0';
    if (s_recv_sha_on) {
        if (mbedtls_sha256_finish(&s_recv_sha, digest) != 0) {
            drop_recv_sha();
            return false;
        }
        drop_recv_sha();
    } else {
        return false;
    }
    if (s_image != NULL) {
        (void)ota_image_app_version(s_image, s_stage.received, version, OTA_STAGE_VERSION_MAX);
        return true;
    }
    if (s_file != NULL) {
        file_io_t io;
        uint8_t head[256];
        memset(&io, 0, sizeof(io));
        io.file = s_file;
        (void)on_flash_stack(file_close_job, &io);
        s_file = NULL;
        memset(&io, 0, sizeof(io));
        if (on_flash_stack(file_open_read_job, &io) != ESP_OK) {
            return false;
        }
        s_file = io.file;
        io.dst = head;
        io.want = sizeof(head);
        if (on_flash_stack(file_read_job, &io) == ESP_OK) {
            (void)ota_image_app_version(head, io.got, version, OTA_STAGE_VERSION_MAX);
        }
        (void)on_flash_stack(file_close_job, &io);
        s_file = NULL;
        return true;
    }
    return false;
}

esp_err_t ota_update_stage_finish(const uint8_t sha256[32])
{
    uint8_t digest[32];
    char version[OTA_STAGE_VERSION_MAX];
    char hex[65];
    bool prompt = false;

    lock_stage();
    if (s_stage.status != OTA_STAGE_RECEIVING) {
        unlock_stage();
        dpi_backlight_ota_release();
        note_error("ota");
        return ESP_ERR_INVALID_STATE;
    }
    if (s_stage.received == 0) {
        clear_stage_locked();
        unlock_stage();
        dismiss_prompt();
        dpi_backlight_ota_release();
        note_error("size");
        return ESP_ERR_INVALID_SIZE;
    }
    if (s_stage.received != s_stage.size) {
        if (s_stage.size != ota_update_slot_bytes() || !ota_stage_close_input(&s_stage)) {
            clear_stage_locked();
            unlock_stage();
            dismiss_prompt();
            dpi_backlight_ota_release();
            note_error("size");
            return ESP_ERR_INVALID_SIZE;
        }
    }
    if (!hash_staged_locked(digest, version)) {
        clear_stage_locked();
        unlock_stage();
        dismiss_prompt();
        dpi_backlight_ota_release();
        note_error("sha256");
        return ESP_FAIL;
    }
    ota_sha256_hex(digest, hex);
    ESP_LOGI(TAG, "staged %u bytes, sha256 %s", (unsigned)s_stage.received, hex);
    if (sha256 != NULL && !ota_sha256_eq(digest, sha256)) {
        clear_stage_locked();
        unlock_stage();
        dismiss_prompt();
        dpi_backlight_ota_release();
        note_error("sha_mismatch");
        return ESP_ERR_INVALID_CRC;
    }
    if (!ota_stage_finish(&s_stage, digest, version)) {
        clear_stage_locked();
        unlock_stage();
        dismiss_prompt();
        dpi_backlight_ota_release();
        note_error("size");
        return ESP_ERR_INVALID_SIZE;
    }
    prompt = !s_stage.auto_apply;
    publish_progress_locked();
    clear_error();
    unlock_stage();
    if (prompt) {
        dpi_backlight_ota_release();
    }
    if (prompt && s_prompt != NULL) {
        s_prompt();
    }
    return ESP_OK;
}

void ota_update_stage_abort(void)
{
    lock_stage();
    if (s_stage.status == OTA_STAGE_RECEIVING) {
        clear_stage_locked();
    }
    unlock_stage();
    dismiss_prompt();
    dpi_backlight_ota_release();
}

static esp_err_t apply_from_store(void)
{
    uint8_t *buf;
    size_t left;
    size_t off = 0;
    file_io_t io;
    esp_err_t err;

    buf = heap_caps_malloc(OTA_READ_BUF, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL) {
        return ESP_ERR_NO_MEM;
    }
    lock_stage();
    left = s_stage.size;
    if (s_image == NULL && s_file == NULL) {
        memset(&io, 0, sizeof(io));
        if (on_flash_stack(file_open_read_job, &io) != ESP_OK) {
            unlock_stage();
            free(buf);
            return ESP_FAIL;
        }
        s_file = io.file;
    }
    unlock_stage();
    while (left > 0) {
        size_t want = left > OTA_READ_BUF ? OTA_READ_BUF : left;
        lock_stage();
        if (s_image != NULL) {
            memcpy(buf, s_image + off, want);
        } else if (s_file != NULL) {
            memset(&io, 0, sizeof(io));
            io.file = s_file;
            io.dst = buf;
            io.want = want;
            if (on_flash_stack(file_read_job, &io) != ESP_OK || io.got != want) {
                memset(&io, 0, sizeof(io));
                io.file = s_file;
                (void)on_flash_stack(file_close_job, &io);
                s_file = NULL;
                unlock_stage();
                free(buf);
                return ESP_FAIL;
            }
        } else {
            unlock_stage();
            free(buf);
            return ESP_ERR_INVALID_STATE;
        }
        unlock_stage();
        err = stream_write(buf, want);
        if (err != ESP_OK) {
            lock_stage();
            if (s_file != NULL) {
                memset(&io, 0, sizeof(io));
                io.file = s_file;
                (void)on_flash_stack(file_close_job, &io);
                s_file = NULL;
            }
            unlock_stage();
            free(buf);
            return err;
        }
        off += want;
        left -= want;
    }
    free(buf);
    lock_stage();
    if (s_file != NULL) {
        memset(&io, 0, sizeof(io));
        io.file = s_file;
        (void)on_flash_stack(file_close_job, &io);
        s_file = NULL;
    }
    unlock_stage();
    return ESP_OK;
}

static esp_err_t apply_flash_job(void *arg)
{
    uint8_t expect[32];
    size_t size;
    esp_err_t err;

    (void)arg;
    lock_stage();
    memcpy(expect, s_stage.sha, 32);
    size = s_stage.size;
    unlock_stage();

    ota_health_need_tailnet(true);
    dpi_backlight_ota_hold();
    ota_quiet_hw_begin();
    ota_flags_publish(&s_flags, &s_stage, 0, false);
    vTaskDelay(pdMS_TO_TICKS(120));
    ota_flags_publish(&s_flags, &s_stage, 0, true);
    err = stream_open(size, s_before_restart);
    if (err == ESP_OK) {
        err = apply_from_store();
    }
    if (err == ESP_OK) {
        err = stream_finish(expect);
    } else {
        stream_reset();
    }
    free(s_bounce);
    s_bounce = NULL;
    ota_flags_publish(&s_flags, &s_stage, ota_flags_progress(&s_flags), false);
    if (err != ESP_OK) {
        ota_quiet_hw_abort();
        sounds_play_why("error", "ota failed");
        lock_stage();
        if (s_stage.status == OTA_STAGE_APPLYING) {
            s_stage.status = OTA_STAGE_STAGED;
            s_stage.received = s_stage.size;
            publish_progress_locked();
        }
        unlock_stage();
        dpi_backlight_ota_release();
        note_error(err == ESP_ERR_INVALID_CRC ? "sha_mismatch" : err == ESP_ERR_INVALID_SIZE ? "size" : "ota_end");
        return err;
    }
    lock_stage();
    clear_stage_locked();
    unlock_stage();
    clear_error();
    ESP_LOGI(TAG, "OTA image written and verified");
    return ESP_OK;
}

esp_err_t ota_update_apply(void)
{
    lock_stage();
    if (!ota_stage_ready(&s_stage)) {
        unlock_stage();
        note_error("not_staged");
        return ESP_ERR_INVALID_STATE;
    }
    if (!ota_stage_apply(&s_stage)) {
        unlock_stage();
        return ESP_ERR_INVALID_STATE;
    }
    publish_progress_locked();
    unlock_stage();
    dismiss_prompt();
    return on_flash_stack(apply_flash_job, NULL);
}

void ota_update_discard(void)
{
    lock_stage();
    if (!ota_stage_busy(&s_stage)) {
        clear_stage_locked();
    }
    unlock_stage();
    dismiss_prompt();
}

void ota_update_restart_after_reply(void)
{
    vTaskDelay(pdMS_TO_TICKS(OTA_RESTART_DELAY_MS));
    audio_pipeline_prepare_restart();
    esp_restart();
}

static esp_err_t run_ota(const char *url, const char *common_name, bool tailnet_only, bool auto_apply)
{
    esp_http_client_config_t http = {
        .url = url,
        .timeout_ms = 20000,
        .keep_alive_enable = false,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .common_name = common_name,
        .disable_auto_redirect = tailnet_only,
        .buffer_size = OTA_READ_BUF,
    };
    esp_http_client_handle_t client = esp_http_client_init(&http);
    uint8_t *buf;
    size_t image_size = 0;
    esp_err_t err;

    if (client == NULL) {
        return ESP_ERR_NO_MEM;
    }
    buf = heap_caps_malloc(OTA_READ_BUF, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL) {
        esp_http_client_cleanup(client);
        return ESP_ERR_NO_MEM;
    }
    err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        free(buf);
        esp_http_client_cleanup(client);
        return err;
    }
    int64_t hdr = esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);
    if (hdr < 0 || status != 200) {
        ESP_LOGE(TAG, "OTA HTTP status %d", status);
        free(buf);
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return ESP_FAIL;
    }
    int64_t content_len = esp_http_client_get_content_length(client);
    if (!ota_update_layout_ok()) {
        note_error("layout");
        free(buf);
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return ESP_ERR_INVALID_SIZE;
    }
    if (content_len > 0) {
        image_size = (size_t)content_len;
        if (!ota_image_fits_slot(image_size, ota_update_slot_bytes())) {
            free(buf);
            esp_http_client_close(client);
            esp_http_client_cleanup(client);
            return ESP_ERR_INVALID_SIZE;
        }
    }
    err = ota_update_stage_begin(image_size, auto_apply);
    if (err != ESP_OK) {
        free(buf);
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return err;
    }
    while (true) {
        int n = esp_http_client_read(client, (char *)buf, OTA_READ_BUF);
        if (n == -ESP_ERR_HTTP_EAGAIN) {
            ota_yield();
            continue;
        }
        if (n < 0) {
            err = ESP_FAIL;
            break;
        }
        if (n == 0) {
            if (!esp_http_client_is_complete_data_received(client)) {
                err = ESP_ERR_INVALID_SIZE;
            }
            break;
        }
        err = ota_update_stage_write(buf, (size_t)n);
        if (err != ESP_OK) {
            break;
        }
    }
    free(buf);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    if (err != ESP_OK) {
        ota_update_stage_abort();
        return err;
    }
    return ota_update_stage_finish(NULL);
}

static void free_job(ota_job_t *job)
{
    free(job->url);
    free(job->common_name);
    free(job);
}

static void ota_task(void *arg)
{
    ota_job_t *job = (ota_job_t *)arg;
    ESP_LOGI(TAG, "starting HTTPS OTA stage");
    (void)wifi_mgr_wait_time(20000);
    s_before_restart = job->before_restart;
    esp_err_t err = run_ota(job->url, job->common_name, job->tailnet_only, job->auto_apply);
    if (err == ESP_OK && job->auto_apply) {
        err = ota_update_apply();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "OTA image written and verified, restarting");
            free_job(job);
            ota_update_restart_after_reply();
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OTA failed: %s", esp_err_to_name(err));
        note_error(err == ESP_ERR_INVALID_SIZE ? "size" : err == ESP_ERR_INVALID_CRC ? "sha_mismatch" : "url");
        sounds_play_why("error", "ota failed");
    }
    free_job(job);
    vTaskDelete(NULL);
}

esp_err_t ota_update_start_opts(const ota_update_opts_t *opts)
{
    const char *url = opts != NULL ? opts->url : NULL;
    ota_job_t *job;

    if (url == NULL || strlen(url) > 240) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strncmp(url, "https://", 8) != 0 && !(opts->tailnet_only && strncmp(url, "http://", 7) == 0)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!ota_update_layout_ok()) {
        note_error("layout");
        return ESP_ERR_INVALID_SIZE;
    }
    lock_stage();
    if (ota_stage_busy(&s_stage)) {
        unlock_stage();
        return ESP_ERR_INVALID_STATE;
    }
    unlock_stage();
    job = calloc(1, sizeof(*job));
    if (job != NULL) {
        job->url = strdup(url);
        job->common_name = opts->common_name != NULL ? strdup(opts->common_name) : NULL;
        job->before_restart = opts->before_restart;
        job->tailnet_only = opts->tailnet_only;
        job->auto_apply = opts->auto_apply;
    }
    if (job == NULL || job->url == NULL || (opts->common_name != NULL && job->common_name == NULL)) {
        if (job != NULL) {
            free_job(job);
        }
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCore(ota_task, "ota", OTA_TASK_STACK, job, OTA_TASK_PRIO, NULL, OTA_TASK_CORE) != pdPASS) {
        free_job(job);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

bool ota_update_busy(void)
{
    return ota_flags_busy(&s_flags);
}

bool ota_update_flashing(void)
{
    return ota_flags_flashing(&s_flags);
}

bool ota_update_holds_screen(void)
{
    return ota_view_holds_screen(ota_flags_progress(&s_flags), ota_update_busy());
}

bool ota_update_staged(void)
{
    return ota_flags_staged(&s_flags);
}

bool ota_update_auto_apply(void)
{
    return ota_flags_auto_apply(&s_flags);
}

int ota_update_progress(void)
{
    return ota_flags_progress(&s_flags);
}

int ota_update_stage_json(char *out, size_t cap)
{
    int n;
    lock_stage();
    n = ota_stage_json(&s_stage, out, cap);
    unlock_stage();
    return n;
}

const char *ota_update_stage_status(void)
{
    return ota_stage_status_name(ota_flags_status(&s_flags));
}
