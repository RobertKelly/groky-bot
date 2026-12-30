#include "crash_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(ESP_PLATFORM)
#include <time.h>

#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_core_dump.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_private/panic_internal.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/task.h"
#include "nvs.h"
#include "riscv/rvruntime-frames.h"
#include "sdkconfig.h"

#include "groky_version.h"

static const char *TAG = "crash";
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
#define CRASH_LOCK() taskENTER_CRITICAL(&s_mux)
#define CRASH_UNLOCK() taskEXIT_CRITICAL(&s_mux)
#else
#include <pthread.h>
static pthread_mutex_t s_mux = PTHREAD_MUTEX_INITIALIZER;
#define CRASH_LOCK() pthread_mutex_lock(&s_mux)
#define CRASH_UNLOCK() pthread_mutex_unlock(&s_mux)
#endif

#define CRASH_STACK_SCAN 256
#if defined(ESP_PLATFORM)
#define CRASH_LIVE_MAGIC 0x47524C56u
#define CRASH_NVS_NS "groky_crs"
#define CRASH_NVS_BLOB "last"
#define CRASH_CLOCK_MIN 1700000000LL

typedef struct {
    uint32_t magic;
    uint32_t crc;
    char version[CRASH_VERSION_MAX];
    char git_sha[CRASH_SHA_MAX];
    uint32_t boot_count;
    uint32_t uptime_s;
    int64_t epoch_s;
    uint32_t seq;
} crash_live_t;
#endif

static crash_record_t s_last;
#if defined(ESP_PLATFORM)
static RTC_NOINIT_ATTR crash_record_t s_rtc;
static RTC_NOINIT_ATTR crash_live_t s_live;
static esp_timer_handle_t s_live_timer;
static char s_id_version[CRASH_VERSION_MAX];
static char s_id_git_sha[CRASH_SHA_MAX];
static uint32_t s_id_boot_count;
#endif

static uint32_t crc32_bytes(const void *data, size_t n)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t c = 0xffffffffu;
    size_t i;
    int b;
    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (b = 0; b < 8; b++) {
            uint32_t m = (uint32_t)-(int)(c & 1u);
            c = (c >> 1) ^ (0xedb88320u & m);
        }
    }
    return ~c;
}

static void copy_text(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    if (dst == NULL || cap == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        char c = src[i];
        if (c == '"' || c == '\\' || (unsigned char)c < 0x20) {
            c = '_';
        }
        dst[i] = c;
        i++;
    }
    dst[i] = '\0';
}

static uint32_t record_crc(const crash_record_t *r)
{
    crash_record_t tmp = *r;
    tmp.crc = 0;
    return crc32_bytes(&tmp, sizeof(tmp));
}

#if defined(ESP_PLATFORM)
static uint32_t live_crc(const crash_live_t *live)
{
    crash_live_t tmp = *live;
    tmp.crc = 0;
    return crc32_bytes(&tmp, sizeof(tmp));
}

static bool live_valid(const crash_live_t *live)
{
    if (live == NULL || live->magic != CRASH_LIVE_MAGIC) {
        return false;
    }
    return live->crc == live_crc(live);
}
#endif

void crash_record_clear(crash_record_t *r)
{
    if (r == NULL) {
        return;
    }
    memset(r, 0, sizeof(*r));
}

static void sanitize_field(char *dst, size_t cap)
{
    char tmp[CRASH_REASON_MAX];
    if (cap > sizeof(tmp)) {
        cap = sizeof(tmp);
    }
    copy_text(tmp, cap, dst);
    memcpy(dst, tmp, cap);
}

void crash_record_seal(crash_record_t *r)
{
    if (r == NULL) {
        return;
    }
    r->magic = CRASH_STORE_MAGIC;
    sanitize_field(r->reset_name, sizeof(r->reset_name));
    sanitize_field(r->panic_reason, sizeof(r->panic_reason));
    sanitize_field(r->task, sizeof(r->task));
    sanitize_field(r->version, sizeof(r->version));
    sanitize_field(r->git_sha, sizeof(r->git_sha));
    if (r->reset_name[0] == '\0') {
        copy_text(r->reset_name, sizeof(r->reset_name), reset_reason_name(r->reset_reason));
    }
    if (r->backtrace_len < 0) {
        r->backtrace_len = 0;
    }
    if (r->backtrace_len > CRASH_BT_MAX) {
        r->backtrace_len = CRASH_BT_MAX;
    }
    r->crc = record_crc(r);
}

