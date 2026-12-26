#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OTA_URL_MAX 241
#define OTA_HOST_MAX 254
#define OTA_SLOT_BYTES 0x570000
#define OTA_LEGACY_SLOT_BYTES 0x3F0000
#define OTA_SHA256_HEX_LEN 64

typedef enum {
    OTA_URL_OK = 0,
    OTA_URL_SCHEME,
    OTA_URL_HOST,
    OTA_URL_PORT,
    OTA_URL_PATH,
    OTA_URL_LONG,
} ota_url_why_t;

typedef struct {
    bool https;
    bool host_is_ip;
    uint32_t ip;
    char host[OTA_HOST_MAX];
    int port;
    char path[OTA_URL_MAX];
} ota_url_t;

ota_url_why_t ota_url_parse(const char *url, ota_url_t *out);
const char *ota_url_why_name(ota_url_why_t why);
bool ota_tailnet_name_ok(const char *host);
int ota_url_with_ip(const ota_url_t *u, uint32_t ip, char *out, size_t cap);

#define OTA_HEALTH_STABLE_MS 60000
#define OTA_HEALTH_DEADLINE_MS 300000

typedef enum {
    OTA_HEALTH_WAIT = 0,
    OTA_HEALTH_VALID,
    OTA_HEALTH_ROLLBACK,
} ota_health_act_t;

typedef struct {
    bool wifi_up;
    bool http_up;
    bool tailnet_up;
    bool need_tailnet;
    bool tailnet_gave_up;
    int tailnet_attempts;
} ota_health_in_t;

typedef struct {
    int64_t healthy_since_ms;
} ota_health_t;

void ota_health_init(ota_health_t *h);
bool ota_health_ok(const ota_health_in_t *in);
ota_health_act_t ota_health_step(ota_health_t *h, const ota_health_in_t *in, int64_t uptime_ms);
int ota_health_fail_reason(const ota_health_in_t *in, char *out, size_t cap);

bool ota_image_size_ok(size_t n);
bool ota_image_fits_slot(size_t n, size_t slot_bytes);
bool ota_layout_slot_ok(size_t slot_bytes);
bool ota_sha256_hex_parse(const char *hex, uint8_t out[32]);
void ota_sha256_hex(const uint8_t digest[32], char out[65]);
bool ota_sha256_eq(const uint8_t a[32], const uint8_t b[32]);
bool ota_upload_type(const char *content_type);
bool ota_auto_apply_text(const char *text);
bool ota_image_app_version(const uint8_t *img, size_t n, char *out, size_t cap);

typedef enum {
    OTA_IMAGE_UNKNOWN = 0,
    OTA_IMAGE_FACTORY,
    OTA_IMAGE_NEW,
    OTA_IMAGE_PENDING,
    OTA_IMAGE_VALID,
    OTA_IMAGE_INVALID,
    OTA_IMAGE_ABORTED,
    OTA_IMAGE_UNDEFINED,
} ota_image_kind_t;

const char *ota_image_state_name(ota_image_kind_t kind, bool watching);
bool ota_image_pending_verify(ota_image_kind_t kind);

#ifdef __cplusplus
}
#endif
