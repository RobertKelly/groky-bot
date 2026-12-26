/* Host test for face_vec_rig.c: moods, blink, breathing, wake pop, gaze,
 * speaking pulse, reduced motion and determinism.
 *
 *   gcc -Wall -Werror -I main tests/test_face_vec_rig.c main/face_vec_rig.c \
 *       -o /tmp/test_face_vec_rig -lm
 */
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "face_vec_rig.h"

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

static int near(float a, float b, float tol)
{
    return fabsf(a - b) <= tol;
}

static void run(fvr_rig_t *rig, int ms, int dt)
{
    int t;
    for (t = 0; t < ms; t += dt) {
        fvr_step(rig, dt);
    }
}

static void test_names(void)
{
    static const struct {
        const char *name;
        int mood;
    } cases[] = {
        {"idle", FVR_MOOD_IDLE}, {"IDLE", FVR_MOOD_IDLE}, {"idle_B", FVR_MOOD_IDLE},
        {"listening", FVR_MOOD_LISTENING}, {"thinking", FVR_MOOD_THINKING},
        {"thinking_loop", FVR_MOOD_THINKING}, {"working_b", FVR_MOOD_THINKING},
        {"speaking", FVR_MOOD_SPEAKING}, {"streaming_c", FVR_MOOD_SPEAKING},
        {"happy", FVR_MOOD_HAPPY}, {"done_b", FVR_MOOD_HAPPY}, {"finished", FVR_MOOD_HAPPY},
        {"sleepy", FVR_MOOD_SLEEPY}, {"expr_sleepy", FVR_MOOD_SLEEPY},
        {"blocked", FVR_MOOD_BLOCKED}, {"blocked_a", FVR_MOOD_BLOCKED}, {"error", FVR_MOOD_BLOCKED},
        {"surprised", FVR_MOOD_SURPRISED}, {"waking", FVR_MOOD_SURPRISED},
        {"expr_surprised", FVR_MOOD_SURPRISED}, {"teardrop/done_a", FVR_MOOD_HAPPY},
        {"nonsense", -1}, {"", -1},
    };
    size_t i;
    int all = 1;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (fvr_mood_from_name(cases[i].name) != cases[i].mood) {
            fprintf(stderr, "  %s -> %d\n", cases[i].name, fvr_mood_from_name(cases[i].name));
            all = 0;
        }
    }
    expect("mood names and pack sequence names map to moods", all && fvr_mood_from_name(NULL) == -1);
    for (i = 0; i < FVR_MOOD_COUNT; i++) {
        if (fvr_mood_from_name(fvr_mood_name((fvr_mood_t)i)) != (int)i) {
            all = 0;
        }
    }
    expect("every mood name round-trips", all);
}

