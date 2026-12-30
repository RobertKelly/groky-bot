#include "wake_hist.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(ESP_PLATFORM)
#include <time.h>

#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
#define HIST_LOCK() taskENTER_CRITICAL(&s_mux)
#define HIST_UNLOCK() taskEXIT_CRITICAL(&s_mux)
#else
#include <pthread.h>
static pthread_mutex_t s_mux = PTHREAD_MUTEX_INITIALIZER;
#define HIST_LOCK() pthread_mutex_lock(&s_mux)
#define HIST_UNLOCK() pthread_mutex_unlock(&s_mux)
#endif

typedef struct {
    int active;
    int peak_milli;
    int avg_milli;
    int cutoff_milli;
    char label[WAKE_HIST_LABEL_MAX];
    int64_t epoch_s;
    uint32_t uptime_ms;
} wake_hist_near_t;

typedef struct {
    uint32_t magic;
    uint32_t crc;
    int32_t head;
    int32_t count;
    int32_t followup_open;
    int32_t followup_noted;
    int32_t spanned_reboot;
    int32_t near_pos[WAKE_HIST_MODELS];
    wake_hist_near_t near[WAKE_HIST_MODELS];
    wake_hist_entry_t ring[WAKE_HIST_CAP];
} wake_hist_store_t;

#if defined(ESP_PLATFORM)
static RTC_NOINIT_ATTR wake_hist_store_t s_store;
#else
static wake_hist_store_t s_store;
#endif
#if !defined(ESP_PLATFORM)
static int64_t s_epoch_s;
static uint32_t s_uptime_ms;
static int s_clock_set;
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

static uint32_t store_crc(const wake_hist_store_t *s)
{
    wake_hist_store_t tmp = *s;
    tmp.crc = 0;
    return crc32_bytes(&tmp, sizeof(tmp));
}

static int store_valid(const wake_hist_store_t *s)
{
    if (s == NULL || s->magic != WAKE_HIST_STORE_MAGIC) {
        return 0;
    }
    if (s->head < 0 || s->head >= WAKE_HIST_CAP || s->count < 0 || s->count > WAKE_HIST_CAP) {
        return 0;
    }
    return s->crc == store_crc(s);
}

static void store_seal(wake_hist_store_t *s)
{
    s->magic = WAKE_HIST_STORE_MAGIC;
    s->crc = store_crc(s);
}

static void store_clear(wake_hist_store_t *s)
{
    int i;
    memset(s, 0, sizeof(*s));
    s->head = 0;
    s->count = 0;
    s->followup_open = 0;
    s->followup_noted = 0;
    s->spanned_reboot = 0;
    for (i = 0; i < WAKE_HIST_MODELS; i++) {
        s->near_pos[i] = -1;
    }
    store_seal(s);
}

static void ensure_locked(void)
{
    if (!store_valid(&s_store)) {
        store_clear(&s_store);
    }
}

static void copy_label(char *dst, const char *src)
{
    size_t i = 0;
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    while (src[i] != '\0' && i + 1 < WAKE_HIST_LABEL_MAX) {
        char c = src[i];
        if (c == '"' || c == '\\' || (unsigned char)c < 0x20) {
            c = '_';
        }
        dst[i] = c;
        i++;
    }
    dst[i] = '\0';
}

static void stamp_now(int64_t *epoch_s, uint32_t *uptime_ms)
{
#if defined(ESP_PLATFORM)
    time_t now = time(NULL);
    *epoch_s = (now >= (time_t)WAKE_HIST_CLOCK_MIN) ? (int64_t)now : 0;
    *uptime_ms = (uint32_t)(esp_timer_get_time() / 1000);
#else
    (void)epoch_s;
    (void)uptime_ms;
#endif
}

#if !defined(ESP_PLATFORM)
static void stamp_locked(int64_t *epoch_s, uint32_t *uptime_ms)
{
    if (s_clock_set) {
        *epoch_s = s_epoch_s;
        *uptime_ms = s_uptime_ms;
    } else {
        *epoch_s = 0;
        *uptime_ms = 0;
    }
}
#endif

static int push_locked(wake_hist_kind_t kind, const char *label, int peak_milli, int avg_milli, int cutoff_milli,
                       int near_miss, int64_t epoch_s, uint32_t uptime_ms)
{
    int idx = s_store.head;
    wake_hist_entry_t *e = &s_store.ring[idx];
    memset(e, 0, sizeof(*e));
    e->kind = kind;
    copy_label(e->label, label);
    e->peak_milli = peak_milli;
    e->avg_milli = avg_milli;
    e->cutoff_milli = cutoff_milli;
    e->epoch_s = epoch_s;
    e->uptime_ms = uptime_ms;
    e->near_miss = near_miss ? 1 : 0;
    s_store.head = (s_store.head + 1) % WAKE_HIST_CAP;
    if (s_store.count < WAKE_HIST_CAP) {
        s_store.count++;
    }
    if (kind == WAKE_HIST_FOLLOWUP && !near_miss) {
        s_store.followup_noted = 1;
    }
    return idx;
}

