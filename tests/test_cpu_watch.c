#include "cpu_watch.h"

#include <stdio.h>
#include <string.h>

static int g_failed;

#define AUDIO ((uintptr_t)0x4ff40010)
#define LVGL ((uintptr_t)0x4ff40020)
#define FACE ((uintptr_t)0x4ff40030)

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

static void run(cpu_watch_t *w, uintptr_t id, int ticks, int idle)
{
    int i;
    for (i = 0; i < ticks; i++) {
        cpu_watch_sample(w, id, idle);
    }
}

static int name_calls;

static void name_of(uintptr_t id, char *out, uint32_t out_len)
{
    name_calls++;
    snprintf(out, out_len, "%s", id == AUDIO ? "audio" : id == LVGL ? "lvgl" : id == FACE ? "face" : "task");
}

int main(void)
{
    cpu_watch_t w;
    cpu_watch_t win;
    char line[200];
    char name[CPU_WATCH_NAME];
    uintptr_t id = 0;
    uint32_t ticks = 0;

    cpu_watch_reset(&w);
    /* Normal load: short bursts, idle in between. */
    for (int i = 0; i < 100; i++) {
        run(&w, AUDIO, 3, 0);
        run(&w, LVGL, 2, 0);
        run(&w, 0, 5, 1);
    }
    expect("sampling never asks for a name (the ISR cannot)", name_calls == 0);
    expect("short bursts are not a stall", !cpu_watch_take_stall(&w, &id, &ticks));
    cpu_watch_take_window(&w, &win);
    cpu_watch_format(&win, name_of, line, sizeof(line));
    printf("%s\n", line);
    expect("idle share is reported", strstr(line, "idle 50%") != NULL);
    expect("busiest task is named first", strstr(line, "audio 30% lvgl 20%") != NULL);
    {
        char want[40];
        snprintf(want, sizeof(want), "longest run %lu ms", (unsigned long)CPU_WATCH_MS(5));
        expect("longest run is 5 samples", strstr(line, want) != NULL);
        snprintf(want, sizeof(want), "cpu0 %lu ms", (unsigned long)CPU_WATCH_MS(1000));
        expect("window length is in ms", strstr(line, want) == line);
    }
    expect("window is cleared after take", w.total == 0 && w.used == 0 && w.idle == 0);

    /* IDLE0 starved for 4.2 s by lvgl, as in watchdog trip 2. */
    cpu_watch_reset(&w);
    run(&w, 0, 10, 1);
    run(&w, LVGL, 400, 0);
    run(&w, FACE, 20, 0);
    expect("stall is reported only once idle runs again", !cpu_watch_take_stall(&w, &id, &ticks));
    run(&w, 0, 1, 1);
    expect("stall is reported", cpu_watch_take_stall(&w, &id, &ticks));
    name_of(id, name, sizeof(name));
    printf("stall %s %lu\n", name, (unsigned long)ticks);
    expect("stall names lvgl", id == LVGL);
    expect("stall length is 420 ticks", ticks == 420);
    expect("stall is taken once", !cpu_watch_take_stall(&w, &id, &ticks));

    /* Audio hog, watchdog trip 1. */
    run(&w, AUDIO, 500, 0);
    run(&w, 0, 1, 1);
    expect("second stall names audio", cpu_watch_take_stall(&w, &id, &ticks) && id == AUDIO && ticks == 500);

    /* Just under the stall threshold stays quiet. */
    run(&w, LVGL, CPU_WATCH_STALL_TICKS - 1, 0);
    run(&w, 0, 1, 1);
    expect("run under 2 s is not a stall", !cpu_watch_take_stall(&w, &id, &ticks));

    /* A run still open at report time carries into the next window. */
    cpu_watch_reset(&w);
    run(&w, 0, 5, 1);
    run(&w, AUDIO, 300, 0);
    cpu_watch_take_window(&w, &win);
    expect("open run is kept across a window", w.run == 300 && w.run_max == 300 && w.max_id == AUDIO);
    run(&w, AUDIO, 10, 0);
    run(&w, 0, 1, 1);
    expect("open run still becomes a stall", cpu_watch_take_stall(&w, &id, &ticks) && ticks == 310);

    /* Many tasks do not overflow; extras land in "other". */
    cpu_watch_reset(&w);
    for (int i = 0; i < 40; i++) {
        run(&w, (uintptr_t)(0x1000 + i * 16), 1, 0);
    }
    expect("slot table stays bounded", w.used <= CPU_WATCH_SLOTS);
    expect("overflow ticks are kept", w.slot[CPU_WATCH_SLOTS - 1].id == CPU_WATCH_OTHER &&
                                          w.slot[CPU_WATCH_SLOTS - 1].ticks == 40 - (CPU_WATCH_SLOTS - 1));
    cpu_watch_take_window(&w, &win);
    cpu_watch_format(&win, name_of, line, sizeof(line));
    expect("overflow is labelled other", strstr(line, "other ") != NULL);

    /* Samples are not FreeRTOS ticks: 7.3 ms is no multiple of 5 or 10 ms. */
    expect("sample period is off the 5 ms grid", CPU_WATCH_SAMPLE_US % 5000u != 0 && 5000u % CPU_WATCH_SAMPLE_US != 0);
    expect("stall is about 2 s", CPU_WATCH_MS(CPU_WATCH_STALL_TICKS) >= 1990 && CPU_WATCH_MS(CPU_WATCH_STALL_TICKS) <= 2000);

    /* A short buffer is never overrun. */
    memset(line, 'x', sizeof(line));
    expect("format stays in bounds", cpu_watch_format(&win, name_of, line, 12) <= 11 && line[12] == 'x');

    /* Audio loop stall split: which tasks ran during a span of samples. */
    {
        static cpu_watch_t r;
        cpu_watch_span_t span;
        const uintptr_t audio = 0xa0, lvgl = 0xb0, idle = 0xc0;
        cpu_watch_reset(&r);
        for (int i = 0; i < 5; i++) {
            cpu_watch_sample(&r, audio, false);
        }
        uint32_t from = r.total;
        cpu_watch_sample(&r, audio, false);
        cpu_watch_sample(&r, lvgl, false);
        cpu_watch_sample(&r, lvgl, false);
        cpu_watch_sample(&r, idle, true);
        cpu_watch_sample(&r, audio, false);
        uint32_t to = r.total;
        cpu_watch_sample(&r, lvgl, false);
        cpu_watch_span_count(&r, from, to, audio, &span);
        expect("span counts its samples", span.samples == 5 && !span.truncated);
        expect("span splits self and other", span.self == 2 && span.other == 3);
        expect("span names the most common other task", span.other_id == lvgl);

        cpu_watch_span_count(&r, to, to, audio, &span);
        expect("empty span", span.samples == 0 && span.other == 0 && span.other_id == 0);

        /* Only audio ran: no other task. */
        from = r.total;
        cpu_watch_sample(&r, audio, false);
        cpu_watch_sample(&r, audio, false);
        cpu_watch_span_count(&r, from, r.total, audio, &span);
        expect("span with only the audio task", span.samples == 2 && span.other == 0);

        /* A span older than the ring is truncated to what the ring still has. */
        from = r.total;
        for (unsigned i = 0; i < CPU_WATCH_RING + 10; i++) {
            cpu_watch_sample(&r, (i % 2) ? lvgl : audio, false);
        }
        cpu_watch_span_count(&r, from, r.total, audio, &span);
        expect("old span is truncated", span.truncated && span.samples == CPU_WATCH_RING);
    }

    if (g_failed) {
        return 1;
    }
    printf("cpu watch checks passed\n");
    return 0;
}