/* Thousands of frames per mood, fixed and jittery dt: always valid. */
static void test_all_moods_valid(void)
{
    char name[128];
    int m;
    for (m = 0; m < FVR_MOOD_COUNT; m++) {
        fvr_rig_t rig;
        fvr_pose_t p;
        int frames = 0;
        int bad = 0;
        int i;
        uint32_t jitter = 12345u + (uint32_t)m;
        fvr_init(&rig, 1000u + (uint32_t)m);
        for (i = 0; i < 6000; i++) {
            int dt;
            jitter = jitter * 1103515245u + 12345u;
            dt = (i & 1) ? 33 : (int)(1 + (jitter >> 16) % 120);
            if (i % 997 == 0) {
                fvr_set_mood(&rig, (fvr_mood_t)m);
            }
            if (i % 1500 == 700) {
                fvr_pop(&rig);
            }
            if (i % 2000 == 1000) {
                fvr_set_reduced_motion(&rig, (i / 2000) % 2 == 0);
            }
            if (m == FVR_MOOD_SPEAKING && (i % 3) == 0) {
                fvr_set_energy(&rig, (float)((jitter >> 8) % 1000) / 999.0f);
            }
            fvr_step(&rig, dt);
            fvr_pose(&rig, &p);
            frames++;
            if (!fvr_pose_valid(&p)) {
                bad++;
            }
        }
        snprintf(name, sizeof(name), "%s: %d frames, zero NaN/Inf/out-of-bounds poses",
                 fvr_mood_name((fvr_mood_t)m), frames);
        expect(name, bad == 0);
    }
    {
        fvr_rig_t rig;
        fvr_pose_t p;
        int bad = 0;
        int i;
        fvr_init(&rig, 7);
        /* Every mood to every mood, mid-morph, at 30 fps. */
        for (i = 0; i < 64 * 20; i++) {
            if (i % 20 == 0) {
                fvr_set_mood(&rig, (fvr_mood_t)((i / 20) % FVR_MOOD_COUNT));
            }
            if (i % 7 == 0) {
                fvr_set_mood(&rig, (fvr_mood_t)((i / 7) % FVR_MOOD_COUNT));
            }
            fvr_step(&rig, 33);
            fvr_pose(&rig, &p);
            if (!fvr_pose_valid(&p)) {
                bad++;
            }
        }
        expect("mood changes mid-morph stay valid", bad == 0);
        fvr_step(&rig, 0);
        fvr_step(&rig, -50);
        fvr_step(&rig, 100000);
        fvr_set_mood(&rig, (fvr_mood_t)99);
        fvr_set_mood(&rig, (fvr_mood_t)-3);
        fvr_set_energy(&rig, 0.0f / 0.0f);
        fvr_pose(&rig, &p);
        expect("zero, negative and huge dt, bad moods and NaN energy stay valid", fvr_pose_valid(&p));
    }
    {
        fvr_rig_t rig;
        fvr_pose_t p;
        int bad = 0;
        int i;
        /* Two days at 30 fps in steps of 250 ms covers the uint32 clock well. */
        fvr_init(&rig, 99);
        rig.now_ms = 0xFFFFF000u; /* start just before the 49-day wrap */
        fvr_set_mood(&rig, FVR_MOOD_IDLE);
        for (i = 0; i < 40000; i++) {
            fvr_step(&rig, 250);
            fvr_pose(&rig, &p);
            if (!fvr_pose_valid(&p)) {
                bad++;
            }
        }
        expect("long run across the ms clock wrap stays valid", bad == 0);
    }
}

static void test_blink(void)
{
    fvr_rig_t rig;
    fvr_pose_t p;
    int first = -1;
    int closed_at = -1;
    int open_after = -1;
    int blinks = 0;
    int was = 0;
    float peak = 0.0f;
    int t;
    fvr_init(&rig, 42);
    for (t = 0; t < 60000; t++) {
        fvr_step(&rig, 1);
        fvr_pose(&rig, &p);
        if (p.blink > 0.0f && !was) {
            blinks++;
            if (first < 0) {
                first = t;
            }
        }
        if (first >= 0 && blinks == 1) {
            if (p.blink > peak) {
                peak = p.blink;
                closed_at = t - first;
            }
            if (p.blink == 0.0f && open_after < 0 && t > first) {
                open_after = t - first;
            }
        }
        was = p.blink > 0.0f;
    }
    expect("first blink after the 1.4-1.5 s settle", first >= 1400 && first <= 9100);
    expect("blink closes fully", peak > 0.98f);
    expect("blink peaks near 0.117 s", closed_at >= 105 && closed_at <= 130);
    expect("blink reopens by 0.26 s", open_after > 200 && open_after <= 262);
    expect("idle keeps blinking naturally (8..30 per minute)", blinks >= 8 && blinks <= 30);

    fvr_init(&rig, 42);
    fvr_set_mood(&rig, FVR_MOOD_THINKING);
    blinks = 0;
    for (t = 0; t < 20000; t += 10) {
        fvr_step(&rig, 10);
        fvr_pose(&rig, &p);
        blinks += p.blink > 0.0f;
    }
    /* Thinking is the idle face (Idle_B), so it blinks like idle. */
    expect("thinking blinks like idle", blinks >= 2 && blinks <= 200);
    fvr_init(&rig, 42);
    run(&rig, 2000, 10);
    fvr_blink(&rig);
    fvr_step(&rig, 117);
    fvr_pose(&rig, &p);
    expect("fvr_blink blinks on demand", p.blink > 0.95f);
}

