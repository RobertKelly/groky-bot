/* Rim clock and rim cues (no text on the face).
 * gcc -Wall -Werror -I main tests/test_rim_clock.c main/rim_clock.c main/rim_cue.c -lm */
#include "rim_clock.h"
#include "rim_cue.h"

#include <stdio.h>
#include <stdlib.h>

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

static void test_clock(void)
{
    expect("12:00 hour hand at 0", rim_clock_hour_deg10(12, 0) == 0);
    expect("12:00 minute hand at 0", rim_clock_minute_deg10(0, 0) == 0);
    expect("3:15 hour hand at 97.5 deg", rim_clock_hour_deg10(3, 15) == 975);
    expect("3:15 minute hand at 90 deg", rim_clock_minute_deg10(15, 0) == 900);
    expect("6:30 hour hand at 195 deg", rim_clock_hour_deg10(6, 30) == 1950);
    expect("6:30 minute hand at 180 deg", rim_clock_minute_deg10(30, 0) == 1800);
    expect("9:45 hour hand at 292.5 deg", rim_clock_hour_deg10(9, 45) == 2925);
    expect("9:45 minute hand at 270 deg", rim_clock_minute_deg10(45, 0) == 2700);
    expect("midnight equals noon", rim_clock_hour_deg10(0, 0) == rim_clock_hour_deg10(12, 0));
    expect("15:15 equals 3:15", rim_clock_hour_deg10(15, 15) == rim_clock_hour_deg10(3, 15));
    expect("23:59 just before the top", rim_clock_hour_deg10(23, 59) == 3595);
    expect("seconds move the minute hand", rim_clock_minute_deg10(0, 30) == 30);
    expect("59:59 just before the top", rim_clock_minute_deg10(59, 59) == 3599);

    int h = -1, m = -1, s = -1;
    rim_clock_split(0, &h, &m, &s);
    expect("split midnight", h == 0 && m == 0 && s == 0);
    rim_clock_split(86400 + 3 * 3600 + 15 * 60 + 7, &h, &m, &s);
    expect("split wraps the day", h == 3 && m == 15 && s == 7);
    rim_clock_split(-60, &h, &m, &s);
    expect("split wraps backwards", h == 23 && m == 59 && s == 0);

    expect("12 o'clock is LVGL 270", rim_clock_lv_deg(0) == 270);
    expect("3 o'clock is LVGL 0", rim_clock_lv_deg(900) == 0);
    expect("6 o'clock is LVGL 90", rim_clock_lv_deg(1800) == 90);
    expect("9 o'clock is LVGL 180", rim_clock_lv_deg(2700) == 180);

    int x = 0, y = 0;
    rim_clock_point(0, RIM_HAND_RADIUS, &x, &y);
    expect("12 o'clock point is straight up", x == RIM_CENTER && y == RIM_CENTER - RIM_HAND_RADIUS);
    rim_clock_point(900, RIM_HAND_RADIUS, &x, &y);
    expect("3 o'clock point is right", x == RIM_CENTER + RIM_HAND_RADIUS && y == RIM_CENTER);
    rim_clock_point(1800, RIM_HAND_RADIUS, &x, &y);
    expect("6 o'clock point is down", x == RIM_CENTER && y == RIM_CENTER + RIM_HAND_RADIUS);
    rim_clock_point(2700, RIM_HAND_RADIUS, &x, &y);
    expect("9 o'clock point is left", x == RIM_CENTER - RIM_HAND_RADIUS && y == RIM_CENTER);
    int inside = 1;
    int glass = GROKY_PANEL_CENTER - GROKY_PX(8);
    for (int i = 0; i < 12; i++) {
        rim_clock_point(i * 300, RIM_DOT_RADIUS, &x, &y);
        long dx = x - RIM_CENTER;
        long dy = y - RIM_CENTER;
        if (dx * dx + dy * dy > (long)glass * glass || x < 0 || y < 0 || x >= GROKY_PANEL_PX ||
            y >= GROKY_PANEL_PX) {
            inside = 0;
        }
    }
    expect("all 12 hour dots sit inside the round glass", inside);

    expect("off when the mode is off", rim_clock_mode(false, true, true, false) == RIM_CLOCK_HIDDEN);
    expect("off when the clock is not synced (no guessing)", rim_clock_mode(true, false, true, false) == RIM_CLOCK_HIDDEN);
    expect("off when not synced even dimmed", rim_clock_mode(true, false, true, true) == RIM_CLOCK_HIDDEN);
    expect("off while busy", rim_clock_mode(true, true, false, false) == RIM_CLOCK_HIDDEN);
    expect("full when idle and synced", rim_clock_mode(true, true, true, false) == RIM_CLOCK_FULL);
    expect("dim style when the backlight is dimmed", rim_clock_mode(true, true, true, true) == RIM_CLOCK_DIM);
    expect("dim marks are fainter", rim_clock_opa(RIM_CLOCK_DIM) < rim_clock_opa(RIM_CLOCK_FULL) &&
                                         rim_clock_opa(RIM_CLOCK_DIM) > 0);
    expect("hidden marks are transparent", rim_clock_opa(RIM_CLOCK_HIDDEN) == 0);
}

