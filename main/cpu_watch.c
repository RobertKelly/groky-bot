#include "cpu_watch.h"

#include <stdio.h>
#include <string.h>

void cpu_watch_reset(cpu_watch_t *w)
{
    if (w != NULL) {
        memset(w, 0, sizeof(*w));
    }
}

/* No calls out of this function: it runs from the sampler ISR. The IRAM
 * placement is on the declaration in cpu_watch.h (IRAM_ATTR on both would
 * clash in section names). */
void cpu_watch_sample(cpu_watch_t *w, uintptr_t id, bool is_idle)
{
    int i;
    cpu_watch_slot_t *s = NULL;
    if (w == NULL) {
        return;
    }
    w->ring[w->total % CPU_WATCH_RING] = id;
    w->total++;
    if (is_idle) {
        w->idle++;
        if (w->run >= CPU_WATCH_STALL_TICKS && !w->stall_pending) {
            w->stall_pending = true;
            w->stall_ticks = w->run;
            w->stall_id = w->run_id;
        }
        w->run = 0;
        w->run_id = 0;
        w->run_lead = 0;
        return;
    }
    for (i = 0; i < w->used; i++) {
        if (w->slot[i].id == id) {
            s = &w->slot[i];
            break;
        }
    }
    if (s == NULL) {
        if (w->used < CPU_WATCH_SLOTS - 1) {
            s = &w->slot[w->used++];
            s->id = id;
            s->ticks = 0;
        } else {
            s = &w->slot[CPU_WATCH_SLOTS - 1];
            s->id = CPU_WATCH_OTHER;
            if (w->used < CPU_WATCH_SLOTS) {
                w->used = CPU_WATCH_SLOTS;
                s->ticks = 0;
            }
        }
    }
    s->ticks++;
    /* Majority vote for the run's leader. */
    if (w->run_lead == 0) {
        w->run_id = id;
        w->run_lead = 1;
    } else if (w->run_id == id) {
        w->run_lead++;
    } else {
        w->run_lead--;
    }
    w->run++;
    if (w->run > w->run_max) {
        w->run_max = w->run;
        w->max_id = w->run_id;
    }
}

bool cpu_watch_take_stall(cpu_watch_t *w, uintptr_t *id, uint32_t *ticks)
{
    if (w == NULL || !w->stall_pending) {
        return false;
    }
    if (id != NULL) {
        *id = w->stall_id;
    }
    if (ticks != NULL) {
        *ticks = w->stall_ticks;
    }
    w->stall_pending = false;
    return true;
}

void cpu_watch_take_window(cpu_watch_t *w, cpu_watch_t *out)
{
    if (w == NULL || out == NULL) {
        return;
    }
    *out = *w;
    w->total = 0;
    w->idle = 0;
    w->used = 0;
    w->run_max = w->run;
    w->max_id = w->run > 0 ? w->run_id : 0;
}

int cpu_watch_format(const cpu_watch_t *win, cpu_watch_name_fn name, char *out, uint32_t out_len)
{
    int n;
    int j;
    uint32_t total;
    bool used[CPU_WATCH_SLOTS] = {false};
    char label[CPU_WATCH_NAME];
    if (win == NULL || out == NULL || out_len == 0) {
        return 0;
    }
    total = win->total > 0 ? win->total : 1;
    n = snprintf(out, out_len, "cpu0 %lu ms idle %lu%%", (unsigned long)CPU_WATCH_MS(win->total),
                 (unsigned long)(win->idle * 100u / total));
    for (j = 0; j < 4 && n > 0 && (uint32_t)n < out_len; j++) {
        int best = -1;
        int i;
        for (i = 0; i < win->used && i < CPU_WATCH_SLOTS; i++) {
            if (used[i] || win->slot[i].ticks == 0) {
                continue;
            }
            if (best < 0 || win->slot[i].ticks > win->slot[best].ticks) {
                best = i;
            }
        }
        if (best < 0) {
            break;
        }
        used[best] = true;
        if (win->slot[best].id == CPU_WATCH_OTHER) {
            snprintf(label, sizeof(label), "other");
        } else if (name != NULL) {
            name(win->slot[best].id, label, sizeof(label));
        } else {
            snprintf(label, sizeof(label), "%lx", (unsigned long)win->slot[best].id);
        }
        n += snprintf(out + n, out_len - (uint32_t)n, " %s %lu%%", label,
                      (unsigned long)(win->slot[best].ticks * 100u / total));
    }
    if (n > 0 && (uint32_t)n < out_len) {
        if (win->run_max > 0 && name != NULL) {
            name(win->max_id, label, sizeof(label));
        } else {
            snprintf(label, sizeof(label), "-");
        }
        n += snprintf(out + n, out_len - (uint32_t)n, " longest run %lu ms %s",
                      (unsigned long)CPU_WATCH_MS(win->run_max), label);
    }
    if (n < 0) {
        return 0;
    }
    return (uint32_t)n < out_len ? n : (int)out_len - 1;
}

void cpu_watch_span_count(const cpu_watch_t *snap, uint32_t from_seq, uint32_t to_seq, uintptr_t self,
                         cpu_watch_span_t *out)
{
    uint32_t n;
    uint32_t best = 0;
    if (out == NULL) {
        return;
    }
    out->samples = 0;
    out->self = 0;
    out->other = 0;
    out->other_id = 0;
    out->truncated = false;
    if (snap == NULL || to_seq <= from_seq) {
        return;
    }
    if (to_seq > snap->total) {
        to_seq = snap->total;
    }
    /* Samples still in the ring are (total - CPU_WATCH_RING, total]. */
    if (snap->total > CPU_WATCH_RING && from_seq < snap->total - CPU_WATCH_RING) {
        from_seq = snap->total - CPU_WATCH_RING;
        out->truncated = true;
    }
    for (n = from_seq + 1; n <= to_seq; n++) {
        uintptr_t id = snap->ring[(n - 1) % CPU_WATCH_RING];
        uint32_t count = 0;
        uint32_t m;
        out->samples++;
        if (id == self) {
            out->self++;
            continue;
        }
        out->other++;
        for (m = from_seq + 1; m <= to_seq; m++) {
            if (snap->ring[(m - 1) % CPU_WATCH_RING] == id) {
                count++;
            }
        }
        if (count > best) {
            best = count;
            out->other_id = id;
        }
    }
}
