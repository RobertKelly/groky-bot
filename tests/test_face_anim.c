#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "face_gesture.h"
#include "face_level.h"
#include "face_vec_raster.h"
#include "face_vec_rig.h"
#include "face_vec_shape.h"

#define W 720
#define H 720
#define STRIP 16

static int g_fail;
static int g_ok;
static uint8_t *g_buf;
static uint8_t *g_buf2;
static void *g_scratch_mem;
static fvx_scratch_t g_scratch;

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

static void run(fvr_rig_t *rig, int ms, int dt)
{
    int t;
    for (t = 0; t < ms; t += dt) {
        fvr_step(rig, dt);
    }
}

static void render_geom(const fvs_geom_t *g, const fvr_pose_t *pose, int eyes_only, uint8_t *dst, fvx_rect_t *box)
{
    fvx_view_t v = {1.25f, W / 2.0f, H / 2.0f, eyes_only};
    fvx_render(g, pose, &v, dst, W, H, W, NULL, box, &g_scratch, NULL);
}

static long count_where(const uint8_t *buf, int lo, int hi)
{
    long n = 0;
    int i;
    for (i = 0; i < W * H; i++) {
        n += buf[i] >= lo && buf[i] <= hi;
    }
    return n;
}

static long hole_area(const uint8_t *buf, const fvx_rect_t *box)
{
    long n = 0;
    int x;
    int y;
    for (y = box->y0 + 4; y < box->y1 - 4; y++) {
        int first = -1;
        int last = -1;
        for (x = box->x0; x < box->x1; x++) {
            if (buf[y * W + x] > 128) {
                first = first < 0 ? x : first;
                last = x;
            }
        }
        for (x = first; first >= 0 && x <= last; x++) {
            n += 255 - buf[y * W + x];
        }
    }
    return n / 255;
}

static void test_saccade_and_touch(void)
{
    fvr_rig_t rig;
    fvr_pose_t p;
    int t;
    int reached = -1;
    float yaw_peak = 0.0f;
    float pop_scale;
    float base_scale;
    expect("gaze shifts are crisp saccades (80..150 ms)", FVR_LOOK_MS >= 80 && FVR_LOOK_MS <= 150);
    fvr_init(&rig, 9);
    run(&rig, 2000, 10);
    fvr_pose(&rig, &p);
    base_scale = p.scale;
    fvr_touch(&rig, 1.0f, 0.0f);
    fvr_step(&rig, 80);
    fvr_pose(&rig, &p);
    pop_scale = p.scale;
    expect("touch blinks at once", p.blink > 0.3f);
    expect("touch pops the face", pop_scale > base_scale * 1.03f);
    for (t = 80; t < 1000; t += 5) {
        fvr_step(&rig, 5);
        fvr_pose(&rig, &p);
        if (reached < 0 && p.look_x > 13.0f) {
            reached = t;
        }
        yaw_peak = p.yaw > yaw_peak ? p.yaw : yaw_peak;
    }
    expect("touch on the right glances right within a saccade", reached >= 0 && reached <= FVR_LOOK_MS + 10);
    expect("touch on the right turns the head toward it", yaw_peak > 0.2f && yaw_peak < 0.8f);
    run(&rig, 3000, 10);
    fvr_pose(&rig, &p);
    expect("after a touch the glance settles back", fabsf(p.yaw) < 0.02f && fvr_pose_valid(&p));
    fvr_init(&rig, 9);
    fvr_touch(&rig, -1.0f, 1.0f);
    run(&rig, 300, 10);
    fvr_pose(&rig, &p);
    expect("touch low left glances down and left", p.look_x < -10.0f && p.look_y > 5.0f && p.yaw < -0.1f);
    fvr_init(&rig, 9);
    fvr_touch(&rig, 0.0f / 0.0f, 9.0f);
    run(&rig, 300, 10);
    fvr_pose(&rig, &p);
    expect("NaN or wild touch points stay valid", fvr_pose_valid(&p));
}

