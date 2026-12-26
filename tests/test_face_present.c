#include <stdio.h>
#include <string.h>

#include "face_present.h"

static int g_fail;
static int g_ok;

static void expect(const char *name, int cond)
{
    if (cond) {
        g_ok++;
        printf("ok %s\n", name);
    } else {
        g_fail++;
        printf("FAIL %s\n", name);
    }
}

static int rect_eq(fvx_rect_t r, int x0, int y0, int x1, int y1)
{
    return r.x0 == x0 && r.y0 == y0 && r.x1 == x1 && r.y1 == y1;
}

static int covers(fvx_rect_t outer, fvx_rect_t inner)
{
    return outer.x0 <= inner.x0 && outer.y0 <= inner.y0 && outer.x1 >= inner.x1 && outer.y1 >= inner.y1;
}

static void test_regions(void)
{
    static char fb[3];
    fpr_slots_t s;
    fvx_rect_t a = {100, 120, 400, 500};
    fvx_rect_t b = {130, 90, 450, 480};
    fvx_rect_t r;
    fpr_slots_reset(&s);
    r = fpr_region(&s, &fb[0], a, 0xFFFFFF, 0, 720, 720);
    expect("a framebuffer never drawn gets a full-screen blend", rect_eq(r, 0, 0, 720, 720));
    r = fpr_region(&s, &fb[1], a, 0xFFFFFF, 0, 720, 720);
    expect("each of the three framebuffers starts with a full blend", rect_eq(r, 0, 0, 720, 720));
    r = fpr_region(&s, &fb[2], a, 0xFFFFFF, 0, 720, 720);
    expect("the third framebuffer too", rect_eq(r, 0, 0, 720, 720));
    r = fpr_region(&s, &fb[0], b, 0xFFFFFF, 0, 720, 720);
    expect("a known framebuffer blends the union of its old and new face box", covers(r, a) && covers(r, b));
    expect("the union is tight in y", r.y0 == 90 && r.y1 == 500);
    expect("x is aligned to 16 pixels for the PPA", r.x0 % FPR_ALIGN_X == 0 && r.x1 % FPR_ALIGN_X == 0 &&
                                                       r.x0 == 96 && r.x1 == 464);
    r = fpr_region(&s, &fb[0], a, 0x00FF00, 0, 720, 720);
    expect("a new face colour repaints the whole framebuffer", rect_eq(r, 0, 0, 720, 720));
    r = fpr_region(&s, &fb[0], a, 0x00FF00, 0x202020, 720, 720);
    expect("a new background colour repaints the whole framebuffer", rect_eq(r, 0, 0, 720, 720));
    fpr_slots_reset(&s);
    r = fpr_region(&s, &fb[1], b, 0x00FF00, 0x202020, 720, 720);
    expect("a reset forgets every framebuffer", rect_eq(r, 0, 0, 720, 720));
    {
        fvx_rect_t edge = {700, 700, 720, 720};
        fvx_rect_t empty = {0, 0, 0, 0};
        r = fpr_region(&s, &fb[1], edge, 0x00FF00, 0x202020, 720, 720);
        expect("the aligned region stays inside the panel", r.x1 <= 720 && r.y1 <= 720 && covers(r, b) &&
                                                                covers(r, edge));
        r = fpr_region(&s, &fb[1], empty, 0x00FF00, 0x202020, 720, 720);
        expect("an empty new box still clears the old one", covers(r, edge));
        r = fpr_region(&s, &fb[1], empty, 0x00FF00, 0x202020, 720, 720);
        expect("two empty boxes blend nothing", r.x1 <= r.x0 || r.y1 <= r.y0);
    }
    {
        static char more[5];
        int i;
        fpr_slots_reset(&s);
        for (i = 0; i < 5; i++) {
            fpr_region(&s, &more[i], a, 1, 2, 720, 720);
        }
        r = fpr_region(&s, &more[0], a, 1, 2, 720, 720);
        expect("an evicted framebuffer is treated as unknown", rect_eq(r, 0, 0, 720, 720));
    }
}

static void test_pace(void)
{
    fpr_pace_t p;
    int dt = -1;
    int frames = 0;
    int64_t t;
    int64_t last = 0;
    int max_gap = 0;
    int min_gap = 1000000;
    fpr_pace_init(&p, 33333, 0);
    expect("the first frame is due at once", fpr_pace_due(&p, 0, &dt) == 1 && dt == 0);
    expect("a wake before the next frame does nothing", fpr_pace_due(&p, 20000, &dt) == 0);
    expect("a wake a little early still steps the frame", fpr_pace_due(&p, 33333 - 2000, &dt) == 1 && dt == 31);
    for (t = 60000; t < 2000000; t += 10000) {
        if (fpr_pace_due(&p, t, &dt)) {
            int gap = (int)(t - last);
            if (frames > 0) {
                max_gap = gap > max_gap ? gap : max_gap;
                min_gap = gap < min_gap ? gap : min_gap;
            }
            last = t;
            frames++;
        }
    }
    expect("a 10 ms tick never skips a whole frame", max_gap <= 40000 && min_gap >= 30000);
    expect("the frame rate holds near 30 fps", frames >= 55 && frames <= 61);

    fpr_pace_init(&p, 33333, 0);
    fpr_pace_due(&p, 0, &dt);
    for (t = 33333; t <= 33333 * 60; t += 33333) {
        if (!fpr_pace_due(&p, t, &dt) || dt < 33 || dt > 34) {
            break;
        }
    }
    expect("an exact 33.3 ms clock steps every wake with dt 33", t > 33333 * 60);

    fpr_pace_init(&p, 33333, 0);
    fpr_pace_due(&p, 0, &dt);
    expect("a stall steps once with the real elapsed time", fpr_pace_due(&p, 70000, &dt) == 1 && dt == 70);
    expect("no burst of catch-up frames after a stall", fpr_pace_due(&p, 71000, &dt) == 0);
    expect("the next frame is a full period after the stall", fpr_pace_due(&p, 70000 + 33333, &dt) == 1);
    fpr_pace_init(&p, 33333, 0);
    fpr_pace_due(&p, 0, &dt);
    expect("a very long stall is clamped", fpr_pace_due(&p, 5000000, &dt) == 1 && dt == FPR_MAX_DT_MS);
}

static void test_gate(void)
{
    fpr_gate_t g;
    int i;
    int on = 0;
    fpr_gate_init(&g);
    for (i = 0; i < FPR_ENTER_TICKS - 1; i++) {
        on |= fpr_gate_update(&g, 1);
    }
    expect("the PPA path waits for a calm screen", on == 0);
    expect("then switches on", fpr_gate_update(&g, 1) == 1);
    expect("any rim cue, overlay or menu leaves it at once", fpr_gate_update(&g, 0) == 0);
    expect("and it waits again before coming back", fpr_gate_update(&g, 1) == 0);
}

static void test_rgb565(void)
{
    expect("white is 0xFFFF", fpr_rgb565(0xFFFFFF) == 0xFFFF);
    expect("black is 0", fpr_rgb565(0x000000) == 0);
    expect("pure red", fpr_rgb565(0xFF0000) == 0xF800);
    expect("pure green", fpr_rgb565(0x00FF00) == 0x07E0);
    expect("pure blue", fpr_rgb565(0x0000FF) == 0x001F);
}

int main(void)
{
    test_regions();
    test_pace();
    test_gate();
    test_rgb565();
    printf("%d ok, %d failed\n", g_ok, g_fail);
    if (g_fail) {
        printf("face present tests failed\n");
        return 1;
    }
    printf("face present tests passed\n");
    return 0;
}
