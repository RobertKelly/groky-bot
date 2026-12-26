#pragma once

#include <stdint.h>

#include "face_vec_raster.h"

#define FPR_SLOTS 3
#define FPR_ALIGN_X 16
#define FPR_ENTER_TICKS 6
#define FPR_SLACK_US 3000
#define FPR_MAX_DT_MS 100

typedef struct {
    const void *fb;
    fvx_rect_t box;
    uint32_t fg;
    uint32_t bg;
    int valid;
} fpr_slot_t;

typedef struct {
    fpr_slot_t slot[FPR_SLOTS];
    int next;
} fpr_slots_t;

typedef struct {
    int64_t period_us;
    int64_t last_us;
    int64_t next_us;
} fpr_pace_t;

typedef struct {
    int calm;
    int on;
} fpr_gate_t;

void fpr_slots_reset(fpr_slots_t *s);
fvx_rect_t fpr_region(fpr_slots_t *s, const void *fb, fvx_rect_t box, uint32_t fg, uint32_t bg, int w, int h);

void fpr_pace_init(fpr_pace_t *p, int64_t period_us, int64_t now_us);
int fpr_pace_due(fpr_pace_t *p, int64_t now_us, int *dt_ms);

void fpr_gate_init(fpr_gate_t *g);
int fpr_gate_update(fpr_gate_t *g, int eligible);

uint16_t fpr_rgb565(uint32_t rgb);
