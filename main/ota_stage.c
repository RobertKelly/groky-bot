#include "ota_stage.h"

#include <stdio.h>
#include <string.h>

#include "ota_policy.h"

void ota_stage_init(ota_stage_t *s)
{
    if (s != NULL) {
        memset(s, 0, sizeof(*s));
    }
}

const char *ota_stage_status_name(ota_stage_status_t status)
{
    switch (status) {
    case OTA_STAGE_RECEIVING:
        return "receiving";
    case OTA_STAGE_STAGED:
        return "staged";
    case OTA_STAGE_APPLYING:
        return "applying";
    case OTA_STAGE_IDLE:
    default:
        return "idle";
    }
}

const char *ota_stage_store_name(ota_store_t store)
{
    switch (store) {
    case OTA_STORE_PSRAM:
        return "psram";
    case OTA_STORE_STORAGE:
        return "storage";
    case OTA_STORE_NONE:
    default:
        return "none";
    }
}

bool ota_stage_busy(const ota_stage_t *s)
{
    return s != NULL && (s->status == OTA_STAGE_RECEIVING || s->status == OTA_STAGE_APPLYING);
}

bool ota_stage_ready(const ota_stage_t *s)
{
    return s != NULL && s->status == OTA_STAGE_STAGED && s->sha_ok && s->received == s->size && s->size > 0;
}

int ota_stage_progress(const ota_stage_t *s)
{
    long long p;

    if (s == NULL || (s->status != OTA_STAGE_RECEIVING && s->status != OTA_STAGE_APPLYING) || s->size == 0) {
        return -1;
    }
    p = (long long)s->received * 1000 / (long long)s->size;
    if (p > 999 && s->received < s->size) {
        p = 999;
    }
    if (p > 1000) {
        p = 1000;
    }
    return (int)p;
}

bool ota_stage_begin(ota_stage_t *s, size_t size, ota_store_t store, bool auto_apply)
{
    if (s == NULL || !ota_image_size_ok(size) || (store != OTA_STORE_PSRAM && store != OTA_STORE_STORAGE)) {
        return false;
    }
    if (s->status == OTA_STAGE_RECEIVING || s->status == OTA_STAGE_APPLYING) {
        return false;
    }
    memset(s, 0, sizeof(*s));
    s->status = OTA_STAGE_RECEIVING;
    s->store = store;
    s->size = size;
    s->auto_apply = auto_apply ? 1 : 0;
    return true;
}

bool ota_stage_add(ota_stage_t *s, size_t n)
{
    if (s == NULL || (s->status != OTA_STAGE_RECEIVING && s->status != OTA_STAGE_APPLYING)) {
        return false;
    }
    if (n == 0) {
        return true;
    }
    if (s->received + n > s->size) {
        return false;
    }
    s->received += n;
    return true;
}

bool ota_stage_close_input(ota_stage_t *s)
{
    if (s == NULL || s->status != OTA_STAGE_RECEIVING || s->received == 0 || !ota_image_size_ok(s->received)) {
        return false;
    }
    s->size = s->received;
    return true;
}

bool ota_stage_finish(ota_stage_t *s, const uint8_t sha[32], const char *version)
{
    if (s == NULL || s->status != OTA_STAGE_RECEIVING || sha == NULL) {
        return false;
    }
    if (s->received != s->size || s->size == 0) {
        ota_stage_fail(s);
        return false;
    }
    memcpy(s->sha, sha, 32);
    s->sha_ok = 1;
    s->version[0] = '\0';
    if (version != NULL && version[0] != '\0') {
        snprintf(s->version, sizeof(s->version), "%s", version);
    }
    s->status = OTA_STAGE_STAGED;
    return true;
}

bool ota_stage_apply(ota_stage_t *s)
{
    if (!ota_stage_ready(s)) {
        return false;
    }
    s->status = OTA_STAGE_APPLYING;
    s->received = 0;
    return true;
}

void ota_stage_fail(ota_stage_t *s)
{
    if (s != NULL) {
        memset(s, 0, sizeof(*s));
    }
}

void ota_stage_discard(ota_stage_t *s)
{
    ota_stage_fail(s);
}

int ota_stage_json(const ota_stage_t *s, char *out, size_t cap)
{
    char hex[65];
    int n;
    const char *status;
    const char *store;
    const char *version;

    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (s == NULL) {
        n = snprintf(out, cap, "{\"status\":\"idle\"}");
        return n < 0 || (size_t)n >= cap ? -1 : n;
    }
    status = ota_stage_status_name(s->status);
    store = ota_stage_store_name(s->store);
    version = s->version[0] != '\0' ? s->version : "";
    if (s->status == OTA_STAGE_IDLE) {
        n = snprintf(out, cap, "{\"status\":\"idle\"}");
    } else if (s->status == OTA_STAGE_RECEIVING || s->status == OTA_STAGE_APPLYING) {
        n = snprintf(out, cap,
                     "{\"status\":\"%s\",\"size\":%u,\"received\":%u,\"store\":\"%s\",\"auto_apply\":%s}", status,
                     (unsigned)s->size, (unsigned)s->received, store, s->auto_apply ? "true" : "false");
    } else {
        ota_sha256_hex(s->sha, hex);
        n = snprintf(out, cap,
                     "{\"status\":\"staged\",\"size\":%u,\"sha256\":\"%s\",\"store\":\"%s\",\"version\":\"%s\","
                     "\"auto_apply\":%s}",
                     (unsigned)s->size, hex, store, version, s->auto_apply ? "true" : "false");
    }
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}