static void test_wake_and_done(void)
{
    fvr_rig_t rig;
    fvr_pose_t p;
    int t;
    int surprised_until = -1;
    float min_dy = 0.0f;
    fvr_init(&rig, 5);
    run(&rig, 2000, 10);
    fvr_flash_mood(&rig, FVR_MOOD_SURPRISED, FVR_WAKE_FLASH_MS, FVR_MOOD_LISTENING);
    expect("wake shows surprised at once", fvr_mood(&rig) == FVR_MOOD_SURPRISED && fvr_mood_transient(&rig));
    for (t = 0; t < 2500; t += 10) {
        fvr_step(&rig, 10);
        if (surprised_until < 0 && fvr_mood(&rig) != FVR_MOOD_SURPRISED) {
            surprised_until = t + 10;
        }
    }
    expect("wake surprise lasts 1.2 .. 1.6 s", surprised_until >= 1200 && surprised_until <= 1600);
    expect("wake surprise hands over to listening, not idle", fvr_mood(&rig) == FVR_MOOD_LISTENING &&
                                                                  !fvr_mood_transient(&rig));
    fvr_set_mood(&rig, FVR_MOOD_SPEAKING);
    run(&rig, 1000, 10);
    fvr_set_mood(&rig, FVR_MOOD_HAPPY);
    for (t = 0; t < 600; t += 10) {
        fvr_step(&rig, 10);
        fvr_pose(&rig, &p);
        min_dy = p.dy < min_dy ? p.dy : min_dy;
    }
    expect("reply done: the happy bounce hops up", min_dy < -5.0f && fvr_clip(&rig) == FVR_CLIP_HOP);
    run(&rig, FVR_HAPPY_MS, 10);
    expect("reply done: happy hands back to idle", fvr_mood(&rig) == FVR_MOOD_IDLE);
    fvr_set_mood(&rig, FVR_MOOD_SPEAKING);
    run(&rig, 500, 10);
    fvr_flash_mood(&rig, FVR_MOOD_HAPPY, FVR_DONE_FLASH_MS, FVR_MOOD_LISTENING);
    run(&rig, FVR_DONE_FLASH_MS - 50, 10);
    fvr_pose(&rig, &p);
    expect("follow-up done: happy cheeks first", fvr_mood(&rig) == FVR_MOOD_HAPPY && p.lid_bottom[0] > 0.4f);
    run(&rig, 100, 10);
    expect("follow-up done: then the listening face", fvr_mood(&rig) == FVR_MOOD_LISTENING);
    fvr_flash_mood(&rig, FVR_MOOD_SURPRISED, 1000, FVR_MOOD_LISTENING);
    fvr_set_mood(&rig, FVR_MOOD_THINKING);
    run(&rig, 2000, 10);
    expect("a real mood change cancels a pending flash", fvr_mood(&rig) == FVR_MOOD_THINKING);
}

