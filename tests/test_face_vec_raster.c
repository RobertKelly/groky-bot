/* Host test for face_vec_raster.c: full-brightness bodies, 1 px
 * anti-aliased edges, eye cut-outs, every mood without out-of-bounds
 * writes, no working dots (working leaves the frame unchanged), the
 * dirty-box clear, timing and the static footprint.
 *
 *   gcc -Wall -Werror -O2 -I main tests/test_face_vec_raster.c main/face_vec_raster.c \
 *       main/face_vec_shape.c main/face_vec_rig.c -o /tmp/test_face_vec_raster -lm
 *
 * With a path argument it also writes the FVS_SHAPE_COUNT idle silhouettes (720x720 A8
 * each, face scale 1.0) for tests/test_face_vec_accuracy.py.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "face_vec_raster.h"
#include "face_vec_rig.h"
#include "face_vec_shape.h"

#define W 720
#define H 720
#define GUARD 4096
#define STRIP 16
#define DUMP_BREATH_FRAMES 30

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

static uint8_t *g_mem;     /* GUARD | W*H | GUARD */
static uint8_t *g_buf;
static void *g_scratch_mem;
static fvx_scratch_t g_scratch;

static void guard_fill(void)
{
    memset(g_mem, 0xA5, GUARD);
    memset(g_mem + GUARD + W * H, 0x5A, GUARD);
}

static int guard_ok(void)
{
    int i;
    for (i = 0; i < GUARD; i++) {
        if (g_mem[i] != 0xA5 || g_mem[GUARD + W * H + i] != 0x5A) {
            return 0;
        }
    }
    return 1;
}

static uint8_t px(int x, int y)
{
    return g_buf[y * W + x];
}

static void render(int shape, const fvr_pose_t *pose, float scale, fvx_rect_t *box)
{
    fvs_geom_t g;
    fvx_view_t v = {scale, W / 2.0f, H / 2.0f};
    fvs_shape_geom(shape, &g);
    fvx_render(&g, pose, &v, g_buf, W, H, W, NULL, box, &g_scratch, NULL);
}

/* Screen position of a body-local point for the neutral pose. */
static void local_to_screen(int shape, float lx, float ly, float scale, int *sx, int *sy)
{
    const fvs_shape_rec_t *rec = fvs_shape_rec(shape);
    *sx = (int)lroundf(W / 2.0f + ((float)rec->cx_q4 / 16.0f + lx) * scale);
    *sy = (int)lroundf(H / 2.0f + ((float)rec->cy_q4 / 16.0f + ly) * scale);
}

