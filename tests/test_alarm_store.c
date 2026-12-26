/* Persisted timers and weekday alarms: blob round trip, reboot
 * recovery, weekday matching, ringing, snooze and dismiss.
 * gcc -Wall -Werror -Wextra -I main tests/test_alarm_store.c main/alarm_store.c */
#include "alarm_store.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

/* Thursday 2026-12-17 18:43:05 UTC; the tests treat UTC as local. */
#define T0 1797532985LL

static alarm_now_t at(int64_t epoch)
{
    time_t t = (time_t)epoch;
    struct tm tm;
    gmtime_r(&t, &tm);
    return alarm_now_make(epoch, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_wday, tm.tm_hour, tm.tm_min);
}

static void test_calendar(void)
{
    expect("day 0 is 1970-01-01", alarm_day_number(1970, 1, 1) == 0);
    alarm_now_t n = at(T0);
    expect("day number matches the epoch", n.day == (int32_t)(T0 / 86400) && n.wday == 4 && n.hour == 18);
    expect("leap day", alarm_day_number(2028, 3, 1) - alarm_day_number(2028, 2, 28) == 2);
    expect("clock valid after 2023", alarm_clock_valid(T0) && !alarm_clock_valid(1000));
}

static void test_timers(void)
{
    alarm_store_t s;
    alarm_store_init(&s);
    expect("no timer without a wall clock", !alarm_store_timer_set(&s, "local-1", 5000, 60));
    expect("timer saved", alarm_store_timer_set(&s, "local-1", T0 + 300, 300) && s.dirty);
    expect("same id replaces", alarm_store_timer_set(&s, "local-1", T0 + 600, 600) &&
                                   alarm_store_timer_at(&s, 0)->target_epoch == T0 + 600 &&
                                   alarm_store_timer_at(&s, 1) == NULL);
    for (int i = 0; i < ALARM_MAX_TIMERS; i++) {
        char id[16];
        snprintf(id, sizeof(id), "t%d", i);
        alarm_store_timer_set(&s, id, T0 + 1000 + i, 60);
    }
    int active = 0;
    for (int i = 0; i < ALARM_MAX_TIMERS; i++) {
        active += alarm_store_timer_at(&s, i) != NULL;
    }
    expect("full: the soonest gives way", active == ALARM_MAX_TIMERS);
    expect("clear by id", alarm_store_timer_clear(&s, "t3") && !alarm_store_timer_clear(&s, "t3"));
    alarm_store_timer_clear_all(&s);
    expect("clear all", alarm_store_timer_at(&s, 0) == NULL && alarm_store_timer_at(&s, 1) == NULL);
}

static void test_blob_and_reboot(void)
{
    alarm_store_t s;
    alarm_store_init(&s);
    alarm_store_timer_set(&s, "local-2", T0 + 120, 300);         /* still running after reboot */
    alarm_store_timer_set(&s, "old-9", T0 - 300, 600);           /* ended 5 min ago: rings */
    alarm_store_timer_set(&s, "old", T0 - 3600, 60);             /* ended an hour ago: dropped */
    alarm_store_alarm_set(&s, "wake", 7, 30, ALARM_WEEKDAYS, true);
    alarm_store_alarm_set(&s, "nap", 15, 0, 0, true);
    s.alarms[1].snooze_until_epoch = T0 + 100;
    s.alarms[0].last_fired_day = 20000;
    static uint8_t blob[ALARM_BLOB_MAX];
    size_t n = alarm_store_encode(&s, blob, sizeof(blob));
    expect("encode fits the NVS blob", n > 0 && n <= ALARM_BLOB_MAX);
    expect("short buffer refused", alarm_store_encode(&s, blob, 16) == 0);

    alarm_store_t r;
    expect("decode round trip", alarm_store_decode(&r, blob, n));
    expect("alarms survive", r.alarms[0].hour == 7 && r.alarms[0].minute == 30 &&
                                 r.alarms[0].weekday_mask == ALARM_WEEKDAYS && r.alarms[0].enabled &&
                                 r.alarms[0].last_fired_day == 20000 && strcmp(r.alarms[1].id, "nap") == 0 &&
                                 r.alarms[1].snooze_until_epoch == T0 + 100);
    expect("runtime state is not persisted", r.ringing == -1 && !r.dirty);
    expect("recovery waits for a valid clock", alarm_store_recover(&r, 1000) == 0);
    expect("recovery keeps running and just-ended timers", alarm_store_recover(&r, T0) == 2 && r.dirty);
    int kept = 0;
    for (int i = 0; i < ALARM_MAX_TIMERS; i++) {
        const alarm_timer_t *t = alarm_store_timer_at(&r, i);
        kept += t != NULL && (strcmp(t->id, "local-2") == 0 || strcmp(t->id, "old-9") == 0);
    }
    expect("the hour-old timer is gone", kept == 2);

    blob[0] = 'X';
    expect("bad magic rejected, store left empty", !alarm_store_decode(&r, blob, n) && alarm_store_alarm_count(&r) == 0);
    blob[0] = 'B';
    expect("wrong size rejected", !alarm_store_decode(&r, blob, n - 1));
    blob[4] = 99;
    expect("unknown version rejected", !alarm_store_decode(&r, blob, n));
}