static void test_idle_playlist(void)
{
    fvr_rig_t rig;
    fvr_pose_t p;
    int t;
    int bad = 0;
    int tilts = 0;
    int turns = 0;
    int spins = 0;
    int flips = 0;
    int doubles = 0;
    int blinks = 0;
    int last_blink = -100000;
    int was_blink = 0;
    int was_tilt = 0;
    int was_turn = 0;
    int was_spin = 0;
    int was_flip = 0;
    int first_action = -1;
    float max_look = 0.0f;
    uint32_t seed;
    for (seed = 1; seed <= 6; seed++) {
        fvr_init(&rig, seed * 7919u);
        last_blink = -100000;
        for (t = 0; t < 180000; t += 33) {
            int tilt;
            int turn;
            int spin;
            int flip;
            fvr_step(&rig, 33);
            fvr_pose(&rig, &p);
            bad += !fvr_pose_valid(&p);
            tilt = fabsf(p.roll) > 0.08f;
            turn = fabsf(p.yaw) > 0.3f && fabsf(p.yaw) < 1.0f;
            spin = fabsf(p.yaw) > 2.8f;
            flip = fabsf(p.pitch) > 2.8f;
            if ((tilt || turn || spin || flip) && first_action < 0) {
                first_action = t;
            }
            tilts += tilt && !was_tilt;
            turns += turn && !was_turn;
            spins += spin && !was_spin;
            flips += flip && !was_flip;
            was_tilt = tilt;
            was_turn = turn;
            was_spin = spin;
            was_flip = flip;
            if (p.blink > 0.0f && !was_blink) {
                blinks++;
                doubles += t - last_blink < 450;
                last_blink = t;
            }
            was_blink = p.blink > 0.0f;
            max_look = fabsf(p.look_x) > max_look ? fabsf(p.look_x) : max_look;
            if (!(p.dx == p.look_x * 0.25f || fabsf(p.dx - p.look_x * 0.25f) < 1e-4f)) {
                bad++;
            }
        }
    }
    printf("  idle playlist over 18 min: %d tilts, %d turns, %d spins, %d flips, %d double blinks, %d blinks\n",
           tilts, turns, spins, flips, doubles, blinks);
    expect("idle playlist poses are all valid and keep the gaze parallax", bad == 0);
    expect("idle playlist starts after the breath settles", first_action >= FVR_PLAY_SETTLE_MS);
    expect("idle playlist tilts the head", tilts >= 10);
    expect("idle playlist turns to look around", turns >= 10);
    expect("idle playlist spins now and then", spins >= 1);
    expect("idle playlist flips now and then", flips >= 1);
    expect("idle playlist double-blinks", doubles >= 5);
    expect("idle blinking stays natural (8..30 a minute)", blinks >= 8 * 18 && blinks <= 30 * 18);
    expect("idle look-arounds stay inside the wander", max_look <= 14.0f + 1e-3f);

    fvr_init(&rig, 42);
    fvr_set_reduced_motion(&rig, true);
    bad = 0;
    for (t = 0; t < 120000; t += 33) {
        fvr_step(&rig, 33);
        fvr_pose(&rig, &p);
        if (t > 1000 && (fabsf(p.yaw) > 1e-6f || fabsf(p.pitch) > 1e-6f || fabsf(p.roll) > 0.05f)) {
            bad++;
        }
    }
    expect("reduced motion: idle never turns, spins or flips, and barely tilts", bad == 0);
    fvr_play(&rig, FVR_CLIP_SPIN, 1.0f);
    expect("reduced motion refuses a spin", fvr_clip(&rig) != FVR_CLIP_SPIN);
}

static void test_spin_flip(void)
{
    fvr_rig_t rig;
    fvr_pose_t p;
    int t;
    float max_yaw = 0.0f;
    float max_pitch = 0.0f;
    float prev = 0.0f;
    float worst_step = 0.0f;
    int bad = 0;
    fvr_init(&rig, 3);
    run(&rig, 500, 10);
    fvr_play(&rig, FVR_CLIP_SPIN, 1.0f);
    for (t = 0; t < 2000; t += 10) {
        float d;
        fvr_step(&rig, 10);
        fvr_pose(&rig, &p);
        bad += !fvr_pose_valid(&p);
        max_yaw = fabsf(p.yaw) > max_yaw ? fabsf(p.yaw) : max_yaw;
        d = fabsf(p.yaw - prev);
        d = d > 3.14159f ? 6.28318f - d : d;
        worst_step = d > worst_step ? d : worst_step;
        prev = p.yaw;
    }
    expect("spin goes all the way round", max_yaw > 3.0f && bad == 0);
    expect("spin is smooth (< 0.25 rad per 10 ms)", worst_step < 0.25f);
    expect("spin lands facing front with no unwind", fabsf(p.yaw) < 0.01f && fvr_clip(&rig) == FVR_CLIP_NONE);
    fvr_play(&rig, FVR_CLIP_FLIP, -1.0f);
    for (t = 0; t < 2000; t += 10) {
        fvr_step(&rig, 10);
        fvr_pose(&rig, &p);
        bad += !fvr_pose_valid(&p);
        max_pitch = fabsf(p.pitch) > max_pitch ? fabsf(p.pitch) : max_pitch;
    }
    expect("flip goes all the way over", max_pitch > 3.0f && bad == 0 && fabsf(p.pitch) < 0.01f);
    fvr_play(&rig, FVR_CLIP_SPIN, 1.0f);
    run(&rig, 500, 10);
    fvr_set_mood(&rig, FVR_MOOD_THINKING);
    for (t = 0; t < 1500; t += 10) {
        fvr_step(&rig, 10);
        fvr_pose(&rig, &p);
        bad += !fvr_pose_valid(&p);
    }
    expect("a mood change mid-spin takes the short way home", bad == 0 && fabsf(p.yaw) < 0.4f);
}

