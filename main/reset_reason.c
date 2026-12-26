#include "reset_reason.h"

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs.h"

static const char *TAG = "reset";

#define RESET_RTC_MAGIC 0x47524B59u
#define RESET_NVS_NS "groky_rst"
#define RESET_NVS_REASON "reason"
#define RESET_NVS_BOOTS "boots"

typedef struct {
    uint32_t magic;
    uint32_t boot_count;
    int32_t last_reset_reason;
} reset_rtc_t;

static RTC_NOINIT_ATTR reset_rtc_t s_rtc;
static int s_last_reason;
static uint32_t s_boot_count;

static void persist_nvs(void)
{
    nvs_handle_t h;
    if (nvs_open(RESET_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    (void)nvs_set_i32(h, RESET_NVS_REASON, (int32_t)s_last_reason);
    (void)nvs_set_u32(h, RESET_NVS_BOOTS, s_boot_count);
    (void)nvs_commit(h);
    nvs_close(h);
}

static void load_nvs(uint32_t *boots)
{
    nvs_handle_t h;
    uint32_t stored = 0;
    if (nvs_open(RESET_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    if (nvs_get_u32(h, RESET_NVS_BOOTS, &stored) == ESP_OK && stored > *boots) {
        *boots = stored;
    }
    nvs_close(h);
}

void reset_reason_boot(void)
{
    uint32_t boots = 0;
    s_last_reason = (int)esp_reset_reason();
    if (s_rtc.magic == RESET_RTC_MAGIC) {
        boots = s_rtc.boot_count;
    }
    load_nvs(&boots);
    s_boot_count = boots + 1;
    s_rtc.magic = RESET_RTC_MAGIC;
    s_rtc.boot_count = s_boot_count;
    s_rtc.last_reset_reason = s_last_reason;
    persist_nvs();
    ESP_LOGI(TAG, "boot %u last_reset_reason %d", (unsigned)s_boot_count, s_last_reason);
}

int reset_reason_last(void)
{
    return s_last_reason;
}

uint32_t reset_reason_boot_count(void)
{
    return s_boot_count;
}

uint32_t reset_reason_uptime_s(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000000);
}
