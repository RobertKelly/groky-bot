/* Touch gestures. gcc -Wall -Werror -I main tests/test_touch_gesture.c main/touch_gesture.c */
#include "touch_gesture.h"
#include "groky_panel.h"

#include <stdio.h>

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

/* Drive a touch: hold at (x, y) with points fingers from t0 for ms, polled
 * every 10 ms. Returns the OR of every flag seen; last gets the last out. */
static unsigned hold(touch_gesture_t *g, int x, int y, int points, int64_t t0, int ms, tg_out_t *last)
{
    unsigned flags = 0;
    tg_out_t out = {0};
    for (int t = 0; t <= ms; t += 10) {
        out = tg_step(g, true, x, y, points, t0 + t);
        flags |= out.flags;
    }
    if (last != NULL) {
        *last = out;
    }
    return flags;
}

static unsigned lift(touch_gesture_t *g, int64_t t, tg_out_t *last)
{
    tg_out_t out = tg_step(g, false, 0, 0, 0, t);
    if (last != NULL) {
        *last = out;
    }
    return out.flags;
}

static unsigned idle_until(touch_gesture_t *g, int64_t from, int64_t to)
{
    unsigned flags = 0;
    for (int64_t t = from; t <= to; t += 10) {
        flags |= tg_step(g, false, 0, 0, 0, t).flags;
    }
    return flags;
}

static void test_zones(void)
{
    expect("right rim zone starts at the scaled edge",
           tg_in_right_edge(TG_RIGHT_EDGE_X, GROKY_PANEL_CENTER) &&
               !tg_in_right_edge(TG_RIGHT_EDGE_X - 1, GROKY_PANEL_CENTER));
    expect("right rim zone is the rightmost scaled band", TG_SCREEN_PX - TG_RIGHT_EDGE_X == GROKY_PX(110));
    expect("off-panel x is not the rim", !tg_in_right_edge(TG_SCREEN_PX, GROKY_PANEL_CENTER));
    expect("hold timings match the spec",
           TG_VOLUME_HOLD_MS == 1000 && TG_SETTINGS_HOLD_MS >= 800 && TG_SETTINGS_HOLD_MS <= 1000 &&
               TG_DOUBLE_TAP_MS == 350 && TG_VOLUME_SHOW_MS == 1000);
}