static void test_clips(void)
{
    fvr_key_t k;
    int c;
    int ok = 1;
    for (c = 1; c < FVR_CLIP_COUNT; c++) {
        int len = fvr_clip_length_ms((fvr_clip_t)c);
        fvr_clip_sample((fvr_clip_t)c, 0.0f, &k);
        ok = ok && len > 0 && len <= 2500 && k.yaw == 0.0f && k.pitch == 0.0f && k.roll == 0.0f && k.lift == 0.0f;
        ok = ok && fvr_clip_from_name(fvr_clip_name((fvr_clip_t)c)) == c;
        fvr_clip_sample((fvr_clip_t)c, (float)len + 500.0f, &k);
        if (!fvr_clip_holds((fvr_clip_t)c)) {
            ok = ok && fmodf(fabsf(k.yaw), 360.0f) < 1e-3f && fmodf(fabsf(k.pitch), 360.0f) < 1e-3f &&
                 k.roll == 0.0f && k.lift == 0.0f;
        }
    }
    expect("every clip starts and ends at rest (holds keep their pose) and its name round-trips", ok);
    expect("clip names are unknown to the mood map", fvr_mood_from_name("spin") < 0 && fvr_mood_from_name("flip") < 0 &&
                                                         fvr_clip_from_name("idle") < 0 && fvr_clip_from_name(NULL) < 0);
    expect("listening leans and thinking ponders, both held",
           fvr_clip_holds(FVR_CLIP_LEAN) && fvr_clip_holds(FVR_CLIP_PONDER) && !fvr_clip_holds(FVR_CLIP_SPIN));
    expect("clip tables stay tiny", face_vec_rig_footprint_bytes() < 8u * 1024u);
}

