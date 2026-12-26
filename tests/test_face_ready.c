/* Host test for main/face_ready.c: the face is dim and gray until Wi-Fi is
 * connected AND the link flag is up, fades to its normal
 * colour once both are, and goes gray again when either drops. */
#include "face_ready.h"

#include <stdio.h>
#include <stdlib.h>

#include "face_theme.h"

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

static int ch(uint32_t rgb, int shift)
{
    return (int)((rgb >> shift) & 0xFF);
}

static int is_gray(uint32_t rgb)
{
    return ch(rgb, 16) == ch(rgb, 8) && ch(rgb, 8) == ch(rgb, 0);
}

static int sat(uint32_t rgb)
{
    int r = ch(rgb, 16), g = ch(rgb, 8), b = ch(rgb, 0);
    int hi = r > g ? (r > b ? r : b) : (g > b ? g : b);
    int lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
    return hi - lo;
}

static int bright(uint32_t rgb)
{
    return (299 * ch(rgb, 16) + 587 * ch(rgb, 8) + 114 * ch(rgb, 0)) / 1000;
}

static int contrast(uint32_t a, uint32_t b)
{
    return abs(bright(a) - bright(b));
}

/* Steps the module at the 33 ms UI tick for ms milliseconds. */
static int64_t run(face_ready_t *r, int64_t now, int ms, int wifi, int link)
{
    for (int t = 0; t < ms; t += 33) {
        now += 33;
        face_ready_step(r, wifi, link, now);
    }
    return now;
}

/* The face's 10 swatches (face_player.c k_colors). */
static const uint32_t k_swatches[] = {
    0xFFFFFF, 0x97683D, 0xEA4045, 0xED712E, 0xF19D38,
    0x5BC67A, 0x54B9A6, 0x3C82F6, 0x885CF5, 0xEB4699,
};
#define NSWATCH ((int)(sizeof(k_swatches) / sizeof(k_swatches[0])))

static void check_condition(void)
{
    expect("neither up: not ready", !face_ready_online(false, false));
    expect("wifi only: not ready", !face_ready_online(true, false));
    expect("link only: not ready", !face_ready_online(false, true));
    expect("wifi and link: ready", face_ready_online(true, true));
}

static void check_boot(void)
{
    face_ready_t zero = {0};
    expect("zero-initialised state is boot: gray, offline", face_ready_mix(&zero) == 0 && !face_ready_is_online(&zero));
    face_ready_t r;
    face_ready_init(&r);
    expect("init is boot: gray, offline", face_ready_mix(&r) == 0 && !face_ready_is_online(&r));
    int64_t now = run(&r, 5000, 3000, 0, 0);
    expect("boot, neither connected: stays gray", face_ready_mix(&r) == 0 && !face_ready_is_online(&r));
    now = run(&r, now, 3000, 1, 0);
    expect("wifi connected, link down: stays gray", face_ready_mix(&r) == 0 && !face_ready_is_online(&r));
    face_ready_init(&r);
    now = run(&r, 5000, 3000, 0, 1);
    expect("link up, no wifi: stays gray", face_ready_mix(&r) == 0 && !face_ready_is_online(&r));
}

static void check_fade_in_and_out(void)
{
    face_ready_t r;
    face_ready_init(&r);
    int64_t now = run(&r, 1000, 500, 0, 0);
    now = run(&r, now, 99, 1, 1);
    expect("both up: online at once", face_ready_is_online(&r));
    expect("both up: fade has started but not finished after ~100 ms",
           face_ready_mix(&r) > 0 && face_ready_mix(&r) < FACE_READY_FULL);
    int prev = face_ready_mix(&r);
    int monotonic = 1;
    for (int i = 0; i < 30; i++) {
        now += 33;
        face_ready_step(&r, true, true, now);
        monotonic &= face_ready_mix(&r) >= prev;
        prev = face_ready_mix(&r);
    }
    expect("fade in is monotonic", monotonic);
    expect("both up: full colour after the fade", face_ready_mix(&r) == FACE_READY_FULL);
    expect("fade time is within 300..600 ms", FACE_READY_FADE_MS >= 300 && FACE_READY_FADE_MS <= 600);

    /* A drop shorter than the hold does not flash the face gray. */
    now = run(&r, now, 300, 1, 0);
    expect("link blip shorter than the hold: still full colour",
           face_ready_is_online(&r) && face_ready_mix(&r) == FACE_READY_FULL);
    now = run(&r, now, 100, 1, 1);

    /* The link drops for good. */
    now = run(&r, now, FACE_READY_DROP_HOLD_MS + 100, 1, 0);
    expect("link drop: offline after the hold", !face_ready_is_online(&r));
    now = run(&r, now, FACE_READY_FADE_MS + 100, 1, 0);
    expect("link drop: back to full gray", face_ready_mix(&r) == 0);

    /* Back up, then Wi-Fi drops. */
    now = run(&r, now, FACE_READY_FADE_MS + 100, 1, 1);
    expect("both back: full colour again", face_ready_is_online(&r) && face_ready_mix(&r) == FACE_READY_FULL);
    now = run(&r, now, FACE_READY_DROP_HOLD_MS + FACE_READY_FADE_MS + 200, 0, 1);
    expect("wifi drop: back to full gray", !face_ready_is_online(&r) && face_ready_mix(&r) == 0);

    /* Both drop. */
    now = run(&r, now, FACE_READY_FADE_MS + 100, 1, 1);
    now = run(&r, now, FACE_READY_DROP_HOLD_MS + FACE_READY_FADE_MS + 200, 0, 0);
    expect("both drop: back to full gray", !face_ready_is_online(&r) && face_ready_mix(&r) == 0);

    /* Step reports a change only when mix moves. */
    expect("steady gray: step reports no change", !face_ready_step(&r, false, false, now + 33));
    expect("going online: step reports a change", face_ready_step(&r, true, true, now + 66));

    /* A clock that jumps (first call, long stall, going backwards) never
     * overshoots or breaks the range. */
    face_ready_init(&r);
    face_ready_step(&r, true, true, 123456789);
    expect("first step after boot does not jump to full", face_ready_mix(&r) == 0);
    face_ready_step(&r, true, true, 123456789 + 100000);
    expect("long stall lands on full, not past it", face_ready_mix(&r) == FACE_READY_FULL);
    face_ready_step(&r, true, true, 5);
    expect("clock going backwards keeps full", face_ready_mix(&r) == FACE_READY_FULL);
}

