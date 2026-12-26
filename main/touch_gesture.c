#include "touch_gesture.h"

#include <stdlib.h>

static int clamp_volume(int v)
{
    if (v < 0) {
        return 0;
    }
    if (v > 100) {
        return 100;
    }
    return v;
}

void tg_init(touch_gesture_t *g, int volume)
{
    g->mode = TG_MODE_NONE;
    g->down_ms = 0;
    g->multi_ms = 0;
    g->x0 = g->y0 = g->x = g->y = 0;
    g->max_points = 0;
    g->right_edge = false;
    g->moved = false;
    g->volume = clamp_volume(volume);
    g->vol_y0 = 0;
    g->vol_v0 = g->volume;
    g->tick_step = g->volume / TG_VOLUME_STEP;
    g->tick_ms = -1000000;
    g->release_ms = 0;
    g->wait_tap = false;
    g->second_armed = false;
    g->single_done = false;
    g->tap_ms = 0;
    g->tap_x = g->tap_y = 0;
}

void tg_set_volume(touch_gesture_t *g, int volume)
{
    if (g->mode == TG_MODE_VOLUME) {
        return;
    }
    g->volume = clamp_volume(volume);
    g->tick_step = g->volume / TG_VOLUME_STEP;
}

bool tg_in_right_edge(int x, int y)
{
    (void)y;
    return x >= TG_RIGHT_EDGE_X && x < TG_SCREEN_PX;
}

void tg_cancel_wait(touch_gesture_t *g)
{
    g->wait_tap = false;
    g->second_armed = false;
    g->single_done = false;
}

void tg_consume_single(touch_gesture_t *g)
{
    g->single_done = true;
}

static int travel(const touch_gesture_t *g)
{
    int dx = abs(g->x - g->x0);
    int dy = abs(g->y - g->y0);
    return dx > dy ? dx : dy;
}

static int permille(int64_t elapsed, int64_t from, int64_t to)
{
    if (elapsed <= from) {
        return 0;
    }
    if (elapsed >= to) {
        return 1000;
    }
    return (int)((elapsed - from) * 1000 / (to - from));
}

static void on_press(touch_gesture_t *g, tg_out_t *out, int x, int y, int points, int64_t now)
{
    g->down_ms = now;
    g->x0 = g->x = x;
    g->y0 = g->y = y;
    g->max_points = points;
    g->moved = false;
    g->right_edge = points <= 1 && tg_in_right_edge(x, y);
    g->release_ms = 0;
    out->flags |= TG_F_PRESS;
    if (points >= 2) {
        g->mode = TG_MODE_MULTI;
        g->multi_ms = now;
        g->wait_tap = false;
        g->second_armed = false;
        g->single_done = false;
        out->flags |= TG_F_MULTI | TG_F_CONSUMED;
        return;
    }
    if (g->wait_tap && now - g->tap_ms <= TG_DOUBLE_TAP_MS) {
        g->second_armed = true;
    } else {
        g->wait_tap = false;
        g->second_armed = false;
        g->single_done = false;
    }
    g->mode = TG_MODE_PRESS;
}

