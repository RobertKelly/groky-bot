#include "alarm_store.h"

#include <string.h>

#define BLOB_MAGIC0 'B'
#define BLOB_MAGIC1 'P'
#define BLOB_MAGIC2 'A'
#define BLOB_MAGIC3 'L'
#define BLOB_VERSION 1
#define TIMER_BYTES (1 + ALARM_ID_MAX + 8 + 4)
#define ALARM_BYTES (ALARM_ID_MAX + 4 + 8 + 4)
#define BLOB_BYTES (5 + ALARM_MAX_TIMERS * TIMER_BYTES + ALARM_MAX_ALARMS * ALARM_BYTES)

_Static_assert(BLOB_BYTES <= ALARM_BLOB_MAX, "alarm blob outgrew ALARM_BLOB_MAX");

void alarm_store_init(alarm_store_t *s)
{
    memset(s, 0, sizeof(*s));
    for (int i = 0; i < ALARM_MAX_ALARMS; i++) {
        s->alarms[i].last_fired_day = -1;
    }
    s->ringing = -1;
}

bool alarm_clock_valid(int64_t epoch)
{
    return epoch > ALARM_CLOCK_VALID_EPOCH;
}

/* Days from 1970-01-01 for a proleptic Gregorian date (month 1..12). */
int32_t alarm_day_number(int year, int month, int mday)
{
    int y = year - (month <= 2 ? 1 : 0);
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int mp = (month + 9) % 12;
    int doy = (153 * mp + 2) / 5 + mday - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int32_t)(era * 146097 + doe - 719468);
}

alarm_now_t alarm_now_make(int64_t epoch, int year, int month, int mday, int wday, int hour, int minute)
{
    alarm_now_t now = {
        .epoch = epoch,
        .day = alarm_day_number(year, month, mday),
        .wday = wday,
        .hour = hour,
        .minute = minute,
    };
    return now;
}