static void test_brightness_and_edges(void)
{
    char name[160];
    int s;
    fvr_pose_t pose;
    fvr_pose_neutral(&pose);
    for (s = 0; s < FVS_SHAPE_COUNT; s++) {
        fvx_rect_t box;
        int full = 0;
        int mid = 0;
        int outside_nonzero = 0;
        int x;
        int y;
        int worst_ramp = 0;
        int ramps = 0;
        int cx;
        int cy;
        float scale = 1.25f;
        render(s, &pose, scale, &box);
        for (y = 0; y < H; y++) {
            for (x = 0; x < W; x++) {
                uint8_t v = px(x, y);
                if (v == 255) {
                    full++;
                } else if (v != 0) {
                    mid++;
                }
                if (v != 0 && (x < box.x0 || x >= box.x1 || y < box.y0 || y >= box.y1)) {
                    outside_nonzero++;
                }
            }
        }
        /* A point halfway between the body centre and its bottom edge
         * (below the eyes) is solid body. */
        local_to_screen(s, 0.0f, fvs_radius(s, 1.5707963f) * 0.75f, scale, &cx, &cy);
        snprintf(name, sizeof(name), "%s: body interior is full 255 (%d px at 255)", fvs_shape_name(s), full);
        expect(name, px(cx, cy) == 255 && full > 100000);
        snprintf(name, sizeof(name), "%s: alpha is 0 outside the drawn box and at the panel corners",
                 fvs_shape_name(s));
        expect(name, outside_nonzero == 0 && px(0, 0) == 0 && px(W - 1, H - 1) == 0 && px(W - 1, 0) == 0);
        /* Rows through the middle band cross the outline's near-vertical
         * sides: outside 0 -> inside 255 passes through at most 3
         * intermediate pixels on the left and on the right. */
        for (y = box.y0 + (box.y1 - box.y0) * 3 / 8; y < box.y1 - (box.y1 - box.y0) * 3 / 8; y++) {
            int run = 0;
            for (x = box.x0; x < box.x1 && px(x, y) < 255; x++) {
                run += px(x, y) > 0;
            }
            worst_ramp = run > worst_ramp ? run : worst_ramp;
            run = 0;
            for (x = box.x1 - 1; x >= box.x0 && px(x, y) < 255; x--) {
                run += px(x, y) > 0;
            }
            worst_ramp = run > worst_ramp ? run : worst_ramp;
            ramps += 2;
        }
        {
            /* Over the whole outline, about one partial pixel per pixel of
             * edge length: the anti-aliasing band is 1 px wide. */
            float perim = 0.0f;
            const fvs_shape_rec_t *rec = fvs_shape_rec(s);
            int i;
            int e;
            for (i = 0; i < 1024; i++) {
                float t0 = 6.2831853f * (float)i / 1024.0f;
                float t1 = 6.2831853f * (float)(i + 1) / 1024.0f;
                float r0 = fvs_radius(s, t0);
                float r1 = fvs_radius(s, t1);
                perim += hypotf(r1 * cosf(t1) - r0 * cosf(t0), r1 * sinf(t1) - r0 * sinf(t0));
                for (e = 0; e < FVS_EYES; e++) {
                    r0 = fvs_eye_radius(s, e, t0);
                    r1 = fvs_eye_radius(s, e, t1);
                    perim += hypotf(r1 * cosf(t1) - r0 * cosf(t0), r1 * sinf(t1) - r0 * sinf(t0));
                }
            }
            perim *= scale;
            (void)rec;
            snprintf(name, sizeof(name), "%s: smooth 1 px AA edges (%d edge px for %.0f px of outline, middle-band ramp <= %d)",
                     fvs_shape_name(s), mid, perim, worst_ramp);
            expect(name, ramps > 100 && worst_ramp <= 3 && (float)mid > 0.5f * perim && (float)mid < 1.6f * perim);
        }
        {
            /* Columns too: vertical edges are anti-aliased, not stepped. */
            int col_mid = 0;
            for (x = box.x0; x < box.x1; x++) {
                for (y = box.y0; y < box.y0 + (box.y1 - box.y0) / 4; y++) {
                    uint8_t v = px(x, y);
                    if (v > 0 && v < 255) {
                        col_mid++;
                    }
                }
            }
            snprintf(name, sizeof(name), "%s: top edge has intermediate alpha (%d px)", fvs_shape_name(s), col_mid);
            expect(name, col_mid > 100);
        }
        {
            /* Eye cut-outs: 0 inside with an anti-aliased rim. */
            const fvs_shape_rec_t *rec = fvs_shape_rec(s);
            int e;
            int eyes_ok = 1;
            int rim = 0;
            for (e = 0; e < FVS_EYES; e++) {
                int ex;
                int ey;
                int dx;
                local_to_screen(s, (float)rec->eye[e].x_q4 / 16.0f, (float)rec->eye[e].y_q4 / 16.0f, scale, &ex, &ey);
                if (px(ex, ey) != 0) {
                    eyes_ok = 0;
                }
                for (dx = -60; dx <= 60; dx++) {
                    uint8_t v = px(ex + dx, ey);
                    if (v > 0 && v < 255) {
                        rim++;
                    }
                }
            }
            snprintf(name, sizeof(name), "%s: eye cut-outs reach 0 inside with a smooth rim (%d rim px)",
                     fvs_shape_name(s), rim);
            expect(name, eyes_ok && rim >= 4);
        }
    }
}