static void check_colour(void)
{
    const uint32_t bgs[] = {FACE_BG_BLACK, FACE_BG_CREAM};
    for (int bi = 0; bi < 2; bi++) {
        uint32_t bg = bgs[bi];
        int light = bg == FACE_BG_CREAM;
        int online_same = 1, dim_gray = 1, dim_desat = 1, dim_darker = 1, dim_visible = 1, mono = 1, ends = 1;
        for (int ci = 0; ci < NSWATCH; ci++) {
            uint32_t rgb = face_theme_bot_rgb(light, ci, k_swatches[ci]);
            online_same &= face_ready_rgb(rgb, bg, FACE_READY_FULL) == rgb;
            online_same &= face_ready_rgb(rgb, bg, FACE_READY_FULL + 5) == rgb;
            uint32_t dim = face_ready_rgb(rgb, bg, 0);
            ends &= dim == face_ready_dim_rgb(rgb, bg) && face_ready_rgb(rgb, bg, -5) == dim;
            dim_gray &= is_gray(dim);
            dim_desat &= sat(dim) == 0 && (sat(rgb) == 0 || sat(dim) < sat(rgb));
            /* Dimmed: less contrast against the background than the colour. */
            dim_darker &= contrast(dim, bg) < contrast(rgb, bg) || contrast(rgb, bg) < 72;
            dim_visible &= contrast(dim, bg) >= 48;
            if (!light) {
                dim_darker &= bright(dim) <= 128 && (bright(dim) < bright(rgb) || bright(rgb) < 72);
            }
            /* The blend walks from the gray to the colour, each channel monotonic. */
            uint32_t prev = dim;
            for (int mix = 50; mix <= FACE_READY_FULL; mix += 50) {
                uint32_t cur = face_ready_rgb(rgb, bg, mix);
                for (int s = 0; s <= 16; s += 8) {
                    int a = ch(prev, s), b = ch(cur, s), to = ch(rgb, s), from = ch(dim, s);
                    if (to >= from) {
                        mono &= b >= a && b <= to;
                    } else {
                        mono &= b <= a && b >= to;
                    }
                }
                prev = cur;
            }
        }
        const char *theme = light ? "cream" : "black";
        char name[128];
        snprintf(name, sizeof(name), "%s glass: online colour is unchanged (pixel-identical)", theme);
        expect(name, online_same);
        snprintf(name, sizeof(name), "%s glass: mix 0 is the dim gray", theme);
        expect(name, ends);
        snprintf(name, sizeof(name), "%s glass: offline face is pure gray", theme);
        expect(name, dim_gray);
        snprintf(name, sizeof(name), "%s glass: offline face is desaturated", theme);
        expect(name, dim_desat);
        snprintf(name, sizeof(name), "%s glass: offline face is dimmer than the colour", theme);
        expect(name, dim_darker);
        snprintf(name, sizeof(name), "%s glass: offline face stays visible", theme);
        expect(name, dim_visible);
        snprintf(name, sizeof(name), "%s glass: blend runs monotonically gray -> colour", theme);
        expect(name, mono);
    }
    uint32_t white_dim = face_ready_dim_rgb(0xFFFFFF, FACE_BG_BLACK);
    expect("white on black dims to a mid gray", is_gray(white_dim) && bright(white_dim) >= 96 && bright(white_dim) <= 140);
    uint32_t black_dim = face_ready_dim_rgb(FACE_BG_BLACK, FACE_BG_CREAM);
    expect("black bot on cream fades to a mid gray", is_gray(black_dim) && bright(black_dim) >= 96 && bright(black_dim) <= 160);
    uint32_t mid = face_ready_rgb(0x3C82F6, FACE_BG_BLACK, FACE_READY_FULL / 2);
    expect("half-way blend sits between gray and blue",
           mid != 0x3C82F6 && mid != face_ready_dim_rgb(0x3C82F6, FACE_BG_BLACK) && sat(mid) > 0);
}

int main(void)
{
    check_condition();
    check_boot();
    check_fade_in_and_out();
    check_colour();
    if (g_failed) {
        fprintf(stderr, "%d face_ready checks failed\n", g_failed);
        return 1;
    }
    printf("face_ready checks passed\n");
    return 0;
}
