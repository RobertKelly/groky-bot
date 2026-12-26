/* Host test for face_vec_shape.c: polar silhouettes and shape morphing.
 *
 *   gcc -Wall -Werror -I main tests/test_face_vec_shape.c main/face_vec_shape.c \
 *       main/face_gesture.c -o /tmp/test_face_vec_shape -lm
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "face_gesture.h"
#include "face_vec_shape.h"

static int g_fail;
static int g_ok;

static void expect(const char *name, int cond)
{
    if (cond) {
        g_ok++;
        printf("ok %s\n", name);
    } else {
        g_fail++;
        fprintf(stderr, "FAIL %s\n", name);
    }
}

#define TWO_PI 6.28318530717958647692f

/* The 8 original shapes keep indices 0..7; the 17 site shapes follow in the
 * grok.com/product/bot picker's order. */
static const char *const k_all[] = {
    "round", "squircle", "teardrop", "dome", "tablet", "clover", "cylinder", "pebble",
    "bean", "egg", "capsule", "hex", "gem", "crystal", "wedge", "shield", "arch",
    "cloud", "leaf", "square", "sparkle", "flower", "heart", "house", "star",
};
#define ALL_COUNT ((int)(sizeof(k_all) / sizeof(k_all[0])))

/* Farthest body point from the panel centre, px at face scale 1.0. */
static float geom_reach(const fvs_geom_t *g)
{
    float best = 0.0f;
    int i;
    for (i = 0; i < FVS_SAMPLES; i++) {
        float th = TWO_PI * (float)i / (float)FVS_SAMPLES;
        float x = g->cx + g->body[i] * cosf(th);
        float y = g->cy + g->body[i] * sinf(th);
        float d = sqrtf(x * x + y * y);
        best = d > best ? d : best;
    }
    return best;
}

static float shape_reach(int shape)
{
    static fvs_geom_t g;
    fvs_shape_geom(shape, &g);
    return geom_reach(&g);
}

static float max_abs_diff(const fvs_geom_t *a, const fvs_geom_t *b)
{
    float worst = fabsf(a->cx - b->cx);
    int i;
    int e;
    if (fabsf(a->cy - b->cy) > worst) {
        worst = fabsf(a->cy - b->cy);
    }
    for (i = 0; i < FVS_SAMPLES; i++) {
        float d = fabsf(a->body[i] - b->body[i]);
        worst = d > worst ? d : worst;
    }
    for (e = 0; e < FVS_EYES; e++) {
        float d = fabsf(a->eye_x[e] - b->eye_x[e]) + fabsf(a->eye_y[e] - b->eye_y[e]);
        worst = d > worst ? d : worst;
        for (i = 0; i < FVS_EYE_SAMPLES; i++) {
            d = fabsf(a->eye[e][i] - b->eye[e][i]);
            worst = d > worst ? d : worst;
        }
    }
    return worst;
}