static void test_thinking_listening(void)
{
    fvr_rig_t rig;
    fvr_pose_t idle;
    fvr_pose_t p;
    fvr_pose_t base;
    int t;
    float lo_x = 99.0f;
    float hi_x = -99.0f;
    int darts = 0;
    int moving = 0;
    float last = 0.0f;
    fvr_init(&rig, 11);
    run(&rig, 1200, 10);
    fvr_pose(&rig, &idle);
    fvr_set_mood(&rig, FVR_MOOD_THINKING);
    run(&rig, 1000, 10);
    fvr_pose(&rig, &p);
    expect("thinking has its own pose: eyes up and to the side",
           p.look_y < -4.0f && fabsf(p.look_x) > 2.0f && p.lid_top[0] > 0.1f && p.lid_top[0] > p.lid_top[1]);
    expect("thinking tilts and turns the head a little", p.pitch < -0.08f && fabsf(p.yaw) > 0.1f && fabsf(p.roll) > 0.02f);
    expect("thinking keeps the eye size", fabsf(p.eye_scale - 1.0f) < 1e-3f);
    for (t = 0; t < 10000; t += 10) {
        fvr_step(&rig, 10);
        fvr_pose(&rig, &p);
        lo_x = p.look_x < lo_x ? p.look_x : lo_x;
        hi_x = p.look_x > hi_x ? p.look_x : hi_x;
        darts += fabsf(p.look_x - last) > 0.05f && !moving;
        moving = fabsf(p.look_x - last) > 0.05f;
        last = p.look_x;
    }
    expect("thinking darts the gaze around", hi_x - lo_x > 3.0f && darts >= 6);

    fvr_init(&rig, 11);
    fvr_set_mood(&rig, FVR_MOOD_LISTENING);
    run(&rig, 1000, 10);
    fvr_pose(&rig, &base);
    for (t = 0; t < 300; t += 10) {
        fvr_set_listen_level(&rig, 1.0f);
        fvr_step(&rig, 10);
    }
    fvr_pose(&rig, &p);
    expect("a loud voice widens the listening eyes", p.eye_scale > base.eye_scale * 1.06f && p.eye_sy > base.eye_sy);
    expect("a loud voice lifts the body", p.dy < base.dy - 4.0f && fvr_pose_valid(&p));
    run(&rig, 1500, 10);
    fvr_pose(&rig, &p);
    expect("a stale level falls back to the plain listening face", fabsf(p.eye_scale - base.eye_scale) < 1e-3f);
    fvr_set_listen_level(&rig, 0.0f / 0.0f);
    fvr_step(&rig, 10);
    fvr_pose(&rig, &p);
    expect("a NaN level stays valid", fvr_pose_valid(&p));
    fvr_set_attentive(&rig, true);
    run(&rig, 600, 10);
    fvr_pose(&rig, &p);
    expect("follow-up listening looks attentive (wider eyes, curious tilt)",
           p.eye_scale > base.eye_scale + 0.03f && p.roll > base.roll + 0.03f && fvr_pose_valid(&p));
    fvr_set_attentive(&rig, false);
    run(&rig, 1500, 10);
    fvr_pose(&rig, &p);
    expect("attentive eases back out", fabsf(p.eye_scale - base.eye_scale) < 1e-3f);
    fvr_set_attentive(&rig, true);
    fvr_set_mood(&rig, FVR_MOOD_IDLE);
    run(&rig, 1500, 10);
    fvr_pose(&rig, &p);
    expect("attentive only shows while listening", fabsf(p.eye_scale - 1.0f) < 1e-3f);
}

static void test_projection(void)
{
    fvx_eye_proj_t a;
    fvx_eye_proj_t b;
    fvx_eye_proj_t c;
    fvs_geom_t g;
    float r;
    fvs_shape_geom(0, &g);
    r = fvx_sphere_radius(&g);
    expect("sphere radius follows the body", r > 150.0f && r < 300.0f);
    fvx_project_eye(-80.0f, 0.0f, r, 0.0f, 0.0f, &a);
    expect("no turn: the eye stays put, unsquashed and visible",
           fabsf(a.cx + 80.0f) < 1e-3f && fabsf(a.cy) < 1e-3f && a.squash < 1e-4f && a.vis > 0.999f);
    fvx_project_eye(80.0f, 0.0f, r, 0.7f, 0.0f, &a);
    fvx_project_eye(-80.0f, 0.0f, r, 0.7f, 0.0f, &b);
    expect("a yaw moves both eyes toward the turn", a.cx > 80.0f && b.cx > -80.0f);
    expect("the eye turning toward the edge foreshortens more", a.squash > b.squash + 0.1f);
    fvx_project_eye(80.0f, 0.0f, r, 3.14159f, 0.0f, &c);
    expect("an eye behind the head is hidden", c.vis < 1e-3f);
    fvx_project_eye(0.0f, -60.0f, r, 0.0f, 0.6f, &c);
    expect("a pitch moves the eyes down", c.cy > -60.0f);
}