static void test_breath_and_reduced(void)
{
    fvr_rig_t full;
    fvr_rig_t calm;
    fvr_pose_t p;
    float lo = 10.0f;
    float hi = 0.0f;
    float clo = 10.0f;
    float chi = 0.0f;
    float look_lo = 0.0f;
    float look_hi = 0.0f;
    float clook = 0.0f;
    int t;
    fvr_init(&full, 5);
    fvr_init(&calm, 5);
    fvr_set_reduced_motion(&calm, true);
    for (t = 0; t < 30000; t += 10) {
        fvr_step(&full, 10);
        fvr_step(&calm, 10);
        fvr_pose(&full, &p);
        lo = p.scale < lo ? p.scale : lo;
        hi = p.scale > hi ? p.scale : hi;
        look_lo = p.look_x < look_lo ? p.look_x : look_lo;
        look_hi = p.look_x > look_hi ? p.look_x : look_hi;
        if (!near(p.dx, p.look_x * 0.25f, 1e-4f)) {
            hi = 99.0f; /* parallax rule broken */
        }
        fvr_pose(&calm, &p);
        if (t > 1000) {
            clo = p.scale < clo ? p.scale : clo;
            chi = p.scale > chi ? p.scale : chi;
            clook = fabsf(p.look_x) > clook ? fabsf(p.look_x) : clook;
        }
    }
    expect("Idle_B breathing: rest 0.6/0.64, peak 1.0 (the silhouette)",
           near(lo, FVR_REST_SCALE, 0.002f) && near(hi, 1.0f, 0.003f));
    expect("breath curve peaks at 1.605 s and rests from 3.842 s",
           near(fvr_breath_scale(FVR_MOOD_IDLE, 1605.0f), 0.64f / 0.6f, 1e-3f) &&
               near(fvr_breath_scale(FVR_MOOD_IDLE, 3842.0f), 1.0f, 1e-4f) &&
               near(fvr_breath_scale(FVR_MOOD_IDLE, 0.0f), 1.0f, 1e-4f) &&
               near(fvr_breath_scale(FVR_MOOD_IDLE, 4000.0f + 1605.0f), 0.64f / 0.6f, 1e-3f) &&
               near(fvr_breath_scale(FVR_MOOD_THINKING, 1605.0f), fvr_breath_scale(FVR_MOOD_IDLE, 1605.0f), 1e-6f));
    expect("eye gaze wanders both ways in idle", look_lo < -2.0f && look_hi > 2.0f);
    expect("subtle parallax: body follows a quarter of the gaze", hi < 2.0f);
    expect("reduced motion damps the breath to a quarter",
           (chi - clo) > 0.0f && (chi - clo) < 0.3f * (hi - lo) + 1e-4f);
    expect("reduced motion damps the gaze", clook <= 14.0f * 0.25f + 0.01f);

    /* State cues survive reduced motion. */
    fvr_set_mood(&calm, FVR_MOOD_SLEEPY);
    run(&calm, 1000, 10);
    fvr_pose(&calm, &p);
    expect("reduced motion keeps sleepy half lids", near(p.lid_top[0], 0.58f, 0.01f) && near(p.lid_top[1], 0.58f, 0.01f));
    fvr_set_mood(&calm, FVR_MOOD_THINKING);
    fvr_set_working(&calm, true);
    fvr_pose(&calm, &p);
    expect("reduced motion: the dots are in at once, as on the site", near(p.dots, 1.0f, 1e-6f));
    {
        int steady = 1;
        for (t = 0; t < 1400; t += 10) {
            int k;
            fvr_step(&calm, 10);
            fvr_pose(&calm, &p);
            for (k = 0; k < FVR_DOTS; k++) {
                steady = steady && near(p.dot_alpha[k], 1.0f, 1e-6f) && near(p.dot_r[k], FVR_DOT_R_STEADY, 1e-4f) &&
                         near(p.dot_dy[k], 0.0f, 1e-6f);
            }
        }
        expect("reduced motion keeps the working dots, steady (site: no pulse, full opacity, no rise)",
               near(p.dots, 1.0f, 1e-4f) && steady && near(FVR_DOT_R_STEADY, 22.0f * 1.02f * 117.2f / 62.0f, 1e-3f));
    }
    fvr_set_working(&calm, false);
    fvr_pose(&calm, &p);
    expect("reduced motion: the dots go at once", near(p.dots, 0.0f, 1e-6f));
    /* Reduced motion eases in, it does not snap. */
    fvr_init(&full, 5);
    run(&full, 1000, 10);
    fvr_set_reduced_motion(&full, true);
    fvr_step(&full, 33);
    expect("reduced motion eases in over a few frames", full.motion > 0.8f && full.motion < 1.0f);
    run(&full, 2000, 33);
    expect("reduced motion settles at its share", near(full.motion, FVR_REDUCED_MOTION, 1e-3f));
}