static void test_volume(void)
{
    touch_gesture_t g;
    tg_out_t out;
    tg_init(&g, 50);
    unsigned f = hold(&g, 680, 360, 1, 0, 990, &out);
    expect("right-edge hold under 1 s is not volume", !(f & TG_F_VOLUME_ENTER) && g.mode == TG_MODE_PRESS);
    expect("right-edge hold shows no settings cue", !(f & (TG_F_HOLD_CUE | TG_F_SETTINGS)));
    f = hold(&g, 680, 360, 1, 1000, 0, &out);
    expect("right-edge hold of 1.0 s enters volume", (f & TG_F_VOLUME_ENTER) && g.mode == TG_MODE_VOLUME);
    expect("volume enter reports the current level", out.volume == 50);
    expect("volume owns the touch", (out.flags & TG_F_CONSUMED) != 0);
    f = hold(&g, 680, 360, 1, 1010, 3000, &out);
    expect("holding still at the rim never opens settings", !(f & TG_F_SETTINGS));
    expect("holding still does not change volume", !(f & TG_F_VOLUME_SET) && g.volume == 50);
    /* Drag up 200 px = +50. */
    unsigned all = 0;
    int ticks = 0;
    for (int i = 1; i <= 40; i++) {
        out = tg_step(&g, true, 680, 360 - i * 5, 1, 4100 + i * 30);
        all |= out.flags;
        if (out.flags & TG_F_VOLUME_TICK) {
            ticks++;
        }
    }
    expect("dragging up raises the volume to 100", g.volume == 100 && (all & TG_F_VOLUME_SET));
    expect("ticks play on step changes", ticks >= 5);
    expect("ticks are rate limited", ticks <= (40 * 30) / TG_TICK_GAP_MS + 1);
    out = tg_step(&g, true, 680, 0, 1, 5400);
    expect("volume clamps at 100", g.volume == 100);
    /* Fast drag down: many steps in 50 ms produce at most one tick. */
    ticks = 0;
    for (int i = 1; i <= 5; i++) {
        out = tg_step(&g, true, 680, 160 + i * 120, 1, 5500 + i * 10);
        if (out.flags & TG_F_VOLUME_TICK) {
            ticks++;
        }
    }
    expect("a fast drag does not spam ticks", ticks <= 1);
    expect("volume clamps at 0", g.volume == 0 || g.volume < 5);
    out = tg_step(&g, true, 680, 760, 1, 5600);
    expect("volume floor is 0", g.volume == 0);
    expect("a second finger during volume keeps volume", (tg_step(&g, true, 680, 760, 2, 5610).flags & TG_F_SETTINGS) == 0 &&
                                                              g.mode == TG_MODE_VOLUME);
    f = lift(&g, 6000, &out);
    expect("release exits volume and reports the level to save", (f & TG_F_VOLUME_EXIT) && out.volume == 0);
    expect("release from volume is not a tap", !(f & (TG_F_TAP | TG_F_SWIPE)));
    expect("arc fully shown right after release", tg_volume_alpha(&g, 6000) == 255);
    expect("arc still shown 0.9 s after release", tg_volume_alpha(&g, 6900) == 255);
    int mid = tg_volume_alpha(&g, 6000 + TG_VOLUME_SHOW_MS + TG_VOLUME_FADE_MS / 2);
    expect("arc fades after 1 s", mid > 0 && mid < 255);
    expect("arc gone after the fade", tg_volume_alpha(&g, 6000 + TG_VOLUME_SHOW_MS + TG_VOLUME_FADE_MS) == 0);
    f = idle_until(&g, 6010, 7000);
    expect("no single tap after a volume drag", !(f & TG_F_SINGLE));

    tg_init(&g, 40);
    expect("arc hidden before any volume gesture", tg_volume_alpha(&g, 100) == 0);
    tg_set_volume(&g, 70);
    hold(&g, 700, 400, 1, 0, 1000, NULL);
    expect("volume starts from the synced level", g.volume == 70);
    out = tg_step(&g, true, 700, 400 + TG_VOLUME_TRAVEL_PX / 10, 1, 1100);
    expect("dragging down 40 px lowers by 10", g.volume == 60);
    tg_set_volume(&g, 10);
    expect("an outside volume change does not fight an active drag", g.volume == 60);
    lift(&g, 1200, NULL);

    tg_init(&g, 50);
    f = hold(&g, 680, 360, 1, 0, 400, NULL);
    f |= hold(&g, 680, 420, 1, 410, 800, NULL);
    expect("a rim touch that moves is not a volume hold", !(f & TG_F_VOLUME_ENTER));
    lift(&g, 1300, NULL);

    tg_init(&g, 50);
    f = hold(&g, 300, 360, 1, 0, 1500, NULL);
    expect("a 1.5 s hold away from the rim is not volume", !(f & TG_F_VOLUME_ENTER));
    lift(&g, 1600, NULL);
}