static void test_raster_3d(void)
{
    fvs_geom_t g;
    fvr_pose_t p;
    fvx_rect_t b0;
    fvx_rect_t b1;
    long holes0;
    long holes1;
    long diff = 0;
    int i;
    int ok = 1;
    long prev_area = -1;
    long worst_jump = 0;
    fvs_shape_geom(0, &g);
    fvr_pose_neutral(&p);
    render_geom(&g, &p, 0, g_buf, &b0);
    p.yaw = 1e-6f;
    render_geom(&g, &p, 0, g_buf2, &b1);
    for (i = 0; i < W * H; i++) {
        int d = abs((int)g_buf[i] - (int)g_buf2[i]);
        diff = d > diff ? d : diff;
    }
    expect("a tiny yaw renders the same face (continuous 3D path)", diff <= 2);
    holes0 = hole_area(g_buf, &b0);
    p.yaw = 0.9f;
    render_geom(&g, &p, 0, g_buf2, &b1);
    holes1 = hole_area(g_buf2, &b1);
    expect("a head turn narrows the body", (b1.x1 - b1.x0) < (b0.x1 - b0.x0) - 10);
    expect("a head turn foreshortens the eyes", holes1 < holes0 * 9 / 10 && holes1 > holes0 / 5);
    p.yaw = 3.14159f;
    render_geom(&g, &p, 0, g_buf2, &b1);
    expect("facing away, both eyes are hidden", hole_area(g_buf2, &b1) < holes0 / 40);
    for (i = 0; i <= 72; i++) {
        long area;
        p.yaw = -3.14159f + 6.28318f * (float)i / 72.0f;
        render_geom(&g, &p, 0, g_buf2, &b1);
        area = hole_area(g_buf2, &b1);
        if (prev_area >= 0) {
            long j = labs(area - prev_area);
            worst_jump = j > worst_jump ? j : worst_jump;
        }
        prev_area = area;
        ok = ok && b1.x1 <= W && b1.y1 <= H;
    }
    expect("a full spin occludes the eyes smoothly (no pops between 5 degree steps)",
           ok && worst_jump < holes0 / 4);
    p.yaw = 0.0f;
    p.pitch = 3.14159f;
    render_geom(&g, &p, 0, g_buf2, &b1);
    expect("flipped over, both eyes are hidden", hole_area(g_buf2, &b1) < holes0 / 40);
}

static void test_eyes_only(void)
{
    fvs_geom_t g;
    fvs_geom_t full;
    fvr_pose_t p;
    fvx_rect_t box;
    fvx_rect_t bb;
    fvs_morph_t m;
    long lit;
    long holes;
    int ok;
    fvs_shape_geom(0, &g);
    fvr_pose_neutral(&p);
    render_geom(&g, &p, 0, g_buf, &bb);
    holes = hole_area(g_buf, &bb);
    render_geom(&g, &p, 1, g_buf2, &box);
    lit = count_where(g_buf2, 128, 255);
    expect("eyes only: no body silhouette", g_buf2[(H / 2 + 150) * W + W / 2] == 0 && g_buf2[0] == 0);
    expect("eyes only: the eyes are lit where the holes were", labs(lit - holes) < holes / 20);
    expect("eyes only: the dirty box is just the eyes",
           (long)(box.x1 - box.x0) * (box.y1 - box.y0) < (long)(bb.x1 - bb.x0) * (bb.y1 - bb.y0) / 3);
    fvs_full_geom(&full);
    render_geom(&full, &p, 0, g_buf, &box);
    ok = g_buf[(H / 2) * W + 20] == 255 && g_buf[20 * W + W / 2] == 255 && g_buf[(H - 21) * W + W / 2] == 255 &&
         box.x0 == 0 && box.y0 == 0 && box.x1 == W && box.y1 == H;
    expect("full screen body covers the whole glass", ok);
    p.scale = FVR_REST_SCALE * 0.5f / 0.6f * 0.95f;
    p.dx = 10.0f;
    p.dy = -30.0f;
    p.roll = 0.29f;
    p.sx = 0.88f;
    p.sy = 1.12f;
    p.blink = 1.0f;
    render_geom(&full, &p, 0, g_buf, &box);
    {
        int x;
        int y;
        int gaps = 0;
        for (y = 0; y < H; y += 7) {
            for (x = 0; x < W; x += 7) {
                float dx = (float)x - W / 2.0f;
                float dy = (float)y - H / 2.0f;
                if (dx * dx + dy * dy < 360.0f * 360.0f && g_buf[y * W + x] == 0) {
                    gaps += 1;
                }
            }
        }
        expect("full screen body still covers the glass at the smallest, most offset pose", gaps == 0);
    }
    fvr_pose_neutral(&p);
    render_geom(&full, &p, 0, g_buf, &bb);
    holes = hole_area(g_buf, &bb);
    render_geom(&full, &p, 1, g_buf2, &box);
    lit = count_where(g_buf2, 128, 255);
    expect("full screen eyes are bigger than the round face's", lit > count_where(g_buf2, 0, 0) / 40);
    expect("full screen: switching to eyes only keeps the same eyes", labs(lit - holes) < holes / 20);
    p.yaw = 2.0f;
    render_geom(&full, &p, 1, g_buf2, &box);
    expect("full screen eyes turn with the head", box.x1 <= W && box.x0 >= 0 && fvr_pose_valid(&p));
    fvs_morph_init(&m, 3);
    fvs_morph_start(&m, FVS_SHAPE_FULL, FVS_MORPH_MS);
    expect("a swipe morphs into full screen", fvs_morph_active(&m) && fvs_morph_target(&m) == FVS_SHAPE_FULL &&
                                                 fvs_is_full(FVS_SHAPE_FULL) && !fvs_is_full(0));
    fvs_morph_step(&m, FVS_MORPH_MS);
    fvs_morph_geom(&m, &g);
    expect("the morph lands on the full screen geometry", !fvs_morph_active(&m) && memcmp(&g, &full, sizeof(g)) == 0);
    fvs_morph_start(&m, 0, FVS_MORPH_MS);
    fvs_morph_step(&m, 1);
    fvs_morph_geom(&m, &g);
    expect("leaving full screen starts from the full body", g.body[0] > FVS_FULL_BODY_R * 0.99f);
    fvs_morph_jump(&m, FVS_SHAPE_FULL);
    expect("a jump to full screen is immediate", fvs_morph_target(&m) == FVS_SHAPE_FULL && !fvs_morph_active(&m));
    expect("full screen is not a canonical shape table", !fvs_shape_valid(FVS_SHAPE_FULL) &&
                                                             strcmp(fvs_shape_name(FVS_SHAPE_FULL), "round") == 0);
}

