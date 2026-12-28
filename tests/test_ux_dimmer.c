#include "ux_dimmer.h"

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

#define HM(h, m) ((h) * 60 + (m))

/* Run the room light for a while; returns the target at noon. */
static int room_for(ux_dimmer_t *d, int32_t lux_x10, int ms)
{
    for (int t = 0; t < ms; t += 33) {
        ux_dimmer_room(d, lux_x10, 33);
    }
    return ux_dimmer_target(d, 100000, 12 * 60, true, false, false);
}

static void test_room_light(void)
{
    int rising = 1;
    for (int32_t lux = 1; lux < 5000; lux++) {
        rising = rising && ux_dimmer_room_share(lux) >= ux_dimmer_room_share(lux - 1);
    }
    expect("a brighter room never asks for less", rising);
    expect("a dark room is the smallest share", ux_dimmer_room_share(0) == UX_AMB_DARK);
    expect("a well-lit room is the full level", ux_dimmer_room_share(3000) == 100 &&
                                                    ux_dimmer_room_share(INT32_MAX) == 100);

    ux_dimmer_t d;
    ux_dimmer_init(&d, 80, true, 22, 7);
    expect("no sensor leaves the set level alone", room_for(&d, UX_AMB_NO_LIGHT, 60000) == 80);
    expect("a well-lit room shows the set level", room_for(&d, 5000, 10000) == 80);
    expect("a shadow under 2 s does nothing", room_for(&d, 10, 1900) == 80);
    expect("light coming back resets the wait", room_for(&d, 5000, 100) == 80 && room_for(&d, 10, 1900) == 80);
    room_for(&d, 5000, 100);
    int last = 80;
    int smooth = 1;
    for (int t = 0; t < 20000; t += 33) {
        int now = room_for(&d, 10, 33);
        smooth = smooth && now <= last && last - now <= 2;
        last = now;
    }
    expect("a dark room glides down with no jumps", smooth && last == 12);
    expect("night dimming still goes lower", ux_dimmer_target(&d, 100000, 23 * 60, true, false, false) == 5);
    for (int t = 0; t < 10000; t += 33) {
        int now = room_for(&d, 5000, 33);
        smooth = smooth && now >= last && now - last <= 4;
        last = now;
    }
    expect("light on glides back up to the set level", smooth && last == 80);

    /* Flicker: +-10 % around 50 lx, a new value each second. */
    int steady = room_for(&d, 500, 20000);
    int still = 1;
    for (int i = 0; i < 120; i++) {
        still = still && room_for(&d, i % 2 ? 550 : 450, 1000) == steady;
    }
    expect("flickering light does not move the backlight", still);

    expect("losing the sensor returns to the set level", room_for(&d, UX_AMB_NO_LIGHT, 15000) == 80);
    ux_dimmer_set_level(&d, 10);
    expect("a low level stays readable in the dark", room_for(&d, 0, 20000) == UX_DIM_MIN_PCT);

    ux_dimmer_t boot;
    ux_dimmer_init(&boot, 80, true, 22, 7);
    ux_dimmer_room(&boot, 10, 33);
    expect("the first reading needs no wait", boot.amb_goal == UX_AMB_DARK);
}

