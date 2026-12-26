#pragma once

#include <stdbool.h>
#include <stdint.h>

#define UX_DIM_MIN_PCT 10
#define UX_DIM_MAX_PCT 100
#define UX_DIM_NIGHT_PCT 5
#define UX_DIM_WAKE_MS 30000
#define UX_DIM_DND_NUM 50
#define UX_DIM_DND_DROP 10
#define UX_DIM_FLOOR_PCT 3
#define UX_DIM_UP_PCT_PER_S 400
#define UX_DIM_DOWN_PCT_PER_S 60

typedef struct {
    int level_pct;
    bool auto_dim;
    int quiet_start_h;
    int quiet_end_h;
    int64_t wake_until_ms;
    int out_x100;
    bool started;
} ux_dimmer_t;

void ux_dimmer_init(ux_dimmer_t *d, int level_pct, bool auto_dim, int quiet_start_h, int quiet_end_h);
int ux_dimmer_clamp_level(int pct);
void ux_dimmer_set_level(ux_dimmer_t *d, int pct);
bool ux_dimmer_quiet(const ux_dimmer_t *d, int minute_of_day, bool time_valid);
void ux_dimmer_touch(ux_dimmer_t *d, int64_t now_ms);
bool ux_dimmer_night(const ux_dimmer_t *d, int64_t now_ms, int minute_of_day, bool time_valid,
                     bool show_night);
int ux_dimmer_target(const ux_dimmer_t *d, int64_t now_ms, int minute_of_day, bool time_valid,
                     bool show_night, bool dnd);
int ux_dimmer_step(ux_dimmer_t *d, int target_pct, int dt_ms);