static int near_entry_live_locked(int slot)
{
    int idx;
    if (slot < 0 || slot >= WAKE_HIST_MODELS || !s_store.near[slot].active) {
        return 0;
    }
    idx = s_store.near_pos[slot];
    if (idx < 0 || idx >= WAKE_HIST_CAP) {
        return 0;
    }
    return s_store.ring[idx].near_miss && s_store.ring[idx].kind == WAKE_HIST_WAKE;
}

void wake_hist_reset(void)
{
    HIST_LOCK();
    store_clear(&s_store);
    HIST_UNLOCK();
}

void wake_hist_boot(void)
{
    HIST_LOCK();
    if (store_valid(&s_store)) {
        if (s_store.count > 0) {
            s_store.spanned_reboot = 1;
        }
        s_store.followup_open = 0;
        s_store.followup_noted = 0;
        store_seal(&s_store);
    } else {
        store_clear(&s_store);
    }
    HIST_UNLOCK();
}

int wake_hist_spans_reboot(void)
{
    int spanned;
    HIST_LOCK();
    ensure_locked();
    spanned = s_store.spanned_reboot ? 1 : 0;
    HIST_UNLOCK();
    return spanned;
}

size_t wake_hist_store_bytes(void)
{
    return sizeof(wake_hist_store_t);
}

int wake_hist_pack(void *out, size_t cap)
{
    if (out == NULL || cap < sizeof(s_store)) {
        return -1;
    }
    HIST_LOCK();
    ensure_locked();
    memcpy(out, &s_store, sizeof(s_store));
    HIST_UNLOCK();
    return (int)sizeof(s_store);
}

int wake_hist_unpack(const void *in, size_t len)
{
    wake_hist_store_t tmp;
    if (in == NULL || len != sizeof(tmp)) {
        return -1;
    }
    memcpy(&tmp, in, sizeof(tmp));
    if (!store_valid(&tmp)) {
        return -1;
    }
    HIST_LOCK();
    s_store = tmp;
    if (s_store.count > 0) {
        s_store.spanned_reboot = 1;
    }
    s_store.followup_open = 0;
    s_store.followup_noted = 0;
    store_seal(&s_store);
    HIST_UNLOCK();
    return 0;
}

void wake_hist_set_clock(int64_t epoch_s, uint32_t uptime_ms)
{
    HIST_LOCK();
    ensure_locked();
#if !defined(ESP_PLATFORM)
    s_epoch_s = epoch_s >= WAKE_HIST_CLOCK_MIN ? epoch_s : 0;
    s_uptime_ms = uptime_ms;
    s_clock_set = 1;
#else
    (void)epoch_s;
    (void)uptime_ms;
#endif
    HIST_UNLOCK();
}

void wake_hist_add(wake_hist_kind_t kind, const char *label, int peak_milli, int avg_milli, int cutoff_milli,
                   int near_miss)
{
    int64_t epoch_s;
    uint32_t uptime_ms;
    int slot;

    stamp_now(&epoch_s, &uptime_ms);
    HIST_LOCK();
    ensure_locked();
#if !defined(ESP_PLATFORM)
    stamp_locked(&epoch_s, &uptime_ms);
#endif
    if (!near_miss && (kind == WAKE_HIST_WAKE || kind == WAKE_HIST_FOLLOWUP)) {
        for (slot = 0; slot < WAKE_HIST_MODELS; slot++) {
            s_store.near[slot].active = 0;
            s_store.near_pos[slot] = -1;
        }
    }
    push_locked(kind, label, peak_milli, avg_milli, cutoff_milli, near_miss, epoch_s, uptime_ms);
    store_seal(&s_store);
    HIST_UNLOCK();
}

void wake_hist_observe(int slot, const char *label, int peak_milli, int avg_milli, int cutoff_milli, int detected)
{
    wake_hist_near_t *n;
    int64_t epoch_s;
    uint32_t uptime_ms;

    if (slot < 0 || slot >= WAKE_HIST_MODELS) {
        return;
    }
    stamp_now(&epoch_s, &uptime_ms);
    HIST_LOCK();
    ensure_locked();
#if !defined(ESP_PLATFORM)
    stamp_locked(&epoch_s, &uptime_ms);
#endif
    n = &s_store.near[slot];
    if (detected) {
        n->active = 0;
        s_store.near_pos[slot] = -1;
        store_seal(&s_store);
        HIST_UNLOCK();
        return;
    }
    if (!wake_hist_near_miss(avg_milli, cutoff_milli)) {
        n->active = 0;
        s_store.near_pos[slot] = -1;
        store_seal(&s_store);
        HIST_UNLOCK();
        return;
    }
    if (!n->active || avg_milli > n->avg_milli || (avg_milli == n->avg_milli && peak_milli > n->peak_milli)) {
        n->peak_milli = peak_milli;
        n->avg_milli = avg_milli;
        n->cutoff_milli = cutoff_milli;
        copy_label(n->label, label);
        n->epoch_s = epoch_s;
        n->uptime_ms = uptime_ms;
        if (near_entry_live_locked(slot)) {
            wake_hist_entry_t *e = &s_store.ring[s_store.near_pos[slot]];
            e->peak_milli = n->peak_milli;
            e->avg_milli = n->avg_milli;
            e->cutoff_milli = n->cutoff_milli;
            copy_label(e->label, n->label);
            e->epoch_s = n->epoch_s;
            e->uptime_ms = n->uptime_ms;
        } else {
            s_store.near_pos[slot] = push_locked(WAKE_HIST_WAKE, n->label, n->peak_milli, n->avg_milli, n->cutoff_milli,
                                                 1, n->epoch_s, n->uptime_ms);
        }
    } else if (!near_entry_live_locked(slot)) {
        s_store.near_pos[slot] = push_locked(WAKE_HIST_WAKE, n->label, n->peak_milli, n->avg_milli, n->cutoff_milli, 1,
                                             n->epoch_s, n->uptime_ms);
    }
    n->active = 1;
    store_seal(&s_store);
    HIST_UNLOCK();
}