static void test_features(void)
{
    fvr_pose_t pose;
    fvx_rect_t box;
    const fvs_shape_rec_t *rec = fvs_shape_rec(0);
    int ex;
    int ey;
    int e;
    fvr_pose_neutral(&pose);
    pose.blink = 1.0f;
    render(0, &pose, 1.25f, &box);
    local_to_screen(0, (float)rec->eye[0].x_q4 / 16.0f, (float)rec->eye[0].y_q4 / 16.0f, 1.25f, &ex, &ey);
    expect("closed blink fills the eye with body", px(ex, ey) == 255);
    pose.blink = 0.5f;
    render(0, &pose, 1.25f, &box);
    expect("half blink still cuts the eye centre", px(ex, ey) == 0);
    {
        /* Half blink halves the eye's height. */
        int top_open = -1;
        int top_half = -1;
        int y;
        fvr_pose_neutral(&pose);
        render(0, &pose, 1.25f, &box);
        for (y = ey - 120; y < ey; y++) {
            if (px(ex, y) < 128) {
                top_open = y;
                break;
            }
        }
        pose.blink = 0.5f;
        render(0, &pose, 1.25f, &box);
        for (y = ey - 120; y < ey; y++) {
            if (px(ex, y) < 128) {
                top_half = y;
                break;
            }
        }
        expect("half blink lowers the upper eye edge by about a quarter of its height",
               top_open > 0 && top_half > top_open + 10);
    }
    fvr_pose_neutral(&pose);
    pose.lid_top[0] = 0.5f;
    pose.lid_top[1] = 0.5f;
    render(0, &pose, 1.25f, &box);
    {
        int y;
        int first = -1;
        for (y = ey - 120; y < ey + 120; y++) {
            if (px(ex, y) == 0) {
                first = y;
                break;
            }
        }
        expect("sleepy half lids cut the top half of the eye", first > ey - 10 && first < ey + 20);
    }
    fvr_pose_neutral(&pose);
    pose.lid_bottom[0] = 0.58f;
    pose.lid_bottom[1] = 0.58f;
    render(0, &pose, 1.25f, &box);
    {
        int y;
        int last = -1;
        for (y = ey + 120; y > ey - 120; y--) {
            if (px(ex, y) == 0) {
                last = y;
                break;
            }
        }
        expect("happy cheeks lift the bottom of the eye", last > 0 && last < ey + 5);
    }
    {
        /* Working: no dots below the face and no shrink or
         * lift. For every shape and a
         * few face poses (neutral, listening size, wake pop, gaze, half
         * blink, happy cheeks), rendering with the working amount on, at
         * any amount and with the dots at their largest, highest and fully
         * opaque, gives exactly the frame with working off. */
        static uint8_t off_buf[W * H];
        static const float amounts[] = {0.001f, 0.12f, 0.25f, 0.5f, 0.75f, 0.9f, 1.0f};
        int shape;
        int same = 1;
        int same_box = 1;
        int lower = 1;
        int variant;
        for (shape = 0; shape < FVS_SHAPE_COUNT; shape++) {
            for (variant = 0; variant < 6; variant++) {
                fvx_rect_t off_box;
                size_t ai;
                int k;
                int y;
                fvr_pose_neutral(&pose);
                if (variant == 1) {
                    pose.scale = 1.03f;
                } else if (variant == 2) {
                    pose.scale = 1.06f;
                } else if (variant == 3) {
                    pose.look_x = 12.0f;
                    pose.look_y = -6.0f;
                } else if (variant == 4) {
                    pose.blink = 0.5f;
                } else if (variant == 5) {
                    pose.lid_bottom[0] = 0.58f;
                    pose.lid_bottom[1] = 0.58f;
                }
                render(shape, &pose, 1.25f, &off_box);
                memcpy(off_buf, g_buf, sizeof(off_buf));
                /* Nothing in the band below the face, about 224 px under
                 * the centre at scale 1.0. */
                for (y = off_box.y1; y < H; y++) {
                    int x;
                    for (x = 0; x < W; x++) {
                        if (off_buf[y * W + x] != 0) {
                            lower = 0;
                        }
                    }
                }
                for (ai = 0; ai < sizeof(amounts) / sizeof(amounts[0]); ai++) {
                    fvx_rect_t on_box;
                    pose.dots = amounts[ai];
                    for (k = 0; k < FVR_DOTS; k++) {
                        pose.dot_alpha[k] = 1.0f;
                        pose.dot_r[k] = FVR_DOT_R_MAX;
                        pose.dot_dy[k] = -FVR_DOT_RISE;
                    }
                    render(shape, &pose, 1.25f, &on_box);
                    if (memcmp(off_buf, g_buf, sizeof(off_buf)) != 0) {
                        same = 0;
                        fprintf(stderr, "shape %d variant %d amount %.3f: working changes the frame\n", shape,
                                variant, (double)amounts[ai]);
                    }
                    if (on_box.x0 != off_box.x0 || on_box.y0 != off_box.y0 || on_box.x1 != off_box.x1 ||
                        on_box.y1 != off_box.y1) {
                        same_box = 0;
                    }
                }
            }
        }
        expect("working: every shape renders pixel-identical with working on (any amount) and off", same);
        expect("working: every shape keeps the same bounding box with working on and off", same_box);
        expect("working: nothing is drawn below the face box (no dots under it)", lower);
    }
    /* Eyes ride the gaze. */
    fvr_pose_neutral(&pose);
    pose.look_x = 12.0f;
    render(0, &pose, 1.25f, &box);
    local_to_screen(0, (float)rec->eye[0].x_q4 / 16.0f + 12.0f, (float)rec->eye[0].y_q4 / 16.0f, 1.25f, &ex, &ey);
    expect("gaze moves the eye cut-outs", px(ex, ey) == 0);
    (void)e;
}