bool crash_record_valid(const crash_record_t *r)
{
    if (r == NULL || r->magic != CRASH_STORE_MAGIC) {
        return false;
    }
    if (r->backtrace_len < 0 || r->backtrace_len > CRASH_BT_MAX) {
        return false;
    }
    return r->crc == record_crc(r);
}

const char *reset_reason_name(int reason)
{
    switch (reason) {
    case 1:
        return "poweron";
    case 2:
        return "ext";
    case 3:
        return "sw";
    case 4:
        return "panic";
    case 5:
        return "int_wdt";
    case 6:
        return "task_wdt";
    case 7:
        return "wdt";
    case 8:
        return "deepsleep";
    case 9:
        return "brownout";
    case 10:
        return "sdio";
    case 11:
        return "usb";
    case 12:
        return "jtag";
    case 13:
        return "efuse";
    case 14:
        return "pwr_glitch";
    case 15:
        return "cpu_lockup";
    default:
        return "unknown";
    }
}

bool crash_addr_is_code(uint32_t addr)
{
    if ((addr & 1u) != 0) {
        return false;
    }
#if defined(ESP_PLATFORM)
    return esp_ptr_executable((const void *)(uintptr_t)addr);
#else
    return addr >= 0x40000000u && addr < 0x50000000u;
#endif
}

static int already_have(const uint32_t *out, int n, uint32_t addr)
{
    int i;
    for (i = 0; i < n; i++) {
        if (out[i] == addr) {
            return 1;
        }
    }
    return 0;
}

int crash_backtrace_scan(uint32_t pc, uint32_t ra, const uint32_t *stack, int stack_words, uint32_t *out, int cap)
{
    int n = 0;
    int i;
    if (out == NULL || cap <= 0) {
        return 0;
    }
    if (pc != 0 && n < cap) {
        out[n++] = pc;
    }
    if (ra != 0 && ra != pc && n < cap) {
        out[n++] = ra;
    }
    if (stack == NULL || stack_words <= 0) {
        return n;
    }
    for (i = 0; i < stack_words && n < cap; i++) {
        uint32_t w = stack[i];
        if (!crash_addr_is_code(w) || already_have(out, n, w)) {
            continue;
        }
        out[n++] = w;
    }
    return n;
}

int crash_backtrace_fp(uint32_t pc, uint32_t fp, crash_read_u32_fn read_u32, uint32_t *out, int cap)
{
    int n = 0;
    int steps = 0;
    if (out == NULL || cap <= 0) {
        return 0;
    }
    if (pc != 0) {
        out[n++] = pc;
    }
    if (read_u32 == NULL) {
        return n;
    }
    while (n < cap && steps < 32 && (fp & 3u) == 0 && fp >= 8u) {
        uint32_t ra = 0;
        uint32_t prev = 0;
        if (!read_u32(fp - 4u, &ra) || !read_u32(fp - 8u, &prev)) {
            break;
        }
        if (ra != 0 && crash_addr_is_code(ra) && !already_have(out, n, ra)) {
            out[n++] = ra;
        }
        if (prev <= fp || (prev & 3u) != 0) {
            break;
        }
        fp = prev;
        steps++;
    }
    return n;
}

void crash_record_fill_identity(crash_record_t *r, const char *version, const char *git_sha)
{
    if (r == NULL) {
        return;
    }
    if (r->version[0] == '\0') {
        copy_text(r->version, sizeof(r->version), version);
        copy_text(r->git_sha, sizeof(r->git_sha), git_sha);
        return;
    }
    if (r->git_sha[0] == '\0') {
        copy_text(r->git_sha, sizeof(r->git_sha), git_sha);
    }
}

void crash_record_boot_identity(crash_record_t *r)
{
    if (r == NULL) {
        return;
    }
    if (r->version[0] == '\0') {
        copy_text(r->version, sizeof(r->version), "unknown");
    }
    if (r->git_sha[0] == '\0') {
        copy_text(r->git_sha, sizeof(r->git_sha), "unknown");
    }
}