void wake_hist_followup_open(void)
{
    HIST_LOCK();
    ensure_locked();
    s_store.followup_open = 1;
    s_store.followup_noted = 0;
    store_seal(&s_store);
    HIST_UNLOCK();
}

void wake_hist_followup_close(void)
{
    HIST_LOCK();
    ensure_locked();
    s_store.followup_open = 0;
    s_store.followup_noted = 0;
    store_seal(&s_store);
    HIST_UNLOCK();
}

void wake_hist_followup_speech(void)
{
    int64_t epoch_s;
    uint32_t uptime_ms;

    stamp_now(&epoch_s, &uptime_ms);
    HIST_LOCK();
    ensure_locked();
#if !defined(ESP_PLATFORM)
    stamp_locked(&epoch_s, &uptime_ms);
#endif
    if (s_store.followup_open && !s_store.followup_noted) {
        push_locked(WAKE_HIST_FOLLOWUP, "", 0, 0, 0, 0, epoch_s, uptime_ms);
        store_seal(&s_store);
    }
    HIST_UNLOCK();
}

int wake_hist_count(void)
{
    int n;
    HIST_LOCK();
    ensure_locked();
    n = s_store.count;
    HIST_UNLOCK();
    return n;
}

int wake_hist_snapshot(wake_hist_entry_t *out, int cap)
{
    int n;
    int i;

    if (out == NULL || cap <= 0) {
        return 0;
    }
    HIST_LOCK();
    ensure_locked();
    n = s_store.count < cap ? s_store.count : cap;
    for (i = 0; i < n; i++) {
        int idx = s_store.head - 1 - i;
        if (idx < 0) {
            idx += WAKE_HIST_CAP;
        }
        out[i] = s_store.ring[idx];
    }
    HIST_UNLOCK();
    return n;
}

const char *wake_hist_kind_name(wake_hist_kind_t kind)
{
    switch (kind) {
    case WAKE_HIST_WAKE:
        return "wake";
    case WAKE_HIST_FOLLOWUP:
        return "followup";
    case WAKE_HIST_TAP:
        return "tap";
    case WAKE_HIST_BARGE:
        return "barge";
    case WAKE_HIST_COMMAND:
        return "command";
    case WAKE_HIST_OTHER:
        return "other";
    default:
        return "other";
    }
}

bool wake_hist_near_miss(int avg_milli, int cutoff_milli)
{
    if (cutoff_milli <= 0 || avg_milli <= 0) {
        return false;
    }
    return avg_milli * 100 >= cutoff_milli * WAKE_HIST_NEAR_PCT;
}

int wake_hist_json_array(char *out, size_t cap)
{
    wake_hist_entry_t snap[WAKE_HIST_CAP];
    int n;
    int i;
    size_t used = 0;
    int w;

    if (out == NULL || cap == 0) {
        return -1;
    }
    n = wake_hist_snapshot(snap, WAKE_HIST_CAP);
    if (cap < 3) {
        out[0] = '\0';
        return -1;
    }
    out[used++] = '[';
    out[used] = '\0';
    for (i = 0; i < n; i++) {
        const wake_hist_entry_t *e = &snap[i];
        w = snprintf(out + used, cap - used,
                     "%s{\"kind\":\"%s\",\"label\":\"%s\",\"peak\":%d,\"avg\":%d,\"cutoff\":%d,"
                     "\"epoch\":%lld,\"uptime_ms\":%u,\"near_miss\":%s}",
                     i == 0 ? "" : ",", wake_hist_kind_name(e->kind), e->label, e->peak_milli, e->avg_milli,
                     e->cutoff_milli, (long long)e->epoch_s, (unsigned)e->uptime_ms, e->near_miss ? "true" : "false");
        if (w < 0 || (size_t)w >= cap - used) {
            out[0] = '\0';
            return -1;
        }
        used += (size_t)w;
    }
    if (used + 2 > cap) {
        out[0] = '\0';
        return -1;
    }
    out[used++] = ']';
    out[used] = '\0';
    return (int)used;
}
