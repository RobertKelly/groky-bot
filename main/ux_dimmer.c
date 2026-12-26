#include "ux_dimmer.h"

static int clamp_hour(int h)
{
    if (h < 0) {
        return 0;
    }
    if (h > 23) {
        return 23;
    }
    return h;
}

int ux_dimmer_clamp_level(int pct)
{
    if (pct < UX_DIM_MIN_PCT) {
        return UX_DIM_MIN_PCT;
    }
    if (pct > UX_DIM_MAX_PCT) {
        return UX_DIM_MAX_PCT;
    }
    return pct;
}

void ux_dimmer_init(ux_dimmer_t *d, int level_pct, bool auto_dim, int quiet_start_h, int quiet_end_h)
{
    d->level_pct = ux_dimmer_clamp_level(level_pct);
    d->auto_dim = auto_dim;
    d->quiet_start_h = clamp_hour(quiet_start_h);
    d->quiet_end_h = clamp_hour(quiet_end_h);
    d->wake_until_ms = 0;
    d->out_x100 = d->level_pct * 100;
    d->started = false;
}

void ux_dimmer_set_level(ux_dimmer_t *d, int pct)
{
    d->level_pct = ux_dimmer_clamp_level(pct);
}

bool ux_dimmer_quiet(const ux_dimmer_t *d, int minute_of_day, bool time_valid)
{
    if (!time_valid || minute_of_day < 0) {
        return false;
    }
    int start = d->quiet_start_h * 60;
    int end = d->quiet_end_h * 60;
    int m = minute_of_day % 1440;
    if (start == end) {
        return false;
    }
    if (start < end) {
        return m >= start && m < end;
    }
    return m >= start || m < end;
}

void ux_dimmer_touch(ux_dimmer_t *d, int64_t now_ms)
{
    d->wake_until_ms = now_ms + UX_DIM_WAKE_MS;
}

bool ux_dimmer_night(const ux_dimmer_t *d, int64_t now_ms, int minute_of_day, bool time_valid,
                     bool show_night)
{
    if (!d->auto_dim) {
        return false;
    }
    if (now_ms < d->wake_until_ms) {
        return false;
    }
    return show_night || ux_dimmer_quiet(d, minute_of_day, time_valid);
}

int ux_dimmer_target(const ux_dimmer_t *d, int64_t now_ms, int minute_of_day, bool time_valid,
                     bool show_night, bool dnd)
{
    int pct = d->level_pct;
    if (ux_dimmer_night(d, now_ms, minute_of_day, time_valid, show_night) && pct > UX_DIM_NIGHT_PCT) {
        pct = UX_DIM_NIGHT_PCT;
    }
    if (dnd) {
        pct = pct * UX_DIM_DND_NUM / 100 - UX_DIM_DND_DROP;
    }
    if (pct < UX_DIM_FLOOR_PCT) {
        pct = UX_DIM_FLOOR_PCT;
    }
    return pct;
}

int ux_dimmer_step(ux_dimmer_t *d, int target_pct, int dt_ms)
{
    int target = target_pct * 100;
    if (!d->started) {
        d->started = true;
        d->out_x100 = target;
        return target_pct;
    }
    if (dt_ms < 0) {
        dt_ms = 0;
    }
    int diff = target - d->out_x100;
    if (diff > 0) {
        int up = UX_DIM_UP_PCT_PER_S * dt_ms / 10;
        if (up < 1) {
            up = 1;
        }
        d->out_x100 = diff <= up ? target : d->out_x100 + up;
    } else if (diff < 0) {
        int down = UX_DIM_DOWN_PCT_PER_S * dt_ms / 10;
        if (down < 1) {
            down = 1;
        }
        d->out_x100 = -diff <= down ? target : d->out_x100 - down;
    }
    return (d->out_x100 + 50) / 100;
}
