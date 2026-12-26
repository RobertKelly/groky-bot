#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OTA_STAGE_JSON_MAX 320
#define OTA_STAGE_VERSION_MAX 32

typedef enum {
    OTA_STAGE_IDLE = 0,
    OTA_STAGE_RECEIVING,
    OTA_STAGE_STAGED,
    OTA_STAGE_APPLYING,
} ota_stage_status_t;

typedef enum {
    OTA_STORE_NONE = 0,
    OTA_STORE_PSRAM,
    OTA_STORE_STORAGE,
} ota_store_t;

typedef struct {
    ota_stage_status_t status;
    ota_store_t store;
    size_t size;
    size_t received;
    uint8_t sha[32];
    int auto_apply;
    int sha_ok;
    char version[OTA_STAGE_VERSION_MAX];
} ota_stage_t;

void ota_stage_init(ota_stage_t *s);
const char *ota_stage_status_name(ota_stage_status_t status);
const char *ota_stage_store_name(ota_store_t store);
bool ota_stage_busy(const ota_stage_t *s);
bool ota_stage_ready(const ota_stage_t *s);
int ota_stage_progress(const ota_stage_t *s);
bool ota_stage_begin(ota_stage_t *s, size_t size, ota_store_t store, bool auto_apply);
bool ota_stage_add(ota_stage_t *s, size_t n);
bool ota_stage_close_input(ota_stage_t *s);
bool ota_stage_finish(ota_stage_t *s, const uint8_t sha[32], const char *version);
bool ota_stage_apply(ota_stage_t *s);
void ota_stage_fail(ota_stage_t *s);
void ota_stage_discard(ota_stage_t *s);
int ota_stage_json(const ota_stage_t *s, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