static void test_pop(void)
{
    fvr_rig_t a;
    fvr_rig_t b;
    fvr_pose_t pa;
    fvr_pose_t pb;
    float peak = 0.0f;
    int peak_ms = -1;
    int t;
    float end_ratio = 0.0f;
    fvr_init(&a, 11);
    fvr_init(&b, 11);
    run(&a, 3000, 10);
    run(&b, 3000, 10);
    fvr_pop(&a);
    for (t = 1; t <= 200; t++) {
        float ratio;
        fvr_step(&a, 1);
        fvr_step(&b, 1);
        fvr_pose(&a, &pa);
        fvr_pose(&b, &pb);
        ratio = pa.scale / pb.scale;
        if (ratio > peak) {
            peak = ratio;
            peak_ms = t;
        }
        if (t == 160) {
            end_ratio = ratio;
        }
    }
    expect("wake pop peaks at 1.06", near(peak, 1.06f, 0.002f));
    expect("wake pop peaks near 80 ms", peak_ms >= 75 && peak_ms <= 85);
    expect("wake pop is back to 1.0 by 160 ms", near(end_ratio, 1.0f, 1e-4f));
    fvr_init(&a, 11);
    fvr_init(&b, 11);
    fvr_set_reduced_motion(&a, true);
    fvr_set_reduced_motion(&b, true);
    run(&a, 500, 10);
    run(&b, 500, 10);
    fvr_pop(&a);
    peak = 0.0f;
    for (t = 0; t < 200; t++) {
        fvr_step(&a, 1);
        fvr_step(&b, 1);
        fvr_pose(&a, &pa);
        fvr_pose(&b, &pb);
        peak = pa.scale / pb.scale > peak ? pa.scale / pb.scale : peak;
    }
    expect("reduced motion: no pop overshoot", near(peak, 1.0f, 1e-5f));
}