int crash_record_json(char *out, size_t cap, const crash_record_t *r)
{
    int n;
    int i;
    size_t used;
    if (out == NULL || cap == 0) {
        return -1;
    }
    if (!crash_record_valid(r)) {
        n = snprintf(out, cap, "null");
        if (n < 0 || (size_t)n >= cap) {
            out[0] = '\0';
            return -1;
        }
        return n;
    }
    n = snprintf(out, cap,
                 "{\"reset_reason\":%d,\"reset_reason_name\":\"%s\",\"panic_reason\":\"%s\",\"task\":\"%s\","
                 "\"pc\":\"0x%08x\",\"backtrace\":[",
                 (int)r->reset_reason, r->reset_name, r->panic_reason, r->task, (unsigned)r->pc);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    used = (size_t)n;
    for (i = 0; i < r->backtrace_len; i++) {
        n = snprintf(out + used, cap - used, "%s\"0x%08x\"", i == 0 ? "" : ",", (unsigned)r->backtrace[i]);
        if (n < 0 || (size_t)n >= cap - used) {
            out[0] = '\0';
            return -1;
        }
        used += (size_t)n;
    }
    n = snprintf(out + used, cap - used,
                 "],\"backtrace_corrupted\":%s,\"version\":\"%s\",\"git_sha\":\"%s\",\"uptime_s\":%u,"
                 "\"boot_count\":%u,\"epoch\":%lld}",
                 r->backtrace_corrupted ? "true" : "false", r->version, r->git_sha, (unsigned)r->uptime_s,
                 (unsigned)r->boot_count, (long long)r->epoch_s);
    if (n < 0 || (size_t)n >= cap - used) {
        out[0] = '\0';
        return -1;
    }
    return (int)(used + (size_t)n);
}

void crash_store_reset(void)
{
    CRASH_LOCK();
    crash_record_clear(&s_last);
    CRASH_UNLOCK();
}

void crash_store_set(const crash_record_t *r)
{
    CRASH_LOCK();
    if (r == NULL || !crash_record_valid(r)) {
        crash_record_clear(&s_last);
    } else {
        s_last = *r;
    }
    CRASH_UNLOCK();
}

bool crash_store_get(crash_record_t *out)
{
    bool ok;
    CRASH_LOCK();
    ok = crash_record_valid(&s_last);
    if (out != NULL) {
        if (ok) {
            *out = s_last;
        } else {
            crash_record_clear(out);
        }
    }
    CRASH_UNLOCK();
    return ok;
}

int crash_store_json(char *out, size_t cap)
{
    crash_record_t snap;
    crash_store_get(&snap);
    return crash_record_json(out, cap, crash_record_valid(&snap) ? &snap : NULL);
}

#if !defined(ESP_PLATFORM)
void crash_store_boot(void)
{
}

void crash_store_note_identity(const char *version, const char *git_sha, uint32_t boot_count)
{
    (void)version;
    (void)git_sha;
    (void)boot_count;
}
#else
static void live_seal(crash_live_t *live)
{
    live->magic = CRASH_LIVE_MAGIC;
    live->crc = live_crc(live);
}

static void live_stamp(time_t *now, uint32_t *uptime_s)
{
    *now = time(NULL);
    *uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
}

static void live_touch_locked(time_t now, uint32_t uptime_s)
{
    if (!live_valid(&s_live)) {
        memset(&s_live, 0, sizeof(s_live));
    }
    s_live.uptime_s = uptime_s;
    s_live.epoch_s = (now >= (time_t)CRASH_CLOCK_MIN) ? (int64_t)now : 0;
    live_seal(&s_live);
}

static void live_timer_cb(void *arg)
{
    time_t now;
    uint32_t uptime_s;
    (void)arg;
    live_stamp(&now, &uptime_s);
    CRASH_LOCK();
    live_touch_locked(now, uptime_s);
    CRASH_UNLOCK();
}

static bool panic_read_u32(uint32_t addr, uint32_t *out)
{
    const void *p;
    if (out == NULL || (addr & 3u) != 0) {
        return false;
    }
    p = (const void *)(uintptr_t)addr;
    if (!esp_ptr_internal(p) && !esp_ptr_external_ram(p)) {
        return false;
    }
    *out = *(const uint32_t *)p;
    return true;
}

static void fill_identity_now(crash_record_t *r)
{
    const esp_app_desc_t *app;
    const char *version = s_id_version;
    const char *git_sha = s_id_git_sha;
    if (version[0] == '\0') {
        app = esp_app_get_description();
        version = app != NULL ? app->version : "";
    }
    if (git_sha[0] == '\0') {
        git_sha = GROKY_GIT_SHA;
    }
    crash_record_fill_identity(r, version, git_sha);
    if (r->boot_count == 0 && s_id_boot_count != 0) {
        r->boot_count = s_id_boot_count;
    }
}