static void test_two_finger(void)
{
    touch_gesture_t g;
    tg_out_t out;
    tg_init(&g, 50);
    unsigned f = hold(&g, 300, 300, 2, 0, 100, &out);
    expect("two fingers are consumed at once", (f & TG_F_CONSUMED) && g.mode == TG_MODE_MULTI);
    expect("no cue for a brushing second finger", !(f & TG_F_HOLD_CUE));
    f = hold(&g, 300, 300, 2, 110, 500, &out);
    expect("two-finger hold shows a rim fill", (f & TG_F_HOLD_CUE) && out.hold_permille > 0 && out.hold_permille < 1000);
    f = hold(&g, 300, 300, 2, 620, 300, &out);
    expect("two-finger hold opens settings at 0.9 s", (f & TG_F_SETTINGS) != 0);
    expect("settings opens once", g.mode == TG_MODE_SPENT);
    f = hold(&g, 300, 300, 2, 930, 2000, NULL);
    expect("holding on does not open settings again", !(f & TG_F_SETTINGS));
    f = lift(&g, 3000, NULL);
    expect("two-finger release is not a tap or swipe", !(f & (TG_F_TAP | TG_F_SWIPE | TG_F_DOUBLE)));
    f = idle_until(&g, 3010, 4000);
    expect("two-finger hold leaves no pending tap", !(f & TG_F_SINGLE));

    /* Two fingers at the right rim are settings, never volume. */
    tg_init(&g, 50);
    f = hold(&g, 680, 360, 2, 0, 1200, NULL);
    expect("two fingers at the rim open settings", (f & TG_F_SETTINGS) && !(f & TG_F_VOLUME_ENTER));
    lift(&g, 1300, NULL);

    /* Second finger lands after the first. */
    tg_init(&g, 50);
    f = hold(&g, 400, 400, 1, 0, 200, NULL);
    f |= hold(&g, 400, 400, 2, 210, 1000, NULL);
    expect("a second finger after the first still opens settings", (f & TG_F_SETTINGS) != 0);
    lift(&g, 1300, NULL);

    /* One finger lifts before the hold is done. */
    tg_init(&g, 50);
    f = hold(&g, 400, 400, 2, 0, 400, NULL);
    f |= hold(&g, 400, 400, 1, 410, 1500, NULL);
    expect("lifting a finger cancels the settings hold", !(f & TG_F_SETTINGS) && (f & TG_F_HOLD_CANCEL));
    f = lift(&g, 2000, NULL);
    expect("the rest of that touch is not a tap", !(f & TG_F_TAP));

    /* Pinch / two-finger stroke. */
    tg_init(&g, 50);
    f = hold(&g, 400, 400, 2, 0, 300, NULL);
    f |= hold(&g, 400, 520, 2, 310, 900, NULL);
    expect("two fingers that move do not open settings", !(f & TG_F_SETTINGS));
    f = lift(&g, 1300, NULL);
    expect("a two-finger stroke is not a swipe", !(f & TG_F_SWIPE));

    /* Two fingers during a pending double tap. */
    tg_init(&g, 50);
    hold(&g, 300, 300, 1, 0, 50, NULL);
    lift(&g, 60, NULL);
    hold(&g, 300, 300, 2, 100, 100, NULL);
    f = lift(&g, 210, NULL);
    f |= idle_until(&g, 220, 900);
    expect("a two-finger touch clears the pending tap", !(f & (TG_F_DOUBLE | TG_F_SINGLE)));
}

static void test_long_hold(void)
{
    touch_gesture_t g;
    tg_out_t out;
    tg_init(&g, 50);
    unsigned f = hold(&g, 300, 360, 1, 0, 500, &out);
    expect("no cue before 0.6 s", !(f & TG_F_HOLD_CUE));
    f = hold(&g, 300, 360, 1, 510, 900, &out);
    expect("one-finger hold fills the rim from 0.6 s", (f & TG_F_HOLD_CUE) != 0);
    f = hold(&g, 300, 360, 1, 1420, 600, &out);
    expect("one-finger hold of 2 s opens settings (fallback)", (f & TG_F_SETTINGS) != 0);
    f = lift(&g, 2100, NULL);
    expect("release after the long hold is not a tap", !(f & TG_F_TAP));

    tg_init(&g, 50);
    f = hold(&g, 300, 360, 1, 0, 800, NULL);
    f |= hold(&g, 300, 420, 1, 810, 1500, NULL);
    expect("a slow drag never opens settings", !(f & TG_F_SETTINGS));
    expect("and hides the fill", (f & TG_F_HOLD_CANCEL) != 0);
    lift(&g, 2400, NULL);
}

