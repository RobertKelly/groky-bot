#include "face_present.h"

#include <string.h>

void fpr_slots_reset(fpr_slots_t *s)
{
    memset(s, 0, sizeof(*s));
}

static fvx_rect_t align_rect(fvx_rect_t r, int w, int h)
{
    r.x0 = r.x0 < 0 ? 0 : r.x0;
    r.y0 = r.y0 < 0 ? 0 : r.y0;
    r.x1 = r.x1 > w ? w : r.x1;
    r.y1 = r.y1 > h ? h : r.y1;
    if (r.x1 <= r.x0 || r.y1 <= r.y0) {
        r.x0 = r.y0 = r.x1 = r.y1 = 0;
        return r;
    }
    r.x0 -= r.x0 % FPR_ALIGN_X;
    r.x1 += (FPR_ALIGN_X - r.x1 % FPR_ALIGN_X) % FPR_ALIGN_X;
    r.x1 = r.x1 > w ? w : r.x1;
    return r;
}

fvx_rect_t fpr_region(fpr_slots_t *s, const void *fb, fvx_rect_t box, uint32_t fg, uint32_t bg, int w, int h)
{
    fvx_rect_t full = {0, 0, w, h};
    fvx_rect_t r;
    fpr_slot_t *slot = NULL;
    int i;
    for (i = 0; i < FPR_SLOTS; i++) {
        if (s->slot[i].fb == fb && fb != NULL) {
            slot = &s->slot[i];
            break;
        }
    }
    if (slot == NULL) {
        slot = &s->slot[s->next];
        s->next = (s->next + 1) % FPR_SLOTS;
        memset(slot, 0, sizeof(*slot));
        slot->fb = fb;
    }
    if (!slot->valid || slot->fg != fg || slot->bg != bg) {
        r = full;
    } else {
        r = align_rect(fvx_rect_union(slot->box, box), w, h);
    }
    slot->box = box;
    slot->fg = fg;
    slot->bg = bg;
    slot->valid = 1;
    return r;
}

void fpr_pace_init(fpr_pace_t *p, int64_t period_us, int64_t now_us)
{
    p->period_us = period_us > 0 ? period_us : 1;
    p->last_us = now_us;
    p->next_us = now_us;
}

int fpr_pace_due(fpr_pace_t *p, int64_t now_us, int *dt_ms)
{
    int64_t dt;
    if (now_us + FPR_SLACK_US < p->next_us) {
        return 0;
    }
    dt = (now_us - p->last_us) / 1000;
    if (dt < 0) {
        dt = 0;
    }
    if (dt > FPR_MAX_DT_MS) {
        dt = FPR_MAX_DT_MS;
    }
    if (dt_ms != NULL) {
        *dt_ms = (int)dt;
    }
    p->last_us = now_us;
    p->next_us += p->period_us;
    if (p->next_us + FPR_SLACK_US <= now_us) {
        p->next_us = now_us + p->period_us;
    }
    return 1;
}

void fpr_gate_init(fpr_gate_t *g)
{
    g->calm = 0;
    g->on = 0;
}

int fpr_gate_update(fpr_gate_t *g, int eligible)
{
    if (!eligible) {
        g->calm = 0;
        g->on = 0;
        return 0;
    }
    if (g->calm < FPR_ENTER_TICKS) {
        g->calm++;
    }
    if (g->calm >= FPR_ENTER_TICKS) {
        g->on = 1;
    }
    return g->on;
}

uint16_t fpr_rgb565(uint32_t rgb)
{
    uint32_t r = (rgb >> 16) & 0xFF;
    uint32_t g = (rgb >> 8) & 0xFF;
    uint32_t b = rgb & 0xFF;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}