static int none_ok(int index, void *ctx)
{
    (void)ctx;
    return index >= 0 && index < FVS_SHAPE_COUNT;
}

static void test_gesture_fullscreen(void)
{
    face_look_t look;
    char color[16];
    char shape[16];
    int i;
    expect("full screen is right after the 25 bodies", FACE_SHAPE_FULLSCREEN == face_shape_canon_count() &&
                                                           FACE_SHAPE_FULLSCREEN == FVS_SHAPE_FULL);
    expect("full screen names", face_shape_index("fullscreen") == FACE_SHAPE_FULLSCREEN &&
                                    face_shape_index("full") == FACE_SHAPE_FULLSCREEN &&
                                    strcmp(face_shape_name(FACE_SHAPE_FULLSCREEN), "fullscreen") == 0 &&
                                    face_shape_is_fullscreen(FACE_SHAPE_FULLSCREEN) && !face_shape_is_fullscreen(0));
    face_look_init(&look, face_shape_canon_count());
    expect("full screen is off in a fresh look", look.fullscreen == 0);
    face_look_allow_fullscreen(&look, 1);
    look.shape = face_shape_index("star");
    expect("down from star enters full screen", face_look_apply(&look, FACE_SWIPE_DOWN, none_ok, NULL) ==
                                                    FACE_CHANGE_SHAPE &&
                                                    look.shape == FACE_SHAPE_FULLSCREEN);
    expect("down from full screen leaves to round",
           face_look_apply(&look, FACE_SWIPE_DOWN, none_ok, NULL) == FACE_CHANGE_SHAPE && look.shape == 0);
    expect("up from round enters full screen",
           face_look_apply(&look, FACE_SWIPE_UP, none_ok, NULL) == FACE_CHANGE_SHAPE && look.shape == FACE_SHAPE_FULLSCREEN);
    expect("up from full screen leaves to star", face_look_apply(&look, FACE_SWIPE_UP, none_ok, NULL) ==
                                                     FACE_CHANGE_SHAPE &&
                                                     look.shape == face_shape_index("star"));
    face_look_apply(&look, FACE_SWIPE_DOWN, none_ok, NULL);
    face_look_apply(&look, FACE_SWIPE_RIGHT, none_ok, NULL);
    expect("a colour swipe keeps full screen", look.shape == FACE_SHAPE_FULLSCREEN &&
                                                   strcmp(face_color_name(look.color), "brown") == 0);
    face_look_store(&look, color, sizeof(color), shape, sizeof(shape));
    face_look_init(&look, face_shape_canon_count());
    face_look_load(&look, color, shape);
    expect("full screen round-trips through the saved names", look.shape == FACE_SHAPE_FULLSCREEN &&
                                                                  strcmp(shape, "fullscreen") == 0);
    expect("a saved full screen without the option still swipes back to a body",
           face_look_apply(&look, FACE_SWIPE_DOWN, none_ok, NULL) == FACE_CHANGE_SHAPE && look.shape == 0);
    face_look_allow_fullscreen(&look, 1);
    for (i = 0; i < 2 * 26; i++) {
        if (face_look_apply(&look, FACE_SWIPE_DOWN, none_ok, NULL) != FACE_CHANGE_SHAPE) {
            break;
        }
    }
    expect("26 downs with full screen on visit everything and come back", i == 52 && look.shape == 0);
    face_look_init(&look, face_shape_canon_count());
    for (i = 0; i < 25; i++) {
        face_look_apply(&look, FACE_SWIPE_DOWN, none_ok, NULL);
    }
    expect("without the option the 25-body cycle is unchanged", look.shape == 0);
}

