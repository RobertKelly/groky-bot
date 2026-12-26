#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Persisted one-shot timers and recurring weekday alarms. Pure C, host
 * tested; groky_alerts.c keeps the encoded blob in NVS namespace
 * "groky_alarm" (key "state") and saves it off the LVGL task.
 *
 * A ringing alarm is a pulsing rim and a repeating earcon, never words:
 *   single tap             -> snooze 9 minutes (ALARM_SNOOZE_S)
 *   double tap / long press -> dismiss (a recurring alarm stays enabled
 *                              for its next weekday; a one-off is disabled)
 * One-shot timers ring through face.c's timer arcs; this store only keeps
 * them across a reboot. */

#define ALARM_MAX_TIMERS 4
#define ALARM_MAX_ALARMS 8
#define ALARM_ID_MAX 40
#define ALARM_SNOOZE_S 540
#define ALARM_RING_TIMEOUT_S 120   /* unanswered ringing stops by itself */
#define ALARM_FIRE_WINDOW_MIN 2    /* a late tick still fires within 2 minutes */
#define ALARM_TIMER_GRACE_S 600    /* a timer that ended during a reboot still rings */
#define ALARM_CLOCK_VALID_EPOCH 1700000000LL

/* Weekday bits: bit 0 = Sunday .. bit 6 = Saturday (struct tm tm_wday). */
#define ALARM_DAY(wday) (1u << (wday))
#define ALARM_WEEKDAYS 0x3Eu
#define ALARM_EVERY_DAY 0x7Fu

typedef struct {
    char id[ALARM_ID_MAX];
    int64_t target_epoch;
    int32_t seconds; /* full length, for the countdown arc */
    bool active;
} alarm_timer_t;

typedef struct {
    char id[ALARM_ID_MAX];
    uint8_t hour;         /* 0..23 local */
    uint8_t minute;       /* 0..59 */
    uint8_t weekday_mask; /* 0 = one-off at the next hour:minute */
    bool enabled;
    int64_t snooze_until_epoch; /* 0 = not snoozed */
    int32_t last_fired_day;     /* local day number, -1 never */
} alarm_rec_t;

/* Wall clock as the caller's localtime_r sees it. */
typedef struct {
    int64_t epoch;
    int32_t day;    /* local days since 1970-01-01 */
    int wday;       /* 0 = Sunday */
    int hour;
    int minute;
} alarm_now_t;

typedef struct {
    alarm_timer_t timers[ALARM_MAX_TIMERS];
    alarm_rec_t alarms[ALARM_MAX_ALARMS];
    /* Runtime only, never persisted. */
    int ringing;           /* alarm index ringing now, -1 none */
    int64_t ring_since_epoch;
    bool dirty;            /* something to save */
} alarm_store_t;

typedef enum {
    ALARM_EV_NONE = 0,
    ALARM_EV_FIRE,    /* an alarm (or its snooze) started ringing */
    ALARM_EV_TIMEOUT, /* ringing ran ALARM_RING_TIMEOUT_S unanswered: dismissed */
} alarm_event_t;

void alarm_store_init(alarm_store_t *s);
bool alarm_clock_valid(int64_t epoch);
/* Build an alarm_now_t from local broken-down time (tests and firmware). */
alarm_now_t alarm_now_make(int64_t epoch, int year, int month, int mday, int wday, int hour, int minute);
int32_t alarm_day_number(int year, int month, int mday);

/* Timers: set replaces by id; returns false when the id is empty or the
 * clock is not valid yet (a timer without a wall clock is not saved). */
bool alarm_store_timer_set(alarm_store_t *s, const char *id, int64_t target_epoch, int32_t seconds);
bool alarm_store_timer_clear(alarm_store_t *s, const char *id);
void alarm_store_timer_clear_all(alarm_store_t *s);
/* After a reboot, once the clock is valid: drops timers that ended more
 * than ALARM_TIMER_GRACE_S ago and stale snoozes. Returns how many timers
 * are still active (face.c takes them back with alarm_store_timer_at). */
int alarm_store_recover(alarm_store_t *s, int64_t now_epoch);
const alarm_timer_t *alarm_store_timer_at(const alarm_store_t *s, int index);

/* Alarms. set replaces by id (keeping last_fired_day so an edit in the
 * minute it fired does not fire again). */
bool alarm_store_alarm_set(alarm_store_t *s, const char *id, int hour, int minute, uint8_t weekday_mask,
                           bool enabled);
bool alarm_store_alarm_delete(alarm_store_t *s, const char *id);
int alarm_store_alarm_count(const alarm_store_t *s);

/* One tick (about once a second). Starts at most one alarm ringing. */
alarm_event_t alarm_store_tick(alarm_store_t *s, const alarm_now_t *now);
bool alarm_store_ringing(const alarm_store_t *s);
bool alarm_store_snoozed(const alarm_store_t *s);
/* Single tap while ringing. False when nothing rings. */
bool alarm_store_snooze(alarm_store_t *s, int64_t now_epoch);
/* Double tap / long press while ringing or snoozed. */
bool alarm_store_dismiss(alarm_store_t *s);

/* Versioned little-endian blob. encode returns bytes written (0 when cap
 * is too small); decode rejects a bad magic, version or size and leaves
 * the store empty then. */
#define ALARM_BLOB_MAX 1024
size_t alarm_store_encode(const alarm_store_t *s, uint8_t *buf, size_t cap);
bool alarm_store_decode(alarm_store_t *s, const uint8_t *buf, size_t len);