static void test_shapes(void)
{
    char name[128];
    int s;
    expect("25 canonical shapes", fvs_shape_count() == 25 && FVS_SHAPE_COUNT == 25 && ALL_COUNT == 25 &&
                                      FVS_SHAPE_COUNT == face_shape_canon_count());
    {
        int order = 1;
        for (s = 0; s < ALL_COUNT && s < FVS_SHAPE_COUNT; s++) {
            if (strcmp(fvs_shape_name(s), k_all[s]) != 0 || strcmp(face_shape_name(s), k_all[s]) != 0 ||
                face_shape_index(k_all[s]) != s) {
                order = 0;
            }
        }
        expect("shape names in order: round .. pebble (0..7), then bean .. star", order);
    }
    for (s = 0; s < FVS_SHAPE_COUNT; s++) {
        const fvs_shape_rec_t *rec = fvs_shape_rec(s);
        float rmax = (float)rec->r_q4 / 16.0f;
        float lo = 1e9f;
        float hi = 0.0f;
        float worst_step = 0.0f;
        float worst_wrap;
        int i;
        int bad = 0;
        snprintf(name, sizeof(name), "%s: name matches face_shape_name(%d)", fvs_shape_name(s), s);
        expect(name, strcmp(fvs_shape_name(s), face_shape_name(s)) == 0);
        snprintf(name, sizeof(name), "%s: tables are valid", fvs_shape_name(s));
        expect(name, fvs_shape_valid(s));
        for (i = 0; i < 3600; i++) {
            float th = TWO_PI * (float)i / 3600.0f;
            float r = fvs_radius(s, th);
            float r2 = fvs_radius(s, TWO_PI * (float)(i + 1) / 3600.0f);
            if (!(r == r) || r <= 0.0f) {
                bad++;
            }
            lo = r < lo ? r : lo;
            hi = r > hi ? r : hi;
            worst_step = fabsf(r2 - r) > worst_step ? fabsf(r2 - r) : worst_step;
        }
        snprintf(name, sizeof(name), "%s: radii positive and bounded (%.1f..%.1f px, max %.1f)",
                 fvs_shape_name(s), lo, hi, rmax);
        expect(name, bad == 0 && lo > 0.3f * rmax && hi <= rmax + 0.01f && hi > 0.99f * rmax);
        snprintf(name, sizeof(name), "%s: radius fits the 720 panel at 1.25x with breath (%.1f px)",
                 fvs_shape_name(s), hi * 1.25f * 1.0667f);
        expect(name, hi * 1.25f * 1.0667f < 360.0f + 40.0f);
        /* Continuity: a 0.1 degree step never jumps, including the wrap. */
        worst_wrap = fabsf(fvs_radius(s, TWO_PI - 1e-4f) - fvs_radius(s, 0.0f));
        snprintf(name, sizeof(name), "%s: periodic continuity at 0/360 deg (wrap %.3f, step %.3f px)",
                 fvs_shape_name(s), worst_wrap, worst_step);
        expect(name, worst_wrap < 0.5f && worst_step < 2.0f);
        snprintf(name, sizeof(name), "%s: r(theta) == r(theta + 2 pi) == r(theta - 2 pi)", fvs_shape_name(s));
        expect(name, fabsf(fvs_radius(s, 1.0f) - fvs_radius(s, 1.0f + TWO_PI)) < 0.01f &&
                         fabsf(fvs_radius(s, 1.0f) - fvs_radius(s, 1.0f - TWO_PI)) < 0.01f);
        {
            int e;
            int eyes_ok = 1;
            for (e = 0; e < FVS_EYES; e++) {
                float er_lo = 1e9f;
                float er_hi = 0.0f;
                for (i = 0; i < 720; i++) {
                    float r = fvs_eye_radius(s, e, TWO_PI * (float)i / 720.0f);
                    er_lo = r < er_lo ? r : er_lo;
                    er_hi = r > er_hi ? r : er_hi;
                }
                if (!(er_lo > 5.0f && er_hi < 120.0f && er_hi <= (float)rec->eye[e].r_q4 / 16.0f + 0.01f)) {
                    eyes_ok = 0;
                }
            }
            snprintf(name, sizeof(name), "%s: eye radii positive and bounded, left eye first",
                     fvs_shape_name(s));
            expect(name, eyes_ok && rec->eye[0].x_q4 < rec->eye[1].x_q4);
        }
    }
    expect("bad shape index is not valid", !fvs_shape_valid(-1) && !fvs_shape_valid(FVS_SHAPE_COUNT));
    expect("bad shape index falls back to round", strcmp(fvs_shape_name(99), "round") == 0);
    {
        float nan = 0.0f / 0.0f;
        float r = fvs_radius(0, nan);
        expect("NaN theta reads a real radius", r == r && r > 0.0f);
        r = fvs_radius(3, 1e30f);
        expect("absurd theta reads a real radius", r == r && r > 0.0f);
    }
}

static void test_ease(void)
{
    float prev = -1.0f;
    int mono = 1;
    int i;
    for (i = 0; i <= 1000; i++) {
        float v = fvs_ease_in_out((float)i / 1000.0f);
        if (v < prev - 1e-6f || v < 0.0f || v > 1.0f) {
            mono = 0;
        }
        prev = v;
    }
    expect("cubic ease-in-out is monotonic in 0..1", mono);
    expect("ease endpoints 0 -> 0, 0.5 -> 0.5, 1 -> 1",
           fvs_ease_in_out(0.0f) == 0.0f && fabsf(fvs_ease_in_out(0.5f) - 0.5f) < 1e-6f &&
               fvs_ease_in_out(1.0f) == 1.0f);
    expect("ease is slow at the ends", fvs_ease_in_out(0.1f) < 0.01f && fvs_ease_in_out(0.9f) > 0.99f);
}