static void test_tap_swipe(void)
{
    touch_gesture_t g;
    tg_out_t out;
    tg_init(&g, 50);
    unsigned f = hold(&g, 360, 360, 1, 0, 60, NULL);
    expect("press is reported", (f & TG_F_PRESS) != 0);
    f = lift(&g, 80, &out);
    expect("short touch is a tap", (f & TG_F_TAP) && !(f & TG_F_SINGLE));
    f = idle_until(&g, 90, 420);
    expect("single tap waits out the double-tap window", !(f & TG_F_SINGLE));
    f = idle_until(&g, 430, 500);
    expect("single tap fires after 350 ms", (f & TG_F_SINGLE) != 0);

    tg_init(&g, 50);
    hold(&g, 360, 360, 1, 0, 50, NULL);
    lift(&g, 60, NULL);
    hold(&g, 360, 360, 1, 200, 50, NULL);
    f = lift(&g, 260, NULL);
    expect("second tap inside 350 ms is a double tap", (f & TG_F_DOUBLE) != 0);
    f = idle_until(&g, 270, 1000);
    expect("a double tap leaves no single tap", !(f & TG_F_SINGLE));

    tg_init(&g, 50);
    hold(&g, 360, 360, 1, 0, 50, NULL);
    lift(&g, 60, NULL);
    f = idle_until(&g, 70, 500);
    hold(&g, 360, 360, 1, 500, 50, NULL);
    f = lift(&g, 560, NULL);
    expect("taps 500 ms apart are not a double tap", !(f & TG_F_DOUBLE));

    tg_init(&g, 50);
    hold(&g, 200, 360, 1, 0, 30, NULL);
    hold(&g, 320, 365, 1, 40, 60, NULL);
    f = lift(&g, 110, &out);
    expect("a 120 px stroke is a swipe", (f & TG_F_SWIPE) && out.dx == 120 && !(f & TG_F_TAP));
    f = idle_until(&g, 120, 800);
    expect("a swipe leaves no pending tap", !(f & TG_F_SINGLE));

    tg_init(&g, 50);
    hold(&g, 360, 300, 1, 0, 30, NULL);
    hold(&g, 362, 380, 1, 40, 60, NULL);
    f = lift(&g, 110, &out);
    expect("an 80 px vertical stroke is a swipe", (f & TG_F_SWIPE) && out.dy == 80);

    tg_init(&g, 50);
    hold(&g, 360, 300, 1, 0, 30, NULL);
    hold(&g, 380, 330, 1, 40, 60, NULL);
    f = lift(&g, 110, &out);
    expect("a 30 px wobble is still a tap", (f & TG_F_TAP) && !(f & TG_F_SWIPE));

    /* A quick swipe from the right rim is a swipe, not volume. */
    tg_init(&g, 50);
    hold(&g, 690, 360, 1, 0, 30, NULL);
    hold(&g, 560, 360, 1, 40, 60, NULL);
    f = lift(&g, 110, &out);
    expect("a quick stroke from the rim is a swipe", (f & TG_F_SWIPE) && !(f & TG_F_VOLUME_ENTER));
    /* A quick tap at the rim is a tap. */
    tg_init(&g, 50);
    hold(&g, 690, 360, 1, 0, 60, NULL);
    f = lift(&g, 80, NULL);
    expect("a quick tap at the rim is a tap", (f & TG_F_TAP) != 0);
    tg_cancel_wait(&g);
    f = idle_until(&g, 90, 600);
    expect("a cancelled tap never becomes a single tap", !(f & TG_F_SINGLE));

    tg_init(&g, 50);
    hold(&g, 360, 360, 1, 0, 50, NULL);
    lift(&g, 80, NULL);
    hold(&g, 360, 360, 1, 300, 120, NULL);
    f = lift(&g, 470, NULL);
    expect("second press inside 350 ms is a double tap even if release is later", (f & TG_F_DOUBLE) != 0);
    f = idle_until(&g, 440, 900);
    expect("that double tap leaves no single tap", !(f & TG_F_SINGLE));

    tg_init(&g, 50);
    hold(&g, 360, 360, 1, 0, 50, NULL);
    lift(&g, 80, NULL);
    hold(&g, 360, 360, 1, 450, 40, NULL);
    f = lift(&g, 500, NULL);
    expect("second press after 350 ms is not a double tap", !(f & TG_F_DOUBLE));

    tg_init(&g, 50);
    hold(&g, 360, 360, 1, 0, 50, NULL);
    lift(&g, 80, NULL);
    tg_consume_single(&g);
    f = idle_until(&g, 90, 500);
    expect("a consumed tap never becomes a single tap", !(f & TG_F_SINGLE));

    tg_init(&g, 50);
    hold(&g, 360, 360, 1, 0, 50, NULL);
    lift(&g, 80, NULL);
    tg_consume_single(&g);
    hold(&g, 360, 360, 1, 200, 50, NULL);
    f = lift(&g, 260, NULL);
    expect("a consumed tap still accepts a double tap", (f & TG_F_DOUBLE) != 0);
    f = idle_until(&g, 270, 800);
    expect("consumed then double leaves no single tap", !(f & TG_F_SINGLE));

    tg_init(&g, 50);
    hold(&g, 360, 360, 1, 0, 50, NULL);
    lift(&g, 80, NULL);
    f = hold(&g, 360, 360, 1, 200, 280, NULL);
    expect("holding the second tap past 350 ms does not fire single", !(f & TG_F_SINGLE));
    f = lift(&g, 490, NULL);
    expect("release of that held second tap is still a double tap", (f & TG_F_DOUBLE) != 0);
}