static void on_hold(touch_gesture_t *g, tg_out_t *out, int x, int y, int points, int64_t now)
{
    g->x = x;
    g->y = y;
    if (points > g->max_points) {
        g->max_points = points;
    }
    if (g->mode == TG_MODE_PRESS && points >= 2) {
        /* A second finger turns any undecided touch into the settings hold. */
        g->mode = TG_MODE_MULTI;
        g->multi_ms = now;
        g->wait_tap = false;
        g->second_armed = false;
        g->single_done = false;
        g->x0 = x;
        g->y0 = y;
        out->flags |= TG_F_MULTI;
    }
    switch (g->mode) {
    case TG_MODE_PRESS: {
        int64_t held = now - g->down_ms;
        if (travel(g) > TG_SLOP_PX) {
            g->moved = true;
        }
        if (g->moved) {
            if (held >= TG_LONG_CUE_MS && !g->right_edge) {
                out->flags |= TG_F_HOLD_CANCEL;
            }
            return;
        }
        if (g->right_edge) {
            if (held >= TG_VOLUME_HOLD_MS) {
                g->mode = TG_MODE_VOLUME;
                g->vol_y0 = y;
                g->vol_v0 = g->volume;
                g->tick_step = g->volume / TG_VOLUME_STEP;
                g->wait_tap = false;
                g->second_armed = false;
                g->single_done = false;
                out->flags |= TG_F_VOLUME_ENTER | TG_F_CONSUMED;
                out->volume = g->volume;
            }
            return;
        }
        if (held >= TG_LONG_HOLD_MS) {
            g->mode = TG_MODE_SPENT;
            g->wait_tap = false;
            g->second_armed = false;
            g->single_done = false;
            out->flags |= TG_F_SETTINGS | TG_F_HOLD_CANCEL | TG_F_CONSUMED;
        } else if (held >= TG_LONG_CUE_MS) {
            out->flags |= TG_F_HOLD_CUE;
            out->hold_permille = permille(held, TG_LONG_CUE_MS, TG_LONG_HOLD_MS);
        }
        return;
    }
    case TG_MODE_VOLUME: {
        int v = clamp_volume(g->vol_v0 + (g->vol_y0 - y) * 100 / TG_VOLUME_TRAVEL_PX);
        out->flags |= TG_F_CONSUMED;
        if (v != g->volume) {
            g->volume = v;
            out->flags |= TG_F_VOLUME_SET;
            out->volume = v;
            int step = v / TG_VOLUME_STEP;
            if (step != g->tick_step && now - g->tick_ms >= TG_TICK_GAP_MS) {
                g->tick_step = step;
                g->tick_ms = now;
                out->flags |= TG_F_VOLUME_TICK;
            }
        }
        return;
    }
    case TG_MODE_MULTI: {
        int64_t held = now - g->multi_ms;
        out->flags |= TG_F_CONSUMED;
        if (points < 2 || travel(g) > TG_MULTI_SLOP_PX) {
            /* A finger lifted or the fingers moved: not a hold. */
            g->mode = TG_MODE_SPENT;
            out->flags |= TG_F_HOLD_CANCEL;
            return;
        }
        if (held >= TG_SETTINGS_HOLD_MS) {
            g->mode = TG_MODE_SPENT;
            out->flags |= TG_F_SETTINGS | TG_F_HOLD_CANCEL;
            return;
        }
        if (held >= TG_SETTINGS_CUE_MS) {
            out->flags |= TG_F_HOLD_CUE;
            out->hold_permille = permille(held, TG_SETTINGS_CUE_MS, TG_SETTINGS_HOLD_MS);
        }
        return;
    }
    case TG_MODE_SPENT:
        out->flags |= TG_F_CONSUMED;
        return;
    default:
        return;
    }
}

static void on_release(touch_gesture_t *g, tg_out_t *out, int64_t now)
{
    tg_mode_t mode = g->mode;
    g->mode = TG_MODE_NONE;
    out->x = g->x;
    out->y = g->y;
    if (mode == TG_MODE_VOLUME) {
        g->release_ms = now;
        g->second_armed = false;
        out->flags |= TG_F_VOLUME_EXIT | TG_F_CONSUMED;
        out->volume = g->volume;
        return;
    }
    if (mode == TG_MODE_MULTI) {
        g->second_armed = false;
        out->flags |= TG_F_HOLD_CANCEL | TG_F_CONSUMED;
        return;
    }
    if (mode == TG_MODE_SPENT) {
        g->second_armed = false;
        out->flags |= TG_F_CONSUMED;
        return;
    }
    /* TG_MODE_PRESS */
    if (now - g->down_ms >= TG_LONG_CUE_MS && !g->right_edge) {
        out->flags |= TG_F_HOLD_CANCEL;
    }
    int dx = g->x - g->x0;
    int dy = g->y - g->y0;
    if (abs(dx) >= TG_SWIPE_PX || abs(dy) >= TG_SWIPE_PX) {
        g->wait_tap = false;
        g->second_armed = false;
        g->single_done = false;
        out->flags |= TG_F_SWIPE;
        out->dx = dx;
        out->dy = dy;
        return;
    }
    out->flags |= TG_F_TAP;
    if (g->second_armed) {
        g->wait_tap = false;
        g->second_armed = false;
        g->single_done = false;
        out->flags |= TG_F_DOUBLE;
        return;
    }
    g->wait_tap = true;
    g->single_done = false;
    g->tap_ms = now;
    g->tap_x = g->x;
    g->tap_y = g->y;
}