static void test_morph(void)
{
    static fvs_morph_t m;
    static fvs_geom_t a;
    static fvs_geom_t b;
    static fvs_geom_t g;
    static fvs_geom_t prev;
    int a_shape = 0;
    int b_shape = 4;
    int steps = 0;
    int bounded = 1;
    int smooth = 1;
    float last_p = 0.0f;
    int mono = 1;
    int i;

    expect("morph duration is 250..300 ms", FVS_MORPH_MS >= 250 && FVS_MORPH_MS <= 300);
    fvs_shape_geom(a_shape, &a);
    fvs_shape_geom(b_shape, &b);
    fvs_morph_init(&m, a_shape);
    fvs_morph_geom(&m, &g);
    expect("idle morph is the shape itself", max_abs_diff(&g, &a) < 1e-4f && !fvs_morph_active(&m));
    fvs_morph_start(&m, b_shape, FVS_MORPH_MS);
    fvs_morph_geom(&m, &g);
    expect("morph t=0 equals shape A", max_abs_diff(&g, &a) < 1e-4f && fvs_morph_active(&m));
    memcpy(&prev, &g, sizeof(prev));
    while (fvs_morph_active(&m) && steps < 1000) {
        float p;
        fvs_morph_step(&m, 1);
        steps++;
        p = fvs_morph_progress(&m);
        if (p < last_p - 1e-6f) {
            mono = 0;
        }
        last_p = p;
        fvs_morph_geom(&m, &g);
        for (i = 0; i < FVS_SAMPLES; i++) {
            float lo = a.body[i] < b.body[i] ? a.body[i] : b.body[i];
            float hi = a.body[i] < b.body[i] ? b.body[i] : a.body[i];
            if (g.body[i] < lo - 1e-3f || g.body[i] > hi + 1e-3f) {
                bounded = 0;
            }
        }
        /* 1 ms of a 280 ms cubic ease never moves a radius by more than 2 px. */
        if (max_abs_diff(&g, &prev) > 2.0f) {
            smooth = 0;
        }
        memcpy(&prev, &g, sizeof(prev));
    }
    expect("morph runs FVS_MORPH_MS", steps == FVS_MORPH_MS);
    expect("morph progress is monotonic", mono);
    expect("morph radii stay between A and B", bounded);
    expect("morph has no jumps (1 ms steps)", smooth);
    fvs_morph_geom(&m, &g);
    expect("morph t=1 equals shape B", max_abs_diff(&g, &b) < 1e-4f && fvs_morph_target(&m) == b_shape);

    /* Duration is clamped into 250..300 ms. */
    fvs_morph_start(&m, 2, 10);
    expect("short morph is clamped to 250 ms", m.duration_ms == FVS_MORPH_MIN_MS);
    fvs_morph_start(&m, 3, 5000);
    expect("long morph is clamped to 300 ms", m.duration_ms == FVS_MORPH_MAX_MS);

    /* Retarget mid-morph: continues from the geometry on screen. */
    fvs_morph_init(&m, 0);
    fvs_morph_start(&m, 5, FVS_MORPH_MS);
    fvs_morph_step(&m, 120);
    fvs_morph_geom(&m, &prev);
    fvs_morph_start(&m, 7, FVS_MORPH_MS);
    fvs_morph_geom(&m, &g);
    expect("a swipe mid-morph does not jump", max_abs_diff(&g, &prev) < 1e-4f && m.from == -1);
    fvs_morph_step(&m, 10000);
    fvs_morph_geom(&m, &g);
    fvs_shape_geom(7, &b);
    expect("retargeted morph lands on the new shape", max_abs_diff(&g, &b) < 1e-4f && !fvs_morph_active(&m));
    fvs_morph_start(&m, 7, FVS_MORPH_MS);
    expect("morph to the shape on screen is a no-op", !fvs_morph_active(&m));
    fvs_morph_jump(&m, 2);
    fvs_morph_geom(&m, &g);
    fvs_shape_geom(2, &b);
    expect("jump sets the shape at once", max_abs_diff(&g, &b) < 1e-4f && !fvs_morph_active(&m));

    /* Every pair morphs cleanly. */
    {
        int pairs_ok = 1;
        int s0;
        int s1;
        for (s0 = 0; s0 < FVS_SHAPE_COUNT; s0++) {
            for (s1 = 0; s1 < FVS_SHAPE_COUNT; s1++) {
                fvs_morph_init(&m, s0);
                fvs_morph_start(&m, s1, FVS_MORPH_MS);
                for (i = 0; i < 40; i++) {
                    fvs_morph_step(&m, 8);
                    fvs_morph_geom(&m, &g);
                    {
                        int k;
                        for (k = 0; k < FVS_SAMPLES; k++) {
                            if (!(g.body[k] > 50.0f && g.body[k] < 340.0f)) {
                                pairs_ok = 0;
                            }
                        }
                    }
                }
                if (fvs_morph_active(&m) || fvs_morph_target(&m) != s1) {
                    pairs_ok = 0;
                }
            }
        }
        expect("all 625 shape pairs morph inside bounds and finish", pairs_ok);
    }
}

