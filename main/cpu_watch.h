#pragma once

#include <stdbool.h>
#include <stdint.h>

/* CPU0 sampler. A hardware timer interrupt on core 0 records which task is
 * running every CPU_WATCH_SAMPLE_US. IDLE0 only runs when nothing else on core 0
 * is ready, so the idle share and the longest run without idle name the
 * task that starves IDLE0 into a task watchdog trip.
 *
 * The tick hook also runs while the flash cache is off (a flash read or
 * write on either core). Reading the task name there, in flash code,
 * panics with a Cache error. So the sample
 * path only stores the task handle as a number: no string calls, no
 * dereference of the handle (TCBs can live in PSRAM), no library calls.
 * Names are looked up later, from a task, through cpu_watch_name_fn.
 * Pure logic here so the host test can drive it. */

#if defined(ESP_PLATFORM)
#include "esp_attr.h"
#define CPU_WATCH_IRAM IRAM_ATTR
#else
#define CPU_WATCH_IRAM
#endif

#define CPU_WATCH_SLOTS 12
#define CPU_WATCH_NAME 16
/* 7.3 ms, not the 10 ms FreeRTOS tick. Sampling in the tick hook shows
 * esp_timer 97%, idle 0% with no watchdog trip: the LVGL tick is an
 * esp_timer on the same systimer, so its wakeup lands on every tick.
 * A period that is no multiple of 5 or 10 ms walks across that phase. */
#define CPU_WATCH_SAMPLE_US 7300u
#define CPU_WATCH_MS(samples) ((uint32_t)(((uint64_t)(samples) * CPU_WATCH_SAMPLE_US) / 1000u))
/* A run without idle this long (2 s) is logged as a stall (watchdog is 5 s). */
#define CPU_WATCH_STALL_TICKS (2000000u / CPU_WATCH_SAMPLE_US)
/* Periodic snapshot period, in ms. */
#define CPU_WATCH_REPORT_MS 30000u
/* Recent samples kept so a task can ask which tasks ran during a span of
 * samples (audio loop stall split). 64 samples is about 467 ms. */
#define CPU_WATCH_RING 64u
/* The overflow slot's id. */
#define CPU_WATCH_OTHER ((uintptr_t)1)

typedef struct {
    uintptr_t id;
    uint32_t ticks;
} cpu_watch_slot_t;

typedef struct {
    cpu_watch_slot_t slot[CPU_WATCH_SLOTS];
    int used;
    uint32_t total;
    uint32_t idle;
    uint32_t run;          /* ticks since idle last ran */
    uint32_t run_max;
    uintptr_t run_id;      /* leader of the current run */
    uint32_t run_lead;
    uintptr_t max_id;      /* leader of the longest run */
    bool stall_pending;
    uint32_t stall_ticks;
    uintptr_t stall_id;
    uintptr_t ring[CPU_WATCH_RING]; /* sample n (1-based) is ring[(n - 1) % CPU_WATCH_RING] */
} cpu_watch_t;

/* Who ran during samples (from_seq, to_seq], where seq is cpu_watch_t.total
 * read at the start and end of the span. */
typedef struct {
    uint32_t samples;
    uint32_t self;     /* samples where self ran */
    uint32_t other;    /* samples where another task ran */
    uintptr_t other_id; /* most common other task, 0 if none */
    bool truncated;    /* the span is older than the ring */
} cpu_watch_span_t;

/* Writes the name for id into out. Called from a task, never the ISR. */
typedef void (*cpu_watch_name_fn)(uintptr_t id, char *out, uint32_t out_len);

void cpu_watch_reset(cpu_watch_t *w);
/* One tick on core 0. ISR-safe: plain loads and stores on w only. */
CPU_WATCH_IRAM void cpu_watch_sample(cpu_watch_t *w, uintptr_t id, bool is_idle);
/* Take a finished stall, if one is waiting to be logged. */
bool cpu_watch_take_stall(cpu_watch_t *w, uintptr_t *id, uint32_t *ticks);
/* Copy and clear the window so the slow formatting runs outside the lock.
 * A run still open carries into the next window. */
void cpu_watch_take_window(cpu_watch_t *w, cpu_watch_t *out);
/* Format "cpu0 30000 ms idle 12% lvgl 60% ... longest run 860 ms lvgl" from
 * a window taken with cpu_watch_take_window. Returns the length written. */
int cpu_watch_format(const cpu_watch_t *win, cpu_watch_name_fn name, char *out, uint32_t out_len);
/* ISR-safe copy of the sampler state, for cpu_watch_span_count. */
void cpu_watch_copy(cpu_watch_t *out);
/* The sampler's sample count (cpu_watch_t.total) only. Reading it at the
 * start and end of a span avoids copying the whole state, under the sampler
 * lock, inside the span being measured. */
uint32_t cpu_watch_seq(void);
/* Count, in a copy taken with cpu_watch_copy, the samples in
 * (from_seq, to_seq] that ran self and that ran another task. */
void cpu_watch_span_count(const cpu_watch_t *snap, uint32_t from_seq, uint32_t to_seq, uintptr_t self,
                         cpu_watch_span_t *out);