tg_out_t tg_step(touch_gesture_t *g, bool down, int x, int y, int points, int64_t now_ms)
{
    tg_out_t out = {0};
    if (down && points < 1) {
        points = 1;
    }
    if (!down) {
        if (g->mode != TG_MODE_NONE) {
            on_release(g, &out, now_ms);
        } else if (g->wait_tap && !g->second_armed && now_ms - g->tap_ms > TG_DOUBLE_TAP_MS) {
            bool emit = !g->single_done;
            g->wait_tap = false;
            g->single_done = false;
            if (emit) {
                out.flags |= TG_F_SINGLE;
                out.x = g->tap_x;
                out.y = g->tap_y;
            }
        }
        return out;
    }
    out.x = x;
    out.y = y;
    if (g->mode == TG_MODE_NONE) {
        if (g->wait_tap && !g->second_armed && now_ms - g->tap_ms > TG_DOUBLE_TAP_MS) {
            bool emit = !g->single_done;
            g->wait_tap = false;
            g->single_done = false;
            if (emit) {
                out.flags |= TG_F_SINGLE;
            }
        }
        on_press(g, &out, x, y, points, now_ms);
        return out;
    }
    on_hold(g, &out, x, y, points, now_ms);
    return out;
}

int tg_volume_alpha(const touch_gesture_t *g, int64_t now_ms)
{
    if (g->mode == TG_MODE_VOLUME) {
        return 255;
    }
    if (g->release_ms == 0) {
        return 0;
    }
    int64_t since = now_ms - g->release_ms;
    if (since < TG_VOLUME_SHOW_MS) {
        return 255;
    }
    since -= TG_VOLUME_SHOW_MS;
    if (since >= TG_VOLUME_FADE_MS) {
        return 0;
    }
    return (int)(255 - since * 255 / TG_VOLUME_FADE_MS);
}

tg_tap_t tg_resolve_tap(const tg_tap_ctx_t *ctx)
{
    if (ctx->timer_ringing) {
        return TG_TAP_STOP_TIMER;
    }
    if (ctx->phase == 3) {
        return TG_TAP_CANCEL_REPLY;
    }
    if (ctx->phase == 2) {
        return ctx->awaiting_answer ? TG_TAP_CANCEL_WAIT : TG_TAP_CANCEL_REPLY;
    }
    if (ctx->phase == 1) {
        return TG_TAP_STOP_LISTEN;
    }
    if (ctx->awaiting_answer) {
        return TG_TAP_CANCEL_WAIT;
    }
    if (ctx->muted) {
        return TG_TAP_MUTED;
    }
    return TG_TAP_TALK;
}

bool tg_tap_is_instant(tg_tap_t tap)
{
    return tap == TG_TAP_STOP_TIMER || tap == TG_TAP_CANCEL_WAIT || tap == TG_TAP_CANCEL_REPLY ||
           tap == TG_TAP_STOP_LISTEN;
}

bool tg_double_tap_stops_turn(const tg_tap_ctx_t *ctx)
{
    if (ctx->timer_ringing) {
        return false;
    }
    return ctx->phase == 1 || ctx->phase == 2 || ctx->phase == 3 || ctx->awaiting_answer;
}