static void test_all_moods_no_oob(void)
{
    char name[128];
    int m;
    fvx_view_t v = {1.25f, W / 2.0f, H / 2.0f};
    for (m = 0; m < FVR_MOOD_COUNT; m++) {
        fvr_rig_t rig;
        fvr_pose_t pose;
        static fvs_morph_t morph;
        fvs_geom_t g;
        fvx_rect_t prev = {0, 0, 0, 0};
        fvx_rect_t box;
        int frame;
        int bad = 0;
        int nonzero_outside = 0;
        fvr_init(&rig, 77u + (uint32_t)m);
        fvs_morph_init(&morph, m % FVS_SHAPE_COUNT);
        fvr_set_mood(&rig, (fvr_mood_t)m);
        guard_fill();
        memset(g_buf, 0, W * H);
        for (frame = 0; frame < 300; frame++) {
            if (frame % 40 == 20) {
                fvs_morph_start(&morph, (fvs_morph_target(&morph) + 3) % FVS_SHAPE_COUNT, FVS_MORPH_MS);
            }
            if (frame == 100) {
                fvr_pop(&rig);
            }
            fvr_step(&rig, 33);
            fvs_morph_step(&morph, 33);
            fvr_pose(&rig, &pose);
            fvs_morph_geom(&morph, &g);
            if (fvx_render(&g, &pose, &v, g_buf, W, H, W, frame == 0 ? NULL : &prev, &box, &g_scratch, NULL) != 0) {
                bad++;
            }
            prev = box;
        }
        {
            int x;
            int y;
            for (y = 0; y < H; y++) {
                for (x = 0; x < W; x++) {
                    if (px(x, y) != 0 && (x < box.x0 || x >= box.x1 || y < box.y0 || y >= box.y1)) {
                        nonzero_outside++;
                    }
                }
            }
        }
        snprintf(name, sizeof(name), "%s: 300 frames with shape morphs, no OOB writes, stale pixels cleared",
                 fvr_mood_name((fvr_mood_t)m));
        expect(name, bad == 0 && guard_ok() && nonzero_outside == 0);
    }
    {
        /* Extreme poses are clamped and stay inside a small target. */
        static uint8_t small[64 * 48 + 2 * 256];
        uint8_t *dst = small + 256;
        fvr_pose_t pose;
        fvs_geom_t g;
        fvx_rect_t box;
        int i;
        int ok = 1;
        memset(small, 0xEE, sizeof(small));
        fvr_pose_neutral(&pose);
        pose.scale = 1.5f;
        pose.dx = 60.0f;
        pose.dy = -60.0f;
        pose.roll = 0.3f;
        fvs_shape_geom(4, &g);
        fvx_render(&g, &pose, &v, dst, 64, 48, 64, NULL, &box, &g_scratch, NULL);
        for (i = 0; i < 256; i++) {
            if (small[i] != 0xEE || small[256 + 64 * 48 + i] != 0xEE) {
                ok = 0;
            }
        }
        expect("a face bigger than the target is clipped with no OOB writes", ok && box.x1 <= 64 && box.y1 <= 48);
        expect("bad arguments are rejected", fvx_render(NULL, &pose, &v, dst, 64, 48, 64, NULL, &box, &g_scratch, NULL) == -1 &&
                                                fvx_render(&g, &pose, &v, dst, 64, 48, 32, NULL, &box, &g_scratch, NULL) == -1);
    }
}