static void test_cues(void)
{
    rim_arc_t a = rim_cue_volume(100);
    expect("full volume fills the right rim 300..60", a.start == 300 && a.end == 60);
    a = rim_cue_volume(50);
    expect("half volume fills the lower right", a.start == 0 && a.end == 60);
    a = rim_cue_volume(0);
    expect("zero volume is empty", a.start == a.end);
    a = rim_cue_volume(150);
    expect("volume clamps at 100", a.start == 300);
    a = rim_cue_volume_track();
    expect("track spans the right rim", a.start == 300 && a.end == 60);
    a = rim_cue_fill(0);
    expect("fill starts at 12 o'clock", a.start == 270 && a.end == 270);
    a = rim_cue_fill(250);
    expect("quarter fill reaches 3 o'clock", a.end == 0);
    a = rim_cue_fill(500);
    expect("half fill reaches 6 o'clock", a.end == 90);
    a = rim_cue_fill(1000);
    expect("full fill is almost a ring", a.end == 269);

    expect("ringing pulses", rim_cue_ring_opa(0, false) != rim_cue_ring_opa(RIM_RING_PULSE_MS / 2, false));
}

/* Each opacity change repaints a large translucent ring. The paced opacity must
 * change at most about 8 times a second, hold steady inside each step,
 * and still pulse visibly. */
static void test_ring_paced(void)
{
    int raw_changes = 0, paced_changes = 0;
    int prev_raw = rim_cue_ring_opa(0, false), prev_paced = rim_cue_ring_opa_paced(0, false);
    int lo = 255, hi = 0;
    for (int t = 1; t <= 10000; t++) {
        int r = rim_cue_ring_opa(t, false);
        int p = rim_cue_ring_opa_paced(t, false);
        raw_changes += r != prev_raw;
        paced_changes += p != prev_paced;
        prev_raw = r;
        prev_paced = p;
        lo = p < lo ? p : lo;
        hi = p > hi ? p : hi;
        if (t % RIM_RING_STEP_MS != 0 && t < 2000) {
            expect("paced ringing opacity holds inside a step",
                   p == rim_cue_ring_opa_paced(t - t % RIM_RING_STEP_MS, false));
        }
        if (t < 2000) expect("paced ringing opacity is one of the pulse's values", p == rim_cue_ring_opa(t - t % RIM_RING_STEP_MS, false));
    }
    printf("ringing opacity changes in 10 s: raw %d, paced %d\n", raw_changes, paced_changes);
    expect("the unpaced ringing ring changes far more often", raw_changes > 300);
    expect("paced ringing changes at most ~8 times a second", paced_changes <= 10000 / 120 + 1);
    expect("paced ringing changes at least twice a second", paced_changes >= 20);
    expect("paced ringing still pulses between dim and bright", hi - lo >= 120 && lo >= 40);
    expect("paced ringing is steady with reduced motion",
           rim_cue_ring_opa_paced(0, true) == 200 && rim_cue_ring_opa_paced(777, true) == 200);
    expect("paced ringing steps are even before zero",
           rim_cue_ring_opa_paced(-1, false) == rim_cue_ring_opa_paced(-RIM_RING_STEP_MS, false));
}

int main(void)
{
    test_clock();
    test_cues();
    test_ring_paced();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("rim clock ok\n");
    return 0;
}