/* Panel fit (site shapes): no shape reaches farther from the panel
 * centre than dome, the farthest of the original 8, so at face scale 1.25
 * every shape keeps the original shapes' margin to the 720 px round glass
 * under the same animations (idle, listening 1.03, surprised 1.04, wake
 * pop 1.06), and so does every morph between two shapes. */
static void test_panel_fit(void)
{
    static const float scales[] = {1.0f, 1.03f, 1.04f, 1.06f};
    static fvs_morph_t m;
    static fvs_geom_t g;
    char name[160];
    float dome = shape_reach(3);
    float orig_max = 0.0f;
    float worst = 0.0f;
    int s;
    int s1;
    int morph_ok = 1;
    for (s = 0; s < 8; s++) {
        float r = shape_reach(s);
        orig_max = r > orig_max ? r : orig_max;
    }
    expect("dome is the farthest-reaching original shape", fabsf(orig_max - dome) < 1e-4f);
    for (s = 0; s < FVS_SHAPE_COUNT; s++) {
        float r = shape_reach(s);
        size_t k;
        int inside = 1;
        worst = r > worst ? r : worst;
        for (k = 0; k < sizeof(scales) / sizeof(scales[0]); k++) {
            /* The glass is 360 px; dome at the wake pop peak is the worst
             * case the original shapes already reach. */
            if (r * 1.25f * scales[k] > dome * 1.25f * scales[k] + 0.1f || r * 1.25f * scales[k] >= 360.0f) {
                inside = 0;
            }
        }
        snprintf(name, sizeof(name), "%s: inside the round panel at 1.25x (reach %.1f px idle, %.1f listening, "
                 "%.1f pop; dome %.1f)", fvs_shape_name(s), r * 1.25f, r * 1.25f * 1.03f, r * 1.25f * 1.06f,
                 dome * 1.25f * 1.06f);
        expect(name, inside);
    }
    for (s = 0; s < FVS_SHAPE_COUNT; s++) {
        for (s1 = 0; s1 < FVS_SHAPE_COUNT; s1++) {
            float limit = shape_reach(s) > shape_reach(s1) ? shape_reach(s) : shape_reach(s1);
            int i;
            if (s == s1) {
                continue;
            }
            fvs_morph_init(&m, s);
            fvs_morph_start(&m, s1, FVS_MORPH_MS);
            for (i = 0; i < 8; i++) {
                fvs_morph_step(&m, FVS_MORPH_MS / 8);
                fvs_morph_geom(&m, &g);
                if (geom_reach(&g) > limit + 0.01f) {
                    morph_ok = 0;
                }
            }
        }
    }
    expect("every morph stays within the farther of its two shapes' reach", morph_ok);
    snprintf(name, sizeof(name), "no shape reaches past dome (%.2f px at 1.0, worst %.2f)", dome, worst);
    expect(name, worst <= dome + 0.05f);
}

static void test_footprint(void)
{
    char name[96];
    size_t bytes = face_vec_shape_footprint_bytes();
    snprintf(name, sizeof(name), "static shape tables are %zu bytes (< 100 KB, ~2-4 KB per table set)", bytes);
    expect(name, bytes > 4096 && bytes < 100u * 1024u);
    expect("radius tables are uint16 at 256 samples (512 bytes per body)",
           FVS_SAMPLES == 256 && sizeof(fvs_body_table(0)[0]) == 2);
}

int main(void)
{
    test_shapes();
    test_ease();
    test_morph();
    test_panel_fit();
    test_footprint();
    if (g_fail) {
        fprintf(stderr, "%d face_vec_shape checks failed\n", g_fail);
        return 1;
    }
    printf("face_vec_shape: %d checks passed\n", g_ok);
    return 0;
}