static void test_moods(void)
{
    fvr_rig_t rig;
    fvr_pose_t p;
    int t;

    /* Done_B squash keys, relative to the mood change. */
    fvr_init(&rig, 3);
    run(&rig, 4000, 10);
    fvr_set_mood(&rig, FVR_MOOD_HAPPY);
    run(&rig, 240, 1);
    fvr_pose(&rig, &p);
    expect("happy: Done_B squash (1.12, 0.88) at 0.24 s", near(p.sx, 1.12f, 0.003f) && near(p.sy, 0.88f, 0.003f));
    run(&rig, 220, 1);
    fvr_pose(&rig, &p);
    expect("happy: stretch (0.93, 1.09) at 0.46 s", near(p.sx, 0.93f, 0.003f) && near(p.sy, 1.09f, 0.003f));
    run(&rig, 460, 1);
    fvr_pose(&rig, &p);
    expect("happy: settles (1, 1) at 0.92 s with happy cheeks",
           near(p.sx, 1.0f, 1e-3f) && near(p.sy, 1.0f, 1e-3f) && p.lid_bottom[0] > 0.5f);
    run(&rig, FVR_HAPPY_MS, 10);
    expect("happy hands back to idle", fvr_mood(&rig) == FVR_MOOD_IDLE);

    /* Waking surprise for 1.6 s. */
    fvr_init(&rig, 3);
    fvr_set_mood(&rig, FVR_MOOD_SURPRISED);
    run(&rig, 400, 10);
    fvr_pose(&rig, &p);
    expect("surprised: wide eyes", p.eye_scale > 1.25f && p.eye_sy > 1.08f);
    run(&rig, 1300, 10);
    expect("surprised hands back to idle after 1.6 s", fvr_mood(&rig) == FVR_MOOD_IDLE);

    /* Listening: attentive, bigger eyes. */
    fvr_init(&rig, 3);
    fvr_set_mood(&rig, FVR_MOOD_LISTENING);
    run(&rig, 140, 10);
    fvr_pose(&rig, &p);
    expect("listening: expression morph is half way at 0.14 s", p.eye_scale > 1.01f && p.eye_scale < 1.07f);
    run(&rig, 200, 10);
    fvr_pose(&rig, &p);
    expect("listening: morph done by 0.28 s", near(p.eye_scale, 1.08f, 1e-3f));

    /* Working dots. Expected values come from the grok.com/product/bot
     * engine's own formulas (spring omega 14, Gaussian pulse 0.045, phase
     * 0.119, 1400 ms loop), worked out here independently of the rig. */
    fvr_init(&rig, 3);
    fvr_set_mood(&rig, FVR_MOOD_THINKING);
    fvr_pose(&rig, &p);
    expect("thinking alone shows no dots (working does)", near(p.dots, 0.0f, 1e-6f));
    fvr_set_working(&rig, true);
    {
        /* The site steps its spring (omega 14, damping 1) with semi-implicit
         * Euler at 1/120 s; replay that here, and check it stays close to
         * the exact curve 1 - (1 + w t) e^(-w t). */
        int ok = 1;
        int f;
        float x = 0.0f;
        float v = 0.0f;
        for (f = 1; f <= 30; f++) {
            int ms = 1000 / 30 + (f % 3 == 0 ? 1 : 0); /* 33, 33, 34 ms: 30 fps */
            int n = (int)ceilf((float)ms / 1000.0f * 120.0f - 1e-6f);
            float h = (float)ms / 1000.0f / (float)n;
            int j;
            float ts = (float)(f * 33 + f / 3) / 1000.0f;
            for (j = 0; j < n; j++) {
                v += (-28.0f * v - 196.0f * (x - 1.0f)) * h;
                x += v * h;
            }
            fvr_step(&rig, ms);
            fvr_pose(&rig, &p);
            ok = ok && near(p.dots, x > 1.0f ? 1.0f : x, 1e-4f) &&
                 near(p.dots, 1.0f - (1.0f + 14.0f * ts) * expf(-14.0f * ts), 0.04f);
        }
        expect("working: amount follows the site spring (omega 14, critically damped) at 30 fps", ok);
        expect("working: fully in by one second, never past 1", near(p.dots, 1.0f, 1e-3f) && p.dots <= 1.0f);
    }
    expect("working: eyes keep their idle look under the dots", near(p.eye_scale, 1.0f, 1e-3f));
    {
        float lo[FVR_DOTS] = {1.0f, 1.0f, 1.0f};
        float hi[FVR_DOTS] = {0.0f, 0.0f, 0.0f};
        int peak_at[FVR_DOTS] = {0, 0, 0};
        float rise = 0.0f;
        float rmax = 0.0f;
        float rmin = 99.0f;
        int k;
        /* One loop from its start: site phase 0.119, so the middle dot peaks
         * first at 300 ms, then right (767), then left (1233). */
        fvr_init(&rig, 3);
        fvr_set_working(&rig, true);
        run(&rig, 0, 1);
        for (t = 0; t < FVR_WORK_PERIOD_MS; t += 1) {
            fvr_step(&rig, 1);
            fvr_pose(&rig, &p);
            for (k = 0; k < FVR_DOTS; k++) {
                if (p.dot_alpha[k] > hi[k]) {
                    hi[k] = p.dot_alpha[k];
                    peak_at[k] = t + 1;
                }
                lo[k] = p.dot_alpha[k] < lo[k] ? p.dot_alpha[k] : lo[k];
                if (t > 1000) {
                    rise = p.dot_dy[k] < rise ? p.dot_dy[k] : rise;
                }
                rmax = p.dot_r[k] > rmax ? p.dot_r[k] : rmax;
                rmin = p.dot_r[k] < rmin ? p.dot_r[k] : rmin;
            }
        }
        expect("working: opacity 0.5 .. 1 on every dot (site tone)",
               lo[0] < 0.51f && lo[1] < 0.51f && lo[2] < 0.51f && lo[0] >= 0.5f && near(hi[0], 1.0f, 2e-3f) &&
                   near(hi[1], 1.0f, 2e-3f) && near(hi[2], 1.0f, 2e-3f));
        expect("working: peaks middle (300 ms), right (767), left (1233)",
               abs(peak_at[1] - 300) <= 2 && abs(peak_at[2] - 767) <= 2 && abs(peak_at[0] - 1233) <= 2);
        expect("working: radius 22 * 1.02 * (0.84 .. 1.06) site units and a 9 unit rise at the peak",
               near(rmin, 22.0f * 1.02f * 0.84f * 117.2f / 62.0f, 0.1f) &&
                   near(rmax, 22.0f * 1.02f * 1.06f * 117.2f / 62.0f, 0.05f) &&
                   near(rise, -9.0f * 117.2f / 62.0f, 0.05f));
        expect("working: the loop is 1400 ms", near(fvr_dot_pulse(1, 500.0f), fvr_dot_pulse(1, 1900.0f), 1e-5f));
        expect("working: pulse is the site Gaussian",
               near(fvr_dot_pulse(1, 300.0f), 1.0f, 1e-4f) &&
                   near(fvr_dot_pulse(0, 0.0f), expf(-(0.119f * 0.119f) / 0.045f), 1e-4f) &&
                   near(fvr_dot_pulse(2, 0.0f), expf(-(0.45233f * 0.45233f) / 0.045f), 1e-3f));
        /* The earlier 30 fps renders of the site (git 67ce36d^) agree: 5 and
         * 10 frames off a peak the alpha read 221 and 164 of 128..255. */
        expect("working: pulse agrees with the site's 30 fps renders",
               near(fvr_dot_pulse(1, 300.0f + 5000.0f / 30.0f), (221.0f - 128.0f) / 127.0f, 0.01f) &&
                   near(fvr_dot_pulse(1, 300.0f + 10000.0f / 30.0f), (164.0f - 128.0f) / 127.0f, 0.01f));
    }
    {
        /* Site reveal: easeOutCubic size/opacity, easeOutBack spread, the
         * right dot 12% behind. */
        float smax = 0.0f;
        float am;
        for (am = 0.0f; am <= 1.0f; am += 0.001f) {
            float sp = fvr_dot_spread(0, am);
            smax = sp > smax ? sp : smax;
        }
        expect("working: reveal ends at full size and place", near(fvr_dot_reveal(0, 1.0f), 1.0f, 1e-6f) &&
                                                                    near(fvr_dot_reveal(2, 1.0f), 1.0f, 1e-6f) &&
                                                                    near(fvr_dot_spread(2, 1.0f), 1.0f, 1e-6f));
        expect("working: reveal starts from nothing at the centre",
               near(fvr_dot_reveal(0, 0.0f), 0.0f, 1e-6f) && near(fvr_dot_spread(0, 0.0f), 0.0f, 1e-5f));
        expect("working: right dot 12% behind the left",
               near(fvr_dot_reveal(2, 0.12f), 0.0f, 1e-6f) && fvr_dot_reveal(0, 0.12f) > 0.3f &&
                   near(fvr_dot_reveal(2, 0.56f), 1.0f - powf(0.5f, 3.0f), 1e-4f));
        expect("working: spread overshoots a little (easeOutBack)", smax > 1.09f && smax < 1.11f);
        expect("working: size eases out (easeOutCubic)", near(fvr_dot_reveal(0, 0.5f), 0.875f, 1e-5f));
    }
    fvr_set_working(&rig, false);
    run(&rig, 100, 1);
    fvr_pose(&rig, &p);
    expect("working: dots go by the same spring (0.59 left at 100 ms)",
           near(p.dots, (1.0f + 1.4f) * expf(-1.4f), 0.02f));
    run(&rig, 900, 10);
    fvr_pose(&rig, &p);
    expect("working: dots gone after a second", near(p.dots, 0.0f, 1e-3f));
    fvr_init(&rig, 3);
    fvr_set_mood(&rig, FVR_MOOD_SPEAKING);
    fvr_set_working(&rig, true);
    run(&rig, 1000, 10);
    fvr_pose(&rig, &p);
    expect("working dots show over another mood (speaking while an answer is out)",
           near(p.dots, 1.0f, 1e-3f) && fvr_mood(&rig) == FVR_MOOD_SPEAKING);
    fvr_set_working(&rig, false);
    run(&rig, 150, 10);
    fvr_pose(&rig, &p);
    {
        float before = p.dots;
        fvr_set_working(&rig, true);
        fvr_step(&rig, 10);
        fvr_pose(&rig, &p);
        expect("working: a change mid-way carries on from what is on screen",
               before > 0.2f && before < 0.6f && fabsf(p.dots - before) < 0.05f);
    }

    /* Speaking: energy drives the pulse; silence falls back to a pulse. */
    fvr_init(&rig, 3);
    fvr_set_mood(&rig, FVR_MOOD_SPEAKING);
    run(&rig, 400, 10);
    {
        float loud = 0.0f;
        float quiet = 10.0f;
        float auto_lo = 10.0f;
        float auto_hi = 0.0f;
        for (t = 0; t < 300; t += 10) {
            fvr_set_energy(&rig, 1.0f);
            fvr_step(&rig, 10);
        }
        fvr_pose(&rig, &p);
        loud = p.sy;
        for (t = 0; t < 300; t += 10) {
            fvr_set_energy(&rig, 0.03f);
            fvr_step(&rig, 10);
        }
        fvr_pose(&rig, &p);
        quiet = p.sy;
        expect("speaking: a loud voice stretches the body more than a quiet one", loud > quiet + 0.02f);
        run(&rig, 1000, 10);
        for (t = 0; t < 3000; t += 10) {
            fvr_step(&rig, 10);
            fvr_pose(&rig, &p);
            auto_lo = p.sy < auto_lo ? p.sy : auto_lo;
            auto_hi = p.sy > auto_hi ? p.sy : auto_hi;
        }
        expect("speaking: without a level the body still pulses", auto_hi - auto_lo > 0.02f);
        expect("speaking: eyes squint slightly", p.lid_bottom[0] > 0.1f);
    }

    /* Sleepy and blocked. */
    fvr_init(&rig, 3);
    fvr_set_mood(&rig, FVR_MOOD_SLEEPY);
    run(&rig, 600, 10);
    fvr_pose(&rig, &p);
    expect("sleepy: half lids, smaller, looking down",
           near(p.lid_top[0], 0.58f, 0.01f) && p.scale < 1.0f && p.look_y > 2.0f);
    fvr_init(&rig, 3);
    fvr_set_mood(&rig, FVR_MOOD_BLOCKED);
    {
        float lo = 10.0f;
        int lo_ms = 0;
        for (t = 0; t < 2000; t++) {
            fvr_step(&rig, 1);
            fvr_pose(&rig, &p);
            if (p.scale < lo) {
                lo = p.scale;
                lo_ms = t;
            }
        }
        expect("blocked: Blocked_A dip to 0.5/0.6 of rest near 1.149 s",
               near(lo, FVR_REST_SCALE * 0.5f / 0.6f, 0.02f) && lo_ms > 1050 && lo_ms < 1250);
        expect("blocked: confused asymmetric lids and a tilt",
               p.lid_top[0] > p.lid_top[1] + 0.2f && p.roll < -0.02f);
    }
}

