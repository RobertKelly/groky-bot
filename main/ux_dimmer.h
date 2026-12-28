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

/* Room light. The set level is for a bright room; a darker room shows
 * a share of it, never under UX_DIM_MIN_PCT. */
#define UX_AMB_FULL 100
#define UX_AMB_DARK 15
/* The share only moves for a change of this size... */
#define UX_AMB_DEADBAND 5
/* ...that has lasted this long, so a passing shadow does nothing... */
#define UX_AMB_HOLD_MS 2000
/* ...and then glides there with these time constants. */
#define UX_AMB_UP_TAU_MS 1000
#define UX_AMB_DOWN_TAU_MS 2500
#define UX_AMB_NO_LIGHT (-1)

typedef struct {
    int level_pct;
    bool auto_dim;
    int quiet_start_h;
    int quiet_end_h;
    int64_t wake_until_ms;
    int out_x100;
    bool started;
    int amb_goal;      /* share of the set level being glided to, 0..100 */
    int amb_x1000;     /* the share now, thousandths of a percent */
    int amb_moved_ms;  /* how long the room has asked for another goal */
    bool amb_started;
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
/* Share of the set level for this room light, in tenths of a lux. */
int ux_dimmer_room_share(int32_t room_lux_x10);
/* Feed the room light once per tick. UX_AMB_NO_LIGHT (no sensor, or auto
 * brightness off) glides back to the full set level. */
void ux_dimmer_room(ux_dimmer_t *d, int32_t room_lux_x10, int dt_ms);
int ux_dimmer_step(ux_dimmer_t *d, int target_pct, int dt_ms);