static void persist_nvs(const crash_record_t *r)
{
    nvs_handle_t h;
    crash_record_t prev;
    size_t len = sizeof(prev);
    if (nvs_open(CRASH_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    if (nvs_get_blob(h, CRASH_NVS_BLOB, &prev, &len) == ESP_OK && crash_record_valid(&prev) && prev.crc == r->crc &&
        prev.seq == r->seq) {
        nvs_close(h);
        return;
    }
    (void)nvs_set_blob(h, CRASH_NVS_BLOB, r, sizeof(*r));
    (void)nvs_commit(h);
    nvs_close(h);
}

static bool load_nvs(crash_record_t *r)
{
    nvs_handle_t h;
    size_t len = sizeof(*r);
    if (nvs_open(CRASH_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    if (nvs_get_blob(h, CRASH_NVS_BLOB, r, &len) != ESP_OK || len != sizeof(*r) || !crash_record_valid(r)) {
        nvs_close(h);
        crash_record_clear(r);
        return false;
    }
    nvs_close(h);
    return true;
}

static void fill_from_coredump(crash_record_t *r)
{
    esp_core_dump_summary_t *summary;
    char panic_reason[CRASH_REASON_MAX];
    if (esp_core_dump_image_check() != ESP_OK) {
        return;
    }
    summary = (esp_core_dump_summary_t *)malloc(sizeof(*summary));
    if (summary == NULL) {
        return;
    }
    memset(summary, 0, sizeof(*summary));
    if (esp_core_dump_get_summary(summary) == ESP_OK) {
        if (r->task[0] == '\0') {
            copy_text(r->task, sizeof(r->task), summary->exc_task);
        }
        if (r->pc == 0) {
            r->pc = summary->exc_pc;
        }
        if (r->backtrace_len == 0) {
            uint32_t stack[CRASH_STACK_SCAN];
            int words = 0;
            if (summary->exc_bt_info.dump_size >= 4) {
                words = (int)(summary->exc_bt_info.dump_size / 4);
                if (words > CRASH_STACK_SCAN) {
                    words = CRASH_STACK_SCAN;
                }
                memcpy(stack, summary->exc_bt_info.stackdump, (size_t)words * 4);
            }
            r->backtrace_len = crash_backtrace_scan(summary->exc_pc, summary->ex_info.ra, words > 0 ? stack : NULL, words,
                                                    r->backtrace, CRASH_BT_MAX);
        }
    }
    panic_reason[0] = '\0';
    if (r->panic_reason[0] == '\0' &&
        esp_core_dump_get_panic_reason(panic_reason, sizeof(panic_reason)) == ESP_OK) {
        copy_text(r->panic_reason, sizeof(r->panic_reason), panic_reason);
    }
    free(summary);
}

void crash_store_note_identity(const char *version, const char *git_sha, uint32_t boot_count)
{
    time_t now;
    uint32_t uptime_s;
    copy_text(s_id_version, sizeof(s_id_version), version);
    copy_text(s_id_git_sha, sizeof(s_id_git_sha), git_sha);
    s_id_boot_count = boot_count;
    live_stamp(&now, &uptime_s);
    CRASH_LOCK();
    if (!live_valid(&s_live)) {
        memset(&s_live, 0, sizeof(s_live));
    }
    copy_text(s_live.version, sizeof(s_live.version), s_id_version);
    copy_text(s_live.git_sha, sizeof(s_live.git_sha), s_id_git_sha);
    s_live.boot_count = boot_count;
    live_touch_locked(now, uptime_s);
    CRASH_UNLOCK();
}

void crash_store_boot(void)
{
    crash_record_t loaded;
    crash_record_t nvs_rec;
    int reason = (int)esp_reset_reason();
    bool have = false;

    crash_record_clear(&loaded);
    if (crash_record_valid(&s_rtc)) {
        loaded = s_rtc;
        have = true;
    }
    if (load_nvs(&nvs_rec)) {
        if (!have || nvs_rec.seq > loaded.seq) {
            loaded = nvs_rec;
            have = true;
        }
    }
    if (reason == (int)ESP_RST_PANIC || reason == (int)ESP_RST_INT_WDT || reason == (int)ESP_RST_TASK_WDT ||
        reason == (int)ESP_RST_WDT || reason == (int)ESP_RST_CPU_LOCKUP) {
        uint32_t prev_seq = have ? loaded.seq : 0;
        if (!crash_record_valid(&s_rtc)) {
            crash_record_clear(&loaded);
            loaded.reset_reason = reason;
            copy_text(loaded.reset_name, sizeof(loaded.reset_name), reset_reason_name(reason));
            if (live_valid(&s_live)) {
                copy_text(loaded.version, sizeof(loaded.version), s_live.version);
                copy_text(loaded.git_sha, sizeof(loaded.git_sha), s_live.git_sha);
                loaded.boot_count = s_live.boot_count;
                loaded.uptime_s = s_live.uptime_s;
                loaded.epoch_s = s_live.epoch_s;
            }
            loaded.seq = prev_seq + 1;
        }
        fill_from_coredump(&loaded);
        crash_record_boot_identity(&loaded);
        crash_record_seal(&loaded);
        have = crash_record_valid(&loaded);
        if (have) {
            s_rtc = loaded;
        }
    } else if (have) {
        crash_record_boot_identity(&loaded);
        crash_record_seal(&loaded);
        s_rtc = loaded;
    }
    CRASH_LOCK();
    if (have) {
        s_last = loaded;
    } else {
        crash_record_clear(&s_last);
    }
    if (!live_valid(&s_live)) {
        memset(&s_live, 0, sizeof(s_live));
        live_seal(&s_live);
    }
    CRASH_UNLOCK();
    if (have) {
        persist_nvs(&loaded);
        ESP_LOGI(TAG, "last_crash %s task %s pc 0x%08x", loaded.reset_name, loaded.task, (unsigned)loaded.pc);
    }
    if (s_live_timer == NULL) {
        const esp_timer_create_args_t args = {
            .callback = live_timer_cb,
            .name = "crash_live",
        };
        if (esp_timer_create(&args, &s_live_timer) == ESP_OK) {
            (void)esp_timer_start_periodic(s_live_timer, 1000000);
        }
    }
}

static void capture_from_panic(panic_info_t *info)
{
    crash_record_t rec;
    const RvExcFrame *frame = NULL;
    uint32_t pc = 0;
    uint32_t ra = 0;
    uint32_t sp = 0;
    uint32_t fp = 0;
    uint32_t stack[CRASH_STACK_SCAN];
    int words = 0;
    const char *task = NULL;
    int i;
    int fp_len;

    crash_record_clear(&rec);
    rec.reset_reason = 4;
    copy_text(rec.reset_name, sizeof(rec.reset_name), "panic");
    if (info != NULL) {
        if (info->description != NULL && info->description[0] != '\0') {
            copy_text(rec.panic_reason, sizeof(rec.panic_reason), info->description);
        } else if (info->reason != NULL) {
            copy_text(rec.panic_reason, sizeof(rec.panic_reason), info->reason);
        }
        if (info->addr != NULL) {
            pc = (uint32_t)(uintptr_t)info->addr;
        }
        frame = (const RvExcFrame *)info->frame;
    }
    if (frame != NULL) {
        if (pc == 0) {
            pc = (uint32_t)frame->mepc;
        }
        ra = (uint32_t)frame->ra;
        sp = (uint32_t)frame->sp;
        fp = (uint32_t)frame->s0;
    }
    rec.pc = pc;
    task = pcTaskGetName(NULL);
    copy_text(rec.task, sizeof(rec.task), task);
    fp_len = crash_backtrace_fp(pc, fp, panic_read_u32, rec.backtrace, CRASH_BT_MAX);
    if (fp_len >= 3) {
        rec.backtrace_len = fp_len;
        rec.backtrace_corrupted = 0;
    } else {
        if (sp != 0 && ((sp & 3u) == 0) && (esp_ptr_internal((const void *)(uintptr_t)sp) ||
                                            esp_ptr_external_ram((const void *)(uintptr_t)sp))) {
            const uint32_t *src = (const uint32_t *)(uintptr_t)sp;
            for (i = 0; i < CRASH_STACK_SCAN; i++) {
                const void *p = (const void *)(src + i);
                if (!esp_ptr_internal(p) && !esp_ptr_external_ram(p)) {
                    break;
                }
                stack[words++] = src[i];
            }
        }
        rec.backtrace_len = crash_backtrace_scan(pc, ra, words > 0 ? stack : NULL, words, rec.backtrace, CRASH_BT_MAX);
        rec.backtrace_corrupted = rec.backtrace_len <= 1 ? 1 : 0;
    }
    if (live_valid(&s_live)) {
        copy_text(rec.version, sizeof(rec.version), s_live.version);
        copy_text(rec.git_sha, sizeof(rec.git_sha), s_live.git_sha);
        rec.boot_count = s_live.boot_count;
        rec.uptime_s = s_live.uptime_s;
        rec.epoch_s = s_live.epoch_s;
        rec.seq = s_live.seq + 1;
        s_live.seq = rec.seq;
        live_seal(&s_live);
    } else {
        rec.uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
        rec.seq = 1;
    }
    fill_identity_now(&rec);
    crash_record_seal(&rec);
    s_rtc = rec;
}

void __real_esp_panic_handler(panic_info_t *info);

void __attribute__((noreturn)) __wrap_esp_panic_handler(panic_info_t *info)
{
    capture_from_panic(info);
    __real_esp_panic_handler(info);
    __builtin_unreachable();
}
#endif