int main(void)
{
    test_room_light();
    ux_dimmer_t d;
    ux_dimmer_init(&d, 80, true, 22, 7);
    expect("level clamps to 10..100", ux_dimmer_clamp_level(0) == 10 && ux_dimmer_clamp_level(150) == 100 &&
                                         ux_dimmer_clamp_level(55) == 55);
    expect("tap keeps it bright for 30 s", UX_DIM_WAKE_MS == 30000);

    expect("23:00 is quiet (wraps midnight)", ux_dimmer_quiet(&d, HM(23, 0), true));
    expect("02:30 is quiet", ux_dimmer_quiet(&d, HM(2, 30), true));
    expect("06:59 is quiet", ux_dimmer_quiet(&d, HM(6, 59), true));
    expect("07:00 is not quiet", !ux_dimmer_quiet(&d, HM(7, 0), true));
    expect("12:00 is not quiet", !ux_dimmer_quiet(&d, HM(12, 0), true));
    expect("22:00 is quiet", ux_dimmer_quiet(&d, HM(22, 0), true));
    expect("unknown time is never quiet", !ux_dimmer_quiet(&d, HM(23, 0), false));
    ux_dimmer_t day;
    ux_dimmer_init(&day, 80, true, 13, 15);
    expect("a same-day window works", ux_dimmer_quiet(&day, HM(14, 0), true) && !ux_dimmer_quiet(&day, HM(15, 0), true));
    ux_dimmer_t none;
    ux_dimmer_init(&none, 80, true, 5, 5);
    expect("start == end is no quiet hours", !ux_dimmer_quiet(&none, HM(5, 0), true));

    expect("daytime target is the level", ux_dimmer_target(&d, 0, HM(12, 0), true, false, false) == 80);
    expect("quiet hours dim to 5 %", ux_dimmer_target(&d, 0, HM(23, 0), true, false, false) == 5);
    expect("the idle frame night flag dims too", ux_dimmer_target(&d, 0, HM(12, 0), true, true, false) == 5);
    expect("the night flag dims even without a synced clock", ux_dimmer_target(&d, 0, 0, false, true, false) == 5);
    expect("night state is reported for the sleepy face", ux_dimmer_night(&d, 0, HM(23, 0), true, false));
    ux_dimmer_touch(&d, 1000);
    expect("a tap wakes the backlight to the level", ux_dimmer_target(&d, 1000, HM(23, 0), true, false, false) == 80);
    expect("still awake at 29 s", ux_dimmer_target(&d, 30000, HM(23, 0), true, false, false) == 80);
    expect("not night while awake", !ux_dimmer_night(&d, 20000, HM(23, 0), true, false));
    expect("back to dim after 30 s", ux_dimmer_target(&d, 31000, HM(23, 0), true, false, false) == 5);

    expect("muted daytime is 10 points below half the level",
           ux_dimmer_target(&d, 0, HM(12, 0), true, false, true) == 30);
    expect("muted night sits on the visible floor",
           ux_dimmer_target(&d, 50000, HM(23, 0), true, false, true) == 3);
    expect("muted while awake still dims",
           ux_dimmer_target(&d, 20000, HM(23, 0), true, false, true) == 30);
    ux_dimmer_set_level(&d, 10);
    expect("muted at the lowest level keeps a visible floor",
           ux_dimmer_target(&d, 0, HM(12, 0), true, false, true) == 3);
    ux_dimmer_t low;
    ux_dimmer_init(&low, 10, true, 22, 7);
    expect("quiet hours dim a low level to 5 %", ux_dimmer_target(&low, 0, HM(23, 0), true, false, false) == 5);
    ux_dimmer_t off;
    ux_dimmer_init(&off, 70, false, 22, 7);
    expect("auto-dim off ignores quiet hours", ux_dimmer_target(&off, 0, HM(23, 0), true, false, false) == 70);
    expect("auto-dim off ignores the night flag", ux_dimmer_target(&off, 0, HM(23, 0), true, true, false) == 70);
    expect("auto-dim off is never night", !ux_dimmer_night(&off, 0, HM(23, 0), true, true));
    expect("auto-dim off still applies mute", ux_dimmer_target(&off, 0, HM(12, 0), true, false, true) == 25);
    expect("unmuted daytime stays at the set level",
           ux_dimmer_target(&off, 0, HM(12, 0), true, false, false) == 70);
    expect("quiet and mute stay above zero",
           ux_dimmer_target(&d, 0, HM(23, 0), true, false, true) > 0 &&
               ux_dimmer_target(&low, 0, HM(23, 0), true, false, false) > 0);

    ux_dimmer_t r;
    ux_dimmer_init(&r, 80, true, 22, 7);
    expect("first step jumps to the target", ux_dimmer_step(&r, 80, 33) == 80);
    int out = 80;
    int steps = 0;
    while (out > 5 && steps < 1000) {
        out = ux_dimmer_step(&r, 5, 33);
        steps++;
    }
    expect("dimming glides (takes more than half a second)", steps * 33 > 500);
    expect("dimming finishes in under 2 s", steps * 33 < 2000);
    expect("dimming lands exactly on the target", out == 5);
    steps = 0;
    while (out < 80 && steps < 1000) {
        out = ux_dimmer_step(&r, 80, 33);
        steps++;
    }
    expect("waking is quick (under 0.25 s)", steps * 33 <= 250);
    expect("waking lands exactly on the level", out == 80);
    expect("a zero dt step does not move much", ux_dimmer_step(&r, 10, 0) >= 79);
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("ux_dimmer ok\n");
    return 0;
}