static void test_dirty_box(void)
{
    static uint8_t fresh[W * H];
    fvr_pose_t a;
    fvr_pose_t b;
    fvs_geom_t ga;
    fvs_geom_t gb;
    fvx_view_t v = {1.25f, W / 2.0f, H / 2.0f};
    fvx_rect_t box_a;
    fvx_rect_t box_b;
    fvr_pose_neutral(&a);
    fvr_pose_neutral(&b);
    b.scale = 0.8f;
    b.dx = 30.0f;
    fvs_shape_geom(4, &ga);
    fvs_shape_geom(2, &gb);
    fvx_render(&ga, &a, &v, g_buf, W, H, W, NULL, &box_a, &g_scratch, NULL);
    fvx_render(&gb, &b, &v, g_buf, W, H, W, &box_a, &box_b, &g_scratch, NULL);
    fvx_render(&gb, &b, &v, fresh, W, H, W, NULL, &box_b, &g_scratch, NULL);
    expect("redraw over the last box equals a fresh render", memcmp(g_buf, fresh, W * H) == 0);
    {
        fvx_rect_t u = fvx_rect_union(box_a, box_b);
        fvx_rect_t empty = {0, 0, 0, 0};
        fvx_rect_t same = fvx_rect_union(empty, box_b);
        expect("dirty union covers both boxes",
               u.x0 <= box_b.x0 && u.x0 <= box_a.x0 && u.x1 >= box_a.x1 && u.y1 >= box_b.y1 &&
                   memcmp(&same, &box_b, sizeof(same)) == 0);
    }
}

/* Farthest body point from the panel centre under a pose, px, with the
 * rasterizer's body transform (squash anchored at the bottom, roll, offset). */
static float pose_reach(const fvs_geom_t *g, const fvr_pose_t *p, float fs)
{
    float bottom = 0.0f;
    float sc = fs * p->scale;
    float ox = g->cx * sc + p->dx * fs;
    float oy = g->cy * sc + p->dy * fs;
    float cr = cosf(p->roll);
    float sr = sinf(p->roll);
    float best = 0.0f;
    int i;
    for (i = 0; i < FVS_SAMPLES; i++) {
        float y = g->body[i] * sinf(6.28318530718f * (float)i / (float)FVS_SAMPLES);
        bottom = y > bottom ? y : bottom;
    }
    for (i = 0; i < FVS_SAMPLES; i++) {
        float th = 6.28318530718f * (float)i / (float)FVS_SAMPLES;
        float x1 = g->body[i] * cosf(th) * p->sx;
        float y1 = bottom + (g->body[i] * sinf(th) - bottom) * p->sy;
        float x = ox + (x1 * cr - y1 * sr) * sc;
        float y = oy + (x1 * sr + y1 * cr) * sc;
        float d = sqrtf(x * x + y * y);
        best = d > best ? d : best;
    }
    return best;
}

/* Farthest lit pixel (centre) from the panel centre in the last render. */
static float lit_reach(void)
{
    float best = 0.0f;
    int x;
    int y;
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            if (px(x, y) != 0) {
                float dx = (float)x + 0.5f - W / 2.0f;
                float dy = (float)y + 0.5f - H / 2.0f;
                float d = sqrtf(dx * dx + dy * dy);
                best = d > best ? d : best;
            }
        }
    }
    return best;
}

/* Panel fit (25 shapes). The 17 site shapes are scaled down where
 * needed (tools/face/gen_polar_shapes.py) so they keep the original 8
 * shapes' margin to the 720 px round glass at face scale 1.25:
 *   - rendered idle and listening frames of every shape stay inside 352 px;
 *   - rendered surprised and wake-pop frames reach no farther than the
 *     original shapes do in the same pose;
 *   - replaying the real rig (every mood pair, wake pops, full speech
 *     energy), no new shape reaches farther than the originals do in the
 *     same transition, nor farther than the originals' worst overall. */