static void test_level(void)
{
    int16_t quiet[512];
    int16_t loud[512];
    int i;
    unsigned seq;
    int mono = 1;
    int last = -1;
    for (i = 0; i < 512; i++) {
        quiet[i] = (int16_t)((i & 1) ? 30 : -30);
        loud[i] = (int16_t)((i & 1) ? 6000 : -6000);
    }
    for (i = 0; i <= 4000; i += 10) {
        int v = face_level_from_mean(i);
        mono = mono && v >= last && v >= 0 && v <= 1000;
        last = v;
    }
    expect("mic level is monotonic, 0 at the floor and 1000 when loud",
           mono && face_level_from_mean(0) == 0 && face_level_from_mean(FACE_LEVEL_FLOOR) == 0 &&
               face_level_from_mean(FACE_LEVEL_FULL) == 1000 && face_level_from_mean(800) > 300);
    seq = face_level_mic_seq();
    face_level_mic_feed(quiet, 512);
    expect("a quiet room reads 0", face_level_mic_permille() == 0 && face_level_mic_seq() == seq + 1);
    face_level_mic_feed(loud, 512);
    expect("a loud voice reads full", face_level_mic_permille() == 1000);
    face_level_mic_feed(NULL, 512);
    face_level_mic_feed(loud, 0);
    expect("empty frames are ignored", face_level_mic_seq() == seq + 2);
}

int main(void)
{
    g_buf = malloc(W * H);
    g_buf2 = malloc(W * H);
    g_scratch_mem = malloc(fvx_scratch_bytes(W, STRIP));
    if (g_buf == NULL || g_buf2 == NULL || g_scratch_mem == NULL) {
        return 2;
    }
    fvx_scratch_bind(&g_scratch, g_scratch_mem, W, STRIP);
    test_saccade_and_touch();
    test_wake_and_done();
    test_idle_playlist();
    test_spin_flip();
    test_clips();
    test_thinking_listening();
    test_projection();
    test_raster_3d();
    test_eyes_only();
    test_gesture_fullscreen();
    test_level();
    free(g_buf);
    free(g_buf2);
    free(g_scratch_mem);
    if (g_fail) {
        fprintf(stderr, "%d face animation checks failed\n", g_fail);
        return 1;
    }
    printf("face_anim: %d checks passed\n", g_ok);
    return 0;
}