static void copy_id(char *dst, const char *src)
{
    size_t n = strlen(src);
    if (n >= ALARM_ID_MAX) {
        n = ALARM_ID_MAX - 1;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static bool same_id(const char *a, const char *b)
{
    return strncmp(a, b, ALARM_ID_MAX - 1) == 0;
}

bool alarm_store_timer_set(alarm_store_t *s, const char *id, int64_t target_epoch, int32_t seconds)
{
    if (id == NULL || id[0] == '\0' || !alarm_clock_valid(target_epoch) || seconds <= 0) {
        return false;
    }
    int slot = -1;
    int free_slot = -1;
    int oldest = 0;
    for (int i = 0; i < ALARM_MAX_TIMERS; i++) {
        alarm_timer_t *t = &s->timers[i];
        if (t->active && same_id(t->id, id)) {
            slot = i;
            break;
        }
        if (!t->active && free_slot < 0) {
            free_slot = i;
        }
        if (t->target_epoch < s->timers[oldest].target_epoch) {
            oldest = i;
        }
    }
    if (slot < 0) {
        /* Full: the one ending soonest gives way, as face.c's slots do. */
        slot = free_slot >= 0 ? free_slot : oldest;
    }
    alarm_timer_t *t = &s->timers[slot];
    memset(t, 0, sizeof(*t));
    copy_id(t->id, id);
    t->target_epoch = target_epoch;
    t->seconds = seconds;
    t->active = true;
    s->dirty = true;
    return true;
}

bool alarm_store_timer_clear(alarm_store_t *s, const char *id)
{
    if (id == NULL) {
        return false;
    }
    for (int i = 0; i < ALARM_MAX_TIMERS; i++) {
        if (s->timers[i].active && same_id(s->timers[i].id, id)) {
            memset(&s->timers[i], 0, sizeof(s->timers[i]));
            s->dirty = true;
            return true;
        }
    }
    return false;
}

void alarm_store_timer_clear_all(alarm_store_t *s)
{
    for (int i = 0; i < ALARM_MAX_TIMERS; i++) {
        if (s->timers[i].active) {
            s->dirty = true;
        }
        memset(&s->timers[i], 0, sizeof(s->timers[i]));
    }
}

int alarm_store_recover(alarm_store_t *s, int64_t now_epoch)
{
    if (!alarm_clock_valid(now_epoch)) {
        return 0;
    }
    int active = 0;
    for (int i = 0; i < ALARM_MAX_TIMERS; i++) {
        alarm_timer_t *t = &s->timers[i];
        if (!t->active) {
            continue;
        }
        if (t->target_epoch + ALARM_TIMER_GRACE_S < now_epoch) {
            memset(t, 0, sizeof(*t));
            s->dirty = true;
            continue;
        }
        active++;
    }
    for (int i = 0; i < ALARM_MAX_ALARMS; i++) {
        alarm_rec_t *a = &s->alarms[i];
        if (a->snooze_until_epoch > 0 && a->snooze_until_epoch + ALARM_TIMER_GRACE_S < now_epoch) {
            a->snooze_until_epoch = 0;
            if (a->weekday_mask == 0) {
                a->enabled = false;
            }
            s->dirty = true;
        }
    }
    return active;
}

const alarm_timer_t *alarm_store_timer_at(const alarm_store_t *s, int index)
{
    if (index < 0 || index >= ALARM_MAX_TIMERS || !s->timers[index].active) {
        return NULL;
    }
    return &s->timers[index];
}

bool alarm_store_alarm_set(alarm_store_t *s, const char *id, int hour, int minute, uint8_t weekday_mask,
                           bool enabled)
{
    if (id == NULL || id[0] == '\0' || hour < 0 || hour > 23 || minute < 0 || minute > 59) {
        return false;
    }
    int slot = -1;
    for (int i = 0; i < ALARM_MAX_ALARMS; i++) {
        if (s->alarms[i].id[0] != '\0' && same_id(s->alarms[i].id, id)) {
            slot = i;
            break;
        }
    }
    int32_t last = -1;
    if (slot >= 0) {
        last = s->alarms[slot].last_fired_day;
        if (s->ringing == slot) {
            s->ringing = -1;
        }
    } else {
        for (int i = 0; i < ALARM_MAX_ALARMS; i++) {
            if (s->alarms[i].id[0] == '\0') {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0) {
        return false;
    }
    alarm_rec_t *a = &s->alarms[slot];
    memset(a, 0, sizeof(*a));
    copy_id(a->id, id);
    a->hour = (uint8_t)hour;
    a->minute = (uint8_t)minute;
    a->weekday_mask = (uint8_t)(weekday_mask & ALARM_EVERY_DAY);
    a->enabled = enabled;
    a->last_fired_day = last;
    s->dirty = true;
    return true;
}

bool alarm_store_alarm_delete(alarm_store_t *s, const char *id)
{
    if (id == NULL) {
        return false;
    }
    for (int i = 0; i < ALARM_MAX_ALARMS; i++) {
        if (s->alarms[i].id[0] != '\0' && same_id(s->alarms[i].id, id)) {
            memset(&s->alarms[i], 0, sizeof(s->alarms[i]));
            s->alarms[i].last_fired_day = -1;
            if (s->ringing == i) {
                s->ringing = -1;
            }
            s->dirty = true;
            return true;
        }
    }
    return false;
}

int alarm_store_alarm_count(const alarm_store_t *s)
{
    int n = 0;
    for (int i = 0; i < ALARM_MAX_ALARMS; i++) {
        if (s->alarms[i].id[0] != '\0') {
            n++;
        }
    }
    return n;
}

static void start_ring(alarm_store_t *s, int index, int64_t epoch)
{
    s->ringing = index;
    s->ring_since_epoch = epoch;
}

alarm_event_t alarm_store_tick(alarm_store_t *s, const alarm_now_t *now)
{
    if (now == NULL || !alarm_clock_valid(now->epoch)) {
        return ALARM_EV_NONE;
    }
    if (s->ringing >= 0) {
        if (now->epoch - s->ring_since_epoch >= ALARM_RING_TIMEOUT_S) {
            alarm_store_dismiss(s);
            return ALARM_EV_TIMEOUT;
        }
        return ALARM_EV_NONE;
    }
    int now_min = now->hour * 60 + now->minute;
    for (int i = 0; i < ALARM_MAX_ALARMS; i++) {
        alarm_rec_t *a = &s->alarms[i];
        if (a->id[0] == '\0' || !a->enabled) {
            continue;
        }
        if (a->snooze_until_epoch > 0) {
            if (now->epoch >= a->snooze_until_epoch) {
                a->snooze_until_epoch = 0;
                s->dirty = true;
                start_ring(s, i, now->epoch);
                return ALARM_EV_FIRE;
            }
            continue; /* snoozed: its schedule waits for the snooze */
        }
        if (a->weekday_mask != 0 && (a->weekday_mask & ALARM_DAY(now->wday)) == 0) {
            continue;
        }
        if (a->last_fired_day == now->day) {
            continue;
        }
        int delta = now_min - (a->hour * 60 + a->minute);
        if (delta >= 0 && delta < ALARM_FIRE_WINDOW_MIN) {
            a->last_fired_day = now->day;
            s->dirty = true;
            start_ring(s, i, now->epoch);
            return ALARM_EV_FIRE;
        }
    }
    return ALARM_EV_NONE;
}

bool alarm_store_ringing(const alarm_store_t *s)
{
    return s->ringing >= 0;
}

bool alarm_store_snoozed(const alarm_store_t *s)
{
    for (int i = 0; i < ALARM_MAX_ALARMS; i++) {
        if (s->alarms[i].id[0] != '\0' && s->alarms[i].enabled && s->alarms[i].snooze_until_epoch > 0) {
            return true;
        }
    }
    return false;
}

bool alarm_store_snooze(alarm_store_t *s, int64_t now_epoch)
{
    if (s->ringing < 0) {
        return false;
    }
    s->alarms[s->ringing].snooze_until_epoch = now_epoch + ALARM_SNOOZE_S;
    s->ringing = -1;
    s->dirty = true;
    return true;
}

bool alarm_store_dismiss(alarm_store_t *s)
{
    int idx = s->ringing;
    if (idx < 0) {
        for (int i = 0; i < ALARM_MAX_ALARMS; i++) {
            if (s->alarms[i].id[0] != '\0' && s->alarms[i].enabled && s->alarms[i].snooze_until_epoch > 0) {
                idx = i;
                break;
            }
        }
    }
    if (idx < 0) {
        return false;
    }
    alarm_rec_t *a = &s->alarms[idx];
    a->snooze_until_epoch = 0;
    if (a->weekday_mask == 0) {
        a->enabled = false; /* a one-off is done; a weekday alarm waits for its next day */
    }
    s->ringing = -1;
    s->dirty = true;
    return true;
}

/* ---- blob ------------------------------------------------------------- */

static uint8_t *put_u32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) {
        *p++ = (uint8_t)(v >> (8 * i));
    }
    return p;
}

static uint8_t *put_i64(uint8_t *p, int64_t v)
{
    uint64_t u = (uint64_t)v;
    for (int i = 0; i < 8; i++) {
        *p++ = (uint8_t)(u >> (8 * i));
    }
    return p;
}

static const uint8_t *get_u32(const uint8_t *p, uint32_t *v)
{
    *v = 0;
    for (int i = 0; i < 4; i++) {
        *v |= (uint32_t)p[i] << (8 * i);
    }
    return p + 4;
}

static const uint8_t *get_i64(const uint8_t *p, int64_t *v)
{
    uint64_t u = 0;
    for (int i = 0; i < 8; i++) {
        u |= (uint64_t)p[i] << (8 * i);
    }
    *v = (int64_t)u;
    return p + 8;
}

size_t alarm_store_encode(const alarm_store_t *s, uint8_t *buf, size_t cap)
{
    if (buf == NULL || cap < BLOB_BYTES) {
        return 0;
    }
    memset(buf, 0, BLOB_BYTES);
    uint8_t *p = buf;
    *p++ = BLOB_MAGIC0;
    *p++ = BLOB_MAGIC1;
    *p++ = BLOB_MAGIC2;
    *p++ = BLOB_MAGIC3;
    *p++ = BLOB_VERSION;
    for (int i = 0; i < ALARM_MAX_TIMERS; i++) {
        const alarm_timer_t *t = &s->timers[i];
        *p++ = t->active ? 1 : 0;
        memcpy(p, t->id, ALARM_ID_MAX);
        p[ALARM_ID_MAX - 1] = '\0';
        p += ALARM_ID_MAX;
        p = put_i64(p, t->target_epoch);
        p = put_u32(p, (uint32_t)t->seconds);
    }
    for (int i = 0; i < ALARM_MAX_ALARMS; i++) {
        const alarm_rec_t *a = &s->alarms[i];
        memcpy(p, a->id, ALARM_ID_MAX);
        p[ALARM_ID_MAX - 1] = '\0';
        p += ALARM_ID_MAX;
        *p++ = a->hour;
        *p++ = a->minute;
        *p++ = a->weekday_mask;
        *p++ = a->enabled ? 1 : 0;
        p = put_i64(p, a->snooze_until_epoch);
        p = put_u32(p, (uint32_t)a->last_fired_day);
    }
    return (size_t)(p - buf);
}

bool alarm_store_decode(alarm_store_t *s, const uint8_t *buf, size_t len)
{
    alarm_store_init(s);
    if (buf == NULL || len != BLOB_BYTES || buf[0] != BLOB_MAGIC0 || buf[1] != BLOB_MAGIC1 ||
        buf[2] != BLOB_MAGIC2 || buf[3] != BLOB_MAGIC3 || buf[4] != BLOB_VERSION) {
        return false;
    }
    alarm_store_t tmp;
    alarm_store_init(&tmp);
    const uint8_t *p = buf + 5;
    for (int i = 0; i < ALARM_MAX_TIMERS; i++) {
        alarm_timer_t *t = &tmp.timers[i];
        uint32_t secs = 0;
        t->active = *p++ != 0;
        memcpy(t->id, p, ALARM_ID_MAX);
        t->id[ALARM_ID_MAX - 1] = '\0';
        p += ALARM_ID_MAX;
        p = get_i64(p, &t->target_epoch);
        p = get_u32(p, &secs);
        t->seconds = (int32_t)secs;
        if (t->active && (t->id[0] == '\0' || t->seconds <= 0)) {
            return false;
        }
    }
    for (int i = 0; i < ALARM_MAX_ALARMS; i++) {
        alarm_rec_t *a = &tmp.alarms[i];
        uint32_t last = 0;
        memcpy(a->id, p, ALARM_ID_MAX);
        a->id[ALARM_ID_MAX - 1] = '\0';
        p += ALARM_ID_MAX;
        a->hour = *p++;
        a->minute = *p++;
        a->weekday_mask = *p++;
        a->enabled = *p++ != 0;
        p = get_i64(p, &a->snooze_until_epoch);
        p = get_u32(p, &last);
        a->last_fired_day = (int32_t)last;
        if (a->id[0] != '\0' && (a->hour > 23 || a->minute > 59 || a->weekday_mask > ALARM_EVERY_DAY)) {
            return false;
        }
    }
    *s = tmp;
    return true;
}