static void test_panel_fit(void)
{
    static const float scales[] = {1.0f, 1.03f, 1.04f, FVR_POP_PEAK};
    static fvs_geom_t geo[FVS_SHAPE_COUNT];
    char name[200];
    float orig_lit[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float lit[FVS_SHAPE_COUNT][4];
    float worst_new = 0.0f;
    float worst_orig = 0.0f;
    float worst_excess = 0.0f;
    int s;
    int k;
    int a;
    int b;
    for (s = 0; s < FVS_SHAPE_COUNT; s++) {
        fvs_shape_geom(s, &geo[s]);
        for (k = 0; k < 4; k++) {
            fvr_pose_t pose;
            fvx_rect_t box;
            fvr_pose_neutral(&pose);
            pose.scale = scales[k];
            render(s, &pose, 1.25f, &box);
            lit[s][k] = lit_reach();
            if (s < 8 && lit[s][k] > orig_lit[k]) {
                orig_lit[k] = lit[s][k];
            }
        }
    }
    for (s = 0; s < FVS_SHAPE_COUNT; s++) {
        int ok = lit[s][0] <= 352.0f && lit[s][1] <= 352.0f && lit[s][2] <= orig_lit[2] + 0.75f &&
                 lit[s][3] <= orig_lit[3] + 0.75f;
        snprintf(name, sizeof(name),
                 "%s: rendered inside the round panel at 1.25x (idle %.1f, listening %.1f, surprised %.1f, "
                 "pop %.1f px; originals pop %.1f)",
                 fvs_shape_name(s), lit[s][0], lit[s][1], lit[s][2], lit[s][3], orig_lit[3]);
        expect(name, ok);
    }
    for (a = 0; a < FVR_MOOD_COUNT; a++) {
        for (b = 0; b < FVR_MOOD_COUNT; b++) {
            fvr_rig_t rig;
            float pm[FVS_SHAPE_COUNT];
            float lim = 0.0f;
            int t;
            memset(pm, 0, sizeof(pm));
            fvr_init(&rig, 1234u + (uint32_t)(a * FVR_MOOD_COUNT + b));
            fvr_set_mood(&rig, (fvr_mood_t)a);
            for (t = 0; t < 150; t++) {
                fvr_step(&rig, 10);
            }
            fvr_set_mood(&rig, (fvr_mood_t)b);
            fvr_pop(&rig);
            fvr_set_energy(&rig, 1.0f);
            for (t = 0; t < 500; t++) {
                fvr_pose_t pose;
                fvr_step(&rig, 10);
                fvr_pose(&rig, &pose);
                if (t == 250) {
                    fvr_pop(&rig);
                }
                for (s = 0; s < FVS_SHAPE_COUNT; s++) {
                    float d = pose_reach(&geo[s], &pose, 1.25f);
                    pm[s] = d > pm[s] ? d : pm[s];
                }
            }
            for (s = 0; s < 8; s++) {
                lim = pm[s] > lim ? pm[s] : lim;
            }
            worst_orig = lim > worst_orig ? lim : worst_orig;
            for (s = 8; s < FVS_SHAPE_COUNT; s++) {
                worst_new = pm[s] > worst_new ? pm[s] : worst_new;
                worst_excess = pm[s] - lim > worst_excess ? pm[s] - lim : worst_excess;
            }
        }
    }
    snprintf(name, sizeof(name),
             "rig replay: new shapes reach %.2f px at worst (originals %.2f), at most %.2f px past the originals "
             "in any mood transition",
             worst_new, worst_orig, worst_excess);
    expect(name, worst_new <= worst_orig + 0.05f && worst_excess <= 0.5f);
}

static void test_speed_and_footprint(void)
{
    char name[160];
    fvr_rig_t rig;
    fvr_pose_t pose;
    fvs_geom_t g;
    fvx_view_t v = {1.25f, W / 2.0f, H / 2.0f};
    fvx_rect_t prev = {0, 0, 0, 0};
    fvx_rect_t box;
    fvx_stats_t st;
    clock_t t0;
    double ms;
    int i;
    size_t total;
    fvr_init(&rig, 1);
    fvs_shape_geom(0, &g);
    t0 = clock();
    for (i = 0; i < 60; i++) {
        fvr_step(&rig, 33);
        fvr_pose(&rig, &pose);
        fvx_render(&g, &pose, &v, g_buf, W, H, W, i == 0 ? NULL : &prev, &box, &g_scratch, &st);
        prev = box;
    }
    ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC / 60.0;
    snprintf(name, sizeof(name), "host frame %.2f ms for %d px, %d edges: direct A8, 0 ms inflate (no zlib)",
             ms, st.pixels, st.edges);
    expect(name, ms < 33.0 && st.edges < FVX_MAX_POINTS && st.pixels > 100000);
    snprintf(name, sizeof(name), "scratch is %zu bytes for a 720 px strip of %d rows (caller-owned)",
             fvx_scratch_bytes(W, STRIP), STRIP);
    expect(name, fvx_scratch_bytes(W, STRIP) < 64 * 1024);
    total = face_vec_shape_footprint_bytes() + face_vec_rig_footprint_bytes() + face_vec_raster_footprint_bytes();
    snprintf(name, sizeof(name), "static footprint shape %zu + rig %zu + raster %zu = %zu bytes (< 100 KB)",
             face_vec_shape_footprint_bytes(), face_vec_rig_footprint_bytes(), face_vec_raster_footprint_bytes(), total);
    expect(name, total < 100u * 1024u);
}

static void test_blit(void)
{
    uint8_t a8[4] = {0, 128, 255, 64};
    uint16_t out[4];
    fvx_blit_a8_rgb565(a8, 4, 1, 4, out, 4, 0xF800, 0x001F);
    expect("RGB565 blit: 0 is background, 255 is the colour, 128 blends",
           out[0] == 0x001F && out[2] == 0xF800 && (out[1] >> 11) > 12 && (out[1] >> 11) < 20);
}

static void dump_idle(const char *path)
{
    FILE *f = fopen(path, "wb");
    fvr_pose_t pose;
    fvx_rect_t box;
    int s;
    if (f == NULL) {
        expect("open the idle dump", 0);
        return;
    }
    fvr_pose_neutral(&pose);
    for (s = 0; s < FVS_SHAPE_COUNT; s++) {
        render(s, &pose, 1.0f, &box);
        fwrite(g_buf, 1, W * H, f);
    }
    /* Then the round body through one Idle_B breath, every 4th frame at
     * 30 fps, for the timing diff against the A8 pack's idle_B. */
    for (s = 0; s < DUMP_BREATH_FRAMES; s++) {
        float ms = (float)(s * 4) * 1000.0f / 30.0f;
        fvr_pose_neutral(&pose);
        pose.scale = FVR_REST_SCALE * fvr_breath_scale(FVR_MOOD_IDLE, ms);
        render(0, &pose, 1.0f, &box);
        fwrite(g_buf, 1, W * H, f);
    }
    fclose(f);
    printf("wrote %d idle silhouettes and %d breath frames to %s\n", FVS_SHAPE_COUNT, DUMP_BREATH_FRAMES, path);
}

int main(int argc, char **argv)
{
    g_mem = malloc(W * H + 2 * GUARD);
    g_scratch_mem = malloc(fvx_scratch_bytes(W, STRIP));
    if (g_mem == NULL || g_scratch_mem == NULL) {
        return 2;
    }
    g_buf = g_mem + GUARD;
    fvx_scratch_bind(&g_scratch, g_scratch_mem, W, STRIP);
    guard_fill();
    test_brightness_and_edges();
    test_features();
    test_all_moods_no_oob();
    test_dirty_box();
    test_panel_fit();
    test_speed_and_footprint();
    test_blit();
    expect("guard bands around the A8 buffer are intact", guard_ok());
    if (argc > 1) {
        dump_idle(argv[1]);
    }
    free(g_mem);
    free(g_scratch_mem);
    if (g_fail) {
        fprintf(stderr, "%d face_vec_raster checks failed\n", g_fail);
        return 1;
    }
    printf("face_vec_raster: %d checks passed\n", g_ok);
    return 0;
}