static void test_determinism(void)
{
    fvr_rig_t a;
    fvr_rig_t b;
    fvr_pose_t pa;
    fvr_pose_t pb;
    int same = 1;
    int i;
    fvr_init(&a, 2024);
    fvr_init(&b, 2024);
    for (i = 0; i < 5000; i++) {
        if (i % 600 == 0) {
            fvr_set_mood(&a, (fvr_mood_t)((i / 600) % FVR_MOOD_COUNT));
            fvr_set_mood(&b, (fvr_mood_t)((i / 600) % FVR_MOOD_COUNT));
        }
        fvr_step(&a, 33);
        fvr_step(&b, 33);
        fvr_pose(&a, &pa);
        fvr_pose(&b, &pb);
        if (memcmp(&pa, &pb, sizeof(pa)) != 0) {
            same = 0;
        }
    }
    expect("same seed and steps give identical poses", same);
}

int main(void)
{
    char name[96];
    test_names();
    test_all_moods_valid();
    test_blink();
    test_breath_and_reduced();
    test_pop();
    test_moods();
    test_determinism();
    snprintf(name, sizeof(name), "rig static tables are %zu bytes (< 100 KB)", face_vec_rig_footprint_bytes());
    expect(name, face_vec_rig_footprint_bytes() < 100u * 1024u);
    if (g_fail) {
        fprintf(stderr, "%d face_vec_rig checks failed\n", g_fail);
        return 1;
    }
    printf("face_vec_rig: %d checks passed\n", g_ok);
    return 0;
}
