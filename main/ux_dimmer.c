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
    d->amb_goal = UX_AMB_FULL;
    d->amb_x1000 = UX_AMB_FULL * 1000;
    d->amb_moved_ms = 0;
    d->amb_started = false;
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
    int pct = (int)(((int64_t)d->level_pct * d->amb_x1000 + 50000) / 100000);
    if (pct < UX_DIM_MIN_PCT) {
        pct = UX_DIM_MIN_PCT;
    }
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

/* Eyes judge light by ratio, so the points are about evenly spaced on a
 * log scale: 1 lx is a dark room, 300 lx a well-lit one. */
int ux_dimmer_room_share(int32_t room_lux_x10)
{
    static const struct {
        int32_t lux_x10;
        int share;
    } CURVE[] = {
        {10, UX_AMB_DARK}, {30, 31}, {100, 49}, {300, 66}, {1000, 84}, {3000, UX_AMB_FULL},
    };
    const int last = (int)(sizeof(CURVE) / sizeof(CURVE[0])) - 1;
    if (room_lux_x10 <= CURVE[0].lux_x10) {
        return CURVE[0].share;
    }
    for (int i = 1; i <= last; i++) {
        if (room_lux_x10 <= CURVE[i].lux_x10) {
            int32_t span = CURVE[i].lux_x10 - CURVE[i - 1].lux_x10;
            int32_t into = room_lux_x10 - CURVE[i - 1].lux_x10;
            return CURVE[i - 1].share + (int)((into * (CURVE[i].share - CURVE[i - 1].share) + span / 2) / span);
        }
    }
    return CURVE[last].share;
}

void ux_dimmer_room(ux_dimmer_t *d, int32_t room_lux_x10, int dt_ms)
{
    bool lit = room_lux_x10 >= 0;
    int want = lit ? ux_dimmer_room_share(room_lux_x10) : UX_AMB_FULL;
    if (dt_ms < 0) {
        dt_ms = 0;
    }
    if (dt_ms > 1000) {
        dt_ms = 1000;
    }
    int off = want > d->amb_goal ? want - d->amb_goal : d->amb_goal - want;
    /* Both ends are always reachable, however small the last step. */
    bool end = want != d->amb_goal && (want == UX_AMB_FULL || want == UX_AMB_DARK);
    if (off < UX_AMB_DEADBAND && !end) {
        d->amb_moved_ms = 0;
    } else {
        d->amb_moved_ms += dt_ms;
        if (d->amb_moved_ms >= UX_AMB_HOLD_MS || (lit && !d->amb_started)) {
            d->amb_goal = want;
            d->amb_moved_ms = 0;
        }
    }
    if (lit) {
        d->amb_started = true;
    }
    int goal = d->amb_goal * 1000;
    int diff = goal - d->amb_x1000;
    int tau = diff > 0 ? UX_AMB_UP_TAU_MS : UX_AMB_DOWN_TAU_MS;
    int step = (int)((int64_t)diff * dt_ms / (tau + dt_ms));
    if (diff > -200 && diff < 200) {
        d->amb_x1000 = goal;
    } else {
        d->amb_x1000 += step;
    }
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