static void test_resolve(void)
{
    tg_tap_ctx_t c = {0};
    c.phase = 0;
    expect("idle tap talks", tg_resolve_tap(&c) == TG_TAP_TALK);
    c.phase = 1;
    expect("listening tap ends the turn", tg_resolve_tap(&c) == TG_TAP_STOP_LISTEN);
    c.phase = 3;
    expect("speaking tap cancels the reply", tg_resolve_tap(&c) == TG_TAP_CANCEL_REPLY);
    c.phase = 2;
    expect("thinking tap cancels the reply", tg_resolve_tap(&c) == TG_TAP_CANCEL_REPLY);
    c.awaiting_answer = true;
    expect("thinking on a Grok Bot ask cancels the wait", tg_resolve_tap(&c) == TG_TAP_CANCEL_WAIT);
    c.phase = 0;
    expect("idle with a pending Grok Bot answer cancels the wait", tg_resolve_tap(&c) == TG_TAP_CANCEL_WAIT);
    c.phase = 1;
    expect("listening with a pending Grok Bot answer ends the turn", tg_resolve_tap(&c) == TG_TAP_STOP_LISTEN);
    c.awaiting_answer = false;
    c.timer_ringing = true;
    for (int phase = 0; phase <= 3; phase++) {
        c.phase = phase;
        expect("a ringing timer is silenced in every phase", tg_resolve_tap(&c) == TG_TAP_STOP_TIMER);
    }
    c.muted = true;
    c.phase = 0;
    expect("a ringing timer is silenced even in DND", tg_resolve_tap(&c) == TG_TAP_STOP_TIMER);
    c.timer_ringing = false;
    expect("DND tap does not talk", tg_resolve_tap(&c) == TG_TAP_MUTED);
    c.phase = 3;
    expect("DND still lets a tap stop a reply", tg_resolve_tap(&c) == TG_TAP_CANCEL_REPLY);
    c.phase = 1;
    expect("DND still lets a tap end listening", tg_resolve_tap(&c) == TG_TAP_STOP_LISTEN);
    c.phase = 2;
    expect("DND still lets a tap stop thinking", tg_resolve_tap(&c) == TG_TAP_CANCEL_REPLY);
    int never_talks = 1;
    for (int phase = 0; phase <= 3; phase++) {
        for (int w = 0; w <= 1; w++) {
            for (int m = 0; m <= 1; m++) {
                tg_tap_ctx_t r = {true, w != 0, phase, m != 0};
                if (tg_resolve_tap(&r) == TG_TAP_TALK) {
                    never_talks = 0;
                }
            }
        }
    }
    expect("no ringing-timer context ever starts listening", never_talks);
    expect("stops act on release", tg_tap_is_instant(TG_TAP_STOP_TIMER) && tg_tap_is_instant(TG_TAP_CANCEL_WAIT) &&
                                       tg_tap_is_instant(TG_TAP_CANCEL_REPLY) && tg_tap_is_instant(TG_TAP_STOP_LISTEN));
    expect("talk waits for the double tap window", !tg_tap_is_instant(TG_TAP_TALK) && !tg_tap_is_instant(TG_TAP_MUTED));

    tg_tap_ctx_t d = {0};
    expect("idle double tap does not stop a turn", !tg_double_tap_stops_turn(&d));
    d.phase = 1;
    expect("listening double tap stops the turn", tg_double_tap_stops_turn(&d));
    d.phase = 2;
    expect("thinking double tap stops the turn", tg_double_tap_stops_turn(&d));
    d.phase = 3;
    expect("speaking double tap stops the turn", tg_double_tap_stops_turn(&d));
    d.phase = 0;
    d.awaiting_answer = true;
    expect("waiting double tap stops the turn", tg_double_tap_stops_turn(&d));
    d.timer_ringing = true;
    expect("a ringing timer keeps double tap from stopping a turn", !tg_double_tap_stops_turn(&d));
    d.timer_ringing = false;
    d.muted = true;
    d.phase = 3;
    d.awaiting_answer = false;
    expect("DND speaking still stops the turn on double tap", tg_double_tap_stops_turn(&d));
}

int main(void)
{
    test_zones();
    test_volume();
    test_two_finger();
    test_long_hold();
    test_tap_swipe();
    test_resolve();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("touch_gesture ok\n");
    return 0;
}