static void test_alarms(void)
{
    alarm_store_t s;
    alarm_store_init(&s);
    expect("bad hour refused", !alarm_store_alarm_set(&s, "x", 24, 0, ALARM_EVERY_DAY, true));
    /* 18:44 on weekdays; T0 is Thursday 18:43. */
    alarm_store_alarm_set(&s, "w", 18, 44, ALARM_WEEKDAYS, true);
    alarm_now_t n = at(T0);
    expect("not yet", alarm_store_tick(&s, &n) == ALARM_EV_NONE && !alarm_store_ringing(&s));
    n = at(T0 + 60);
    expect("fires on its minute", alarm_store_tick(&s, &n) == ALARM_EV_FIRE && alarm_store_ringing(&s));
    expect("one alarm rings at a time", alarm_store_tick(&s, &n) == ALARM_EV_NONE);
    expect("tap snoozes 9 minutes", alarm_store_snooze(&s, n.epoch) && !alarm_store_ringing(&s) &&
                                        alarm_store_snoozed(&s) &&
                                        s.alarms[0].snooze_until_epoch == n.epoch + ALARM_SNOOZE_S);
    n = at(T0 + 60 + 120);
    expect("same day never fires twice", alarm_store_tick(&s, &n) == ALARM_EV_NONE);
    n = at(T0 + 60 + ALARM_SNOOZE_S);
    expect("rings again after the snooze", alarm_store_tick(&s, &n) == ALARM_EV_FIRE);
    expect("double tap / long press dismisses", alarm_store_dismiss(&s) && !alarm_store_ringing(&s) &&
                                                    !alarm_store_snoozed(&s));
    expect("a weekday alarm stays enabled", s.alarms[0].enabled);
    expect("nothing left to dismiss", !alarm_store_dismiss(&s) && !alarm_store_snooze(&s, n.epoch));

    /* Friday fires, Saturday (not a weekday) does not. */
    n = at(T0 + 86400 + 60);
    expect("next weekday fires", n.wday == 5 && alarm_store_tick(&s, &n) == ALARM_EV_FIRE);
    alarm_store_dismiss(&s);
    n = at(T0 + 2 * 86400 + 60);
    expect("weekend skipped", n.wday == 6 && alarm_store_tick(&s, &n) == ALARM_EV_NONE);

    /* A late tick inside the window still fires; past it, it waits a day. */
    alarm_store_t late;
    alarm_store_init(&late);
    alarm_store_alarm_set(&late, "late", 18, 42, ALARM_EVERY_DAY, true);
    n = at(T0);
    expect("one minute late still fires", alarm_store_tick(&late, &n) == ALARM_EV_FIRE);
    alarm_store_init(&late);
    alarm_store_alarm_set(&late, "late", 18, 40, ALARM_EVERY_DAY, true);
    expect("three minutes late waits for tomorrow", alarm_store_tick(&late, &n) == ALARM_EV_NONE);

    /* A one-off alarm is disabled once dismissed; unanswered ringing stops. */
    alarm_store_t once;
    alarm_store_init(&once);
    alarm_store_alarm_set(&once, "once", 18, 43, 0, true);
    n = at(T0);
    expect("one-off fires", alarm_store_tick(&once, &n) == ALARM_EV_FIRE);
    n = at(T0 + ALARM_RING_TIMEOUT_S);
    expect("unanswered ringing times out", alarm_store_tick(&once, &n) == ALARM_EV_TIMEOUT &&
                                               !alarm_store_ringing(&once) && !once.alarms[0].enabled);
    expect("edit keeps last fired day",
           alarm_store_alarm_set(&once, "once", 18, 43, 0, true) && once.alarms[0].last_fired_day == n.day &&
               alarm_store_tick(&once, &n) == ALARM_EV_NONE);
    expect("delete", alarm_store_alarm_delete(&once, "once") && alarm_store_alarm_count(&once) == 0);
    expect("disabled alarms never fire", alarm_store_alarm_set(&once, "off", 18, 43, 0, false) &&
                                             alarm_store_tick(&once, &n) == ALARM_EV_NONE);
}

int main(void)
{
    test_calendar();
    test_timers();
    test_blob_and_reboot();
    test_alarms();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("alarm store ok\n");
    return 0;
}
