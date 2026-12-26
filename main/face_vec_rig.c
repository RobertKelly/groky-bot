#include "face_vec_rig.h"

#include <math.h>
#include <string.h>

#define FVR_TWO_PI 6.28318530717958647692f
#define FVR_PI 3.14159265358979323846f
#define FVR_DEG (FVR_PI / 180.0f)

typedef struct {
    float amp;       /* breath scale amplitude */
    int period_ms;   /* breath period */
    int blink_min;   /* ms between blinks, 0 = no blinks */
    int blink_max;
    float wander_x;  /* gaze wander, px */
    float wander_y;
    int wander_min;  /* ms between looks */
    int wander_max;
} fvr_motion_t;

/* Expression targets per mood (eye_scale, eye_sy, lid_top[2],
 * lid_bottom[2], dots, look_x, look_y, scale, roll). */
static const fvr_expr_t k_expr[FVR_MOOD_COUNT] = {
    [FVR_MOOD_IDLE] = {1.00f, 1.00f, {0.00f, 0.00f}, {0.00f, 0.00f}, 0.0f, 0.0f, 0.0f, 1.00f, 0.00f},
    [FVR_MOOD_LISTENING] = {1.08f, 1.04f, {0.00f, 0.00f}, {0.00f, 0.00f}, 0.0f, 0.0f, -3.0f, 1.03f, 0.00f},
    /* Thinking is the idle face (Idle_B); working is a separate flag. */
    [FVR_MOOD_THINKING] = {1.00f, 1.00f, {0.16f, 0.08f}, {0.06f, 0.06f}, 0.0f, 7.0f, -8.0f, 1.00f, 0.00f},
    [FVR_MOOD_SPEAKING] = {1.00f, 0.96f, {0.00f, 0.00f}, {0.12f, 0.12f}, 0.0f, 0.0f, 0.0f, 1.00f, 0.00f},
    [FVR_MOOD_HAPPY] = {1.00f, 1.00f, {0.00f, 0.00f}, {0.58f, 0.58f}, 0.0f, 0.0f, -2.0f, 1.02f, 0.00f},
    [FVR_MOOD_SLEEPY] = {1.00f, 1.00f, {0.58f, 0.58f}, {0.10f, 0.10f}, 0.0f, 0.0f, 5.0f, 0.95f, 0.00f},
    [FVR_MOOD_BLOCKED] = {0.92f, 1.00f, {0.38f, 0.05f}, {0.00f, 0.18f}, 0.0f, 0.0f, 0.0f, 1.00f, -0.06f},
    [FVR_MOOD_SURPRISED] = {1.30f, 1.12f, {0.00f, 0.00f}, {0.00f, 0.00f}, 0.0f, 0.0f, -2.0f, 1.04f, 0.00f},
};

static const fvr_motion_t k_motion[FVR_MOOD_COUNT] = {
    [FVR_MOOD_IDLE] = {0.0667f, 4000, 2000, 6000, 14.0f, 8.0f, 2500, 6000},
    [FVR_MOOD_LISTENING] = {0.030f, 3000, 2500, 6000, 3.0f, 2.0f, 2500, 5000},
    [FVR_MOOD_THINKING] = {0.0667f, 4000, 2000, 6000, 5.0f, 3.0f, 600, 1500},
    [FVR_MOOD_SPEAKING] = {0.020f, 2600, 2500, 5500, 6.0f, 3.0f, 1800, 4000},
    [FVR_MOOD_HAPPY] = {0.040f, 4000, 2500, 6000, 6.0f, 3.0f, 2500, 5000},
    [FVR_MOOD_SLEEPY] = {0.040f, 6000, 3000, 7000, 0.0f, 0.0f, 0, 0},
    [FVR_MOOD_BLOCKED] = {0.020f, 4000, 1800, 4000, 16.0f, 4.0f, 1200, 2500},
    [FVR_MOOD_SURPRISED] = {0.030f, 4000, 3000, 7000, 0.0f, 0.0f, 0, 0},
};

static const char *const k_mood_names[FVR_MOOD_COUNT] = {
    "idle", "listening", "thinking", "speaking", "happy", "sleepy", "blocked", "surprised",
};

/* Done_B squash keys: time (s), sx, sy. */
static const float k_done_keys[][3] = {
    {0.00f, 1.00f, 1.00f}, {0.10f, 1.00f, 1.00f}, {0.24f, 1.12f, 0.88f},
    {0.46f, 0.93f, 1.09f}, {0.68f, 1.04f, 0.97f}, {0.92f, 1.00f, 1.00f},
};
#define DONE_KEYS ((int)(sizeof(k_done_keys) / sizeof(k_done_keys[0])))

static const fvr_key_t k_key_glance[] = {
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, {110.0f, 24.0f, -3.0f, 4.0f, 0.0f},
    {560.0f, 22.0f, -3.0f, 4.0f, 0.0f}, {820.0f, 0.0f, 0.0f, 0.0f, 0.0f},
};
static const fvr_key_t k_key_tilt[] = {
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, {300.0f, 7.0f, -4.0f, 10.0f, 0.0f},
    {1150.0f, 6.0f, -4.0f, 9.0f, 0.0f}, {1600.0f, 0.0f, 0.0f, 0.0f, 0.0f},
};
static const fvr_key_t k_key_turn[] = {
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, {240.0f, 40.0f, 2.0f, 3.0f, -2.0f}, {1300.0f, 36.0f, 2.0f, 3.0f, -2.0f},
    {1650.0f, -5.0f, 0.0f, -1.0f, 0.0f}, {2000.0f, 0.0f, 0.0f, 0.0f, 0.0f},
};
static const fvr_key_t k_key_spin[] = {
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, {170.0f, -16.0f, 0.0f, 0.0f, 3.0f}, {620.0f, 250.0f, 0.0f, 0.0f, -8.0f},
    {860.0f, 372.0f, 0.0f, 0.0f, -3.0f}, {1100.0f, 360.0f, 0.0f, 0.0f, 0.0f},
};
static const fvr_key_t k_key_flip[] = {
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, {170.0f, 0.0f, 14.0f, 0.0f, 4.0f}, {620.0f, 0.0f, -250.0f, 0.0f, -10.0f},
    {860.0f, 0.0f, -372.0f, 0.0f, -3.0f}, {1100.0f, 0.0f, -360.0f, 0.0f, 0.0f},
};
static const fvr_key_t k_key_lean[] = {
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, {200.0f, 0.0f, 8.0f, -3.0f, 0.0f}, {460.0f, 0.0f, 6.0f, -2.0f, 0.0f},
};
static const fvr_key_t k_key_ponder[] = {
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, {280.0f, 14.0f, -10.0f, -3.0f, 0.0f}, {640.0f, 11.0f, -8.0f, -2.5f, 0.0f},
};
static const fvr_key_t k_key_hop[] = {
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, {110.0f, 0.0f, 5.0f, 0.0f, 3.0f}, {290.0f, 0.0f, -4.0f, 0.0f, -9.0f},
    {450.0f, 0.0f, 2.0f, 0.0f, 1.0f}, {580.0f, 0.0f, -1.0f, 0.0f, -2.0f}, {720.0f, 0.0f, 0.0f, 0.0f, 0.0f},
};

typedef struct {
    const char *name;
    const fvr_key_t *keys;
    uint8_t count;
    uint8_t hold;
    uint8_t big;
} fvr_clip_def_t;

#define FVR_KEYS(k) (k), (uint8_t)(sizeof(k) / sizeof((k)[0]))

static const fvr_clip_def_t k_clips[FVR_CLIP_COUNT] = {
    [FVR_CLIP_NONE] = {"none", NULL, 0, 0, 0},
    [FVR_CLIP_GLANCE] = {"glance", FVR_KEYS(k_key_glance), 0, 0},
    [FVR_CLIP_TILT] = {"tilt", FVR_KEYS(k_key_tilt), 0, 0},
    [FVR_CLIP_TURN] = {"turn", FVR_KEYS(k_key_turn), 0, 1},
    [FVR_CLIP_SPIN] = {"spin", FVR_KEYS(k_key_spin), 0, 1},
    [FVR_CLIP_FLIP] = {"flip", FVR_KEYS(k_key_flip), 0, 1},
    [FVR_CLIP_LEAN] = {"lean", FVR_KEYS(k_key_lean), 1, 0},
    [FVR_CLIP_PONDER] = {"ponder", FVR_KEYS(k_key_ponder), 1, 0},
    [FVR_CLIP_HOP] = {"hop", FVR_KEYS(k_key_hop), 0, 0},
};

static float clampf(float v, float lo, float hi)
{
    if (!(v == v)) {
        return lo;
    }
    return v < lo ? lo : (v > hi ? hi : v);
}

static float lerpf(float a, float b, float t)
{
    return a + (b - a) * t;
}

static float bez(float u, float p1, float p2)
{
    float o = 1.0f - u;
    return 3.0f * o * o * u * p1 + 3.0f * o * u * u * p2 + u * u * u;
}

float fvr_cubic_bezier(float x1, float y1, float x2, float y2, float t)
{
    float u;
    float lo = 0.0f;
    float hi = 1.0f;
    int i;
    if (!(t == t) || t <= 0.0f) {
        return 0.0f;
    }
    if (t >= 1.0f) {
        return 1.0f;
    }
    /* x(u) is monotonic for x1, x2 in 0..1: Newton with a bisection guard. */
    u = t;
    for (i = 0; i < 12; i++) {
        float x = bez(u, x1, x2) - t;
        float o = 1.0f - u;
        float dx = 3.0f * o * o * x1 + 6.0f * o * u * (x2 - x1) + 3.0f * u * u * (1.0f - x2);
        if (x > -1e-6f && x < 1e-6f) {
            break;
        }
        if (x > 0.0f) {
            hi = u;
        } else {
            lo = u;
        }
        if (dx > 1e-5f) {
            float next = u - x / dx;
            u = (next > lo && next < hi) ? next : 0.5f * (lo + hi);
        } else {
            u = 0.5f * (lo + hi);
        }
    }
    return clampf(bez(u, y1, y2), 0.0f, 1.0f);
}

static float ease_std(float t)
{
    return fvr_cubic_bezier(0.42f, 0.0f, 0.58f, 1.0f, t);
}

static float ease_bridge(float t)
{
    return fvr_cubic_bezier(0.4f, 0.0f, 0.2f, 1.0f, t);
}

static uint32_t rng_next(fvr_rig_t *rig)
{
    /* xorshift32: deterministic for a seed, never 0. */
    uint32_t x = rig->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rig->rng = x;
    return x;
}

static int rng_range(fvr_rig_t *rig, int lo, int hi)
{
    if (hi <= lo) {
        return lo;
    }
    return lo + (int)(rng_next(rig) % (uint32_t)(hi - lo + 1));
}

static float rng_unit(fvr_rig_t *rig)
{
    /* -1 .. 1 */
    return (float)(int)(rng_next(rig) % 2001u) / 1000.0f - 1.0f;
}

static uint32_t since(const fvr_rig_t *rig, uint32_t at)
{
    return rig->now_ms - at; /* unsigned: survives the 49-day wrap */
}

static void schedule_blink(fvr_rig_t *rig, bool first)
{
    const fvr_motion_t *m = &k_motion[rig->mood];
    if (m->blink_min <= 0) {
        rig->blink_next = rig->now_ms + 1000u;
        return;
    }
    /* SPEC auto-blink: the first after 1.5 s or more of a pose. */
    int lo = first ? 1500 : m->blink_min;
    int hi = first ? (m->blink_max > 1500 ? m->blink_max : 1500) : m->blink_max;
    rig->blink_next = rig->now_ms + (uint32_t)rng_range(rig, lo, hi);
}

static void schedule_look(fvr_rig_t *rig)
{
    const fvr_motion_t *m = &k_motion[rig->mood];
    int lo = m->wander_min > 0 ? m->wander_min : 2000;
    int hi = m->wander_max > 0 ? m->wander_max : 4000;
    rig->look_next = rig->now_ms + (uint32_t)rng_range(rig, lo, hi);
}

static void look_now(const fvr_rig_t *rig, float *x, float *y)
{
    float t = clampf((float)since(rig, rig->look_start) / (float)FVR_LOOK_MS, 0.0f, 1.0f);
    float e = ease_std(t);
    *x = lerpf(rig->look_x0, rig->look_x1, e);
    *y = lerpf(rig->look_y0, rig->look_y1, e);
}

static void start_look(fvr_rig_t *rig, float x, float y)
{
    float cx;
    float cy;
    look_now(rig, &cx, &cy);
    rig->look_x0 = cx;
    rig->look_y0 = cy;
    rig->look_x1 = x;
    rig->look_y1 = y;
    rig->look_start = rig->now_ms;
}

/* Expression on screen now: the mood's target, morphed from the snapshot. */
static void expr_now(const fvr_rig_t *rig, fvr_expr_t *out)
{
    const fvr_expr_t *to = &k_expr[rig->mood];
    const fvr_expr_t *from = &rig->expr_from;
    uint32_t el = since(rig, rig->mood_at);
    float e = ease_std(clampf((float)el / (float)FVR_EXPR_MS, 0.0f, 1.0f));
    float l = ease_std(clampf((float)el / (float)FVR_LID_MS, 0.0f, 1.0f));
    float d = ease_bridge(clampf((float)el / (float)FVR_DOTS_MS, 0.0f, 1.0f));
    int i;
    out->eye_scale = lerpf(from->eye_scale, to->eye_scale, e);
    out->eye_sy = lerpf(from->eye_sy, to->eye_sy, e);
    for (i = 0; i < 2; i++) {
        out->lid_top[i] = lerpf(from->lid_top[i], to->lid_top[i], l);
        out->lid_bottom[i] = lerpf(from->lid_bottom[i], to->lid_bottom[i], l);
    }
    out->dots = lerpf(from->dots, to->dots, d);
    out->look_x = lerpf(from->look_x, to->look_x, e);
    out->look_y = lerpf(from->look_y, to->look_y, e);
    out->scale = lerpf(from->scale, to->scale, e);
    out->roll = lerpf(from->roll, to->roll, e);
}

void fvr_init(fvr_rig_t *rig, uint32_t seed)
{
    memset(rig, 0, sizeof(*rig));
    rig->rng = seed != 0 ? seed : 0x9E3779B9u;
    rig->mood = FVR_MOOD_IDLE;
    rig->prev_mood = FVR_MOOD_IDLE;
    rig->expr_from = k_expr[FVR_MOOD_IDLE];
    rig->motion = 1.0f;
    rig->flash_then = -1;
    schedule_blink(rig, true);
    schedule_look(rig);
    rig->play_next = rig->now_ms + FVR_PLAY_SETTLE_MS;
}

static float wrap_deg(float v)
{
    if (!(v == v) || v > 1e6f || v < -1e6f) {
        return 0.0f;
    }
    while (v > 180.0f) {
        v -= 360.0f;
    }
    while (v < -180.0f) {
        v += 360.0f;
    }
    return v;
}

static fvr_clip_t mood_clip(int mood)
{
    if (mood == FVR_MOOD_LISTENING) {
        return FVR_CLIP_LEAN;
    }
    if (mood == FVR_MOOD_THINKING) {
        return FVR_CLIP_PONDER;
    }
    if (mood == FVR_MOOD_HAPPY) {
        return FVR_CLIP_HOP;
    }
    return FVR_CLIP_NONE;
}

static void clip_begin(fvr_rig_t *rig, fvr_clip_t clip, float dir, uint32_t start)
{
    rig->sp_x[0] = wrap_deg(rig->sp_x[0]);
    rig->sp_x[1] = wrap_deg(rig->sp_x[1]);
    rig->clip = (int)clip;
    rig->clip_dir = dir;
    rig->clip_start = start;
}

static void clip_mood(fvr_rig_t *rig)
{
    fvr_clip_t c = mood_clip(rig->mood);
    float dir = (rng_next(rig) & 1u) != 0u ? 1.0f : -1.0f;
    clip_begin(rig, c, dir, rig->now_ms);
}

void fvr_set_mood(fvr_rig_t *rig, fvr_mood_t mood)
{
    fvr_expr_t now;
    if ((int)mood < 0 || mood >= FVR_MOOD_COUNT || (int)mood == rig->mood) {
        return;
    }
    expr_now(rig, &now);
    rig->expr_from = now;
    rig->prev_mood = rig->mood;
    rig->mood = (int)mood;
    rig->mood_at = rig->now_ms;
    rig->breath_ms = 0.0f;
    schedule_blink(rig, true);
    /* Gaze snaps toward the new mood's centre over the 0.5 s look ease. */
    start_look(rig, 0.0f, 0.0f);
    schedule_look(rig);
    rig->flash_then = -1;
    rig->look_burst = 0;
    rig->play_next = rig->now_ms + FVR_PLAY_SETTLE_MS + (uint32_t)rng_range(rig, 0, 1500);
    clip_mood(rig);
}

void fvr_flash_mood(fvr_rig_t *rig, fvr_mood_t mood, int hold_ms, fvr_mood_t then)
{
    if ((int)mood < 0 || mood >= FVR_MOOD_COUNT || (int)then < 0 || then >= FVR_MOOD_COUNT) {
        return;
    }
    fvr_set_mood(rig, mood);
    rig->flash_then = (int)then;
    rig->flash_ms = rig->now_ms + (uint32_t)(hold_ms > 0 ? hold_ms : 0);
}

bool fvr_mood_transient(const fvr_rig_t *rig)
{
    return rig->flash_then >= 0 || rig->mood == FVR_MOOD_HAPPY || rig->mood == FVR_MOOD_SURPRISED;
}

void fvr_play(fvr_rig_t *rig, fvr_clip_t clip, float dir)
{
    if ((int)clip < 0 || clip >= FVR_CLIP_COUNT) {
        return;
    }
    if (rig->reduced && k_clips[clip].big) {
        return;
    }
    if (!(dir == dir)) {
        dir = 1.0f;
    }
    clip_begin(rig, clip, clampf(dir, -1.0f, 1.0f), rig->now_ms);
}

fvr_clip_t fvr_clip(const fvr_rig_t *rig)
{
    return (fvr_clip_t)rig->clip;
}

int fvr_clip_length_ms(fvr_clip_t clip)
{
    if ((int)clip <= 0 || clip >= FVR_CLIP_COUNT || k_clips[clip].count == 0) {
        return 0;
    }
    return (int)k_clips[clip].keys[k_clips[clip].count - 1].t_ms;
}

bool fvr_clip_holds(fvr_clip_t clip)
{
    return (int)clip > 0 && clip < FVR_CLIP_COUNT && k_clips[clip].hold != 0;
}

void fvr_clip_sample(fvr_clip_t clip, float t_ms, fvr_key_t *out)
{
    const fvr_clip_def_t *d;
    int i;
    memset(out, 0, sizeof(*out));
    out->t_ms = t_ms;
    if ((int)clip <= 0 || clip >= FVR_CLIP_COUNT || k_clips[clip].count == 0 || !(t_ms == t_ms)) {
        return;
    }
    d = &k_clips[clip];
    if (t_ms >= d->keys[d->count - 1].t_ms) {
        *out = d->keys[d->count - 1];
        out->t_ms = t_ms;
        return;
    }
    for (i = 1; i < d->count; i++) {
        if (t_ms <= d->keys[i].t_ms) {
            const fvr_key_t *a = &d->keys[i - 1];
            const fvr_key_t *b = &d->keys[i];
            float span = b->t_ms - a->t_ms;
            float u = ease_std(span > 0.0f ? (t_ms - a->t_ms) / span : 1.0f);
            out->yaw = lerpf(a->yaw, b->yaw, u);
            out->pitch = lerpf(a->pitch, b->pitch, u);
            out->roll = lerpf(a->roll, b->roll, u);
            out->lift = lerpf(a->lift, b->lift, u);
            return;
        }
    }
}

const char *fvr_clip_name(fvr_clip_t clip)
{
    if ((int)clip < 0 || clip >= FVR_CLIP_COUNT) {
        return k_clips[FVR_CLIP_NONE].name;
    }
    return k_clips[clip].name;
}

int fvr_clip_from_name(const char *name)
{
    int i;
    if (name == NULL || name[0] == '\0') {
        return -1;
    }
    for (i = 1; i < FVR_CLIP_COUNT; i++) {
        if (strcmp(name, k_clips[i].name) == 0) {
            return i;
        }
    }
    return -1;
}

void fvr_set_listen_level(fvr_rig_t *rig, float level)
{
    rig->listen_in = clampf(level, 0.0f, 1.0f);
    rig->listen_at = rig->now_ms;
}

void fvr_set_attentive(fvr_rig_t *rig, bool on)
{
    rig->attentive = on;
}

void fvr_double_blink(fvr_rig_t *rig)
{
    rig->blink_double = true;
    fvr_blink(rig);
}

void fvr_touch(fvr_rig_t *rig, float nx, float ny)
{
    const fvr_motion_t *m = &k_motion[FVR_MOOD_IDLE];
    nx = (nx == nx) ? clampf(nx, -1.0f, 1.0f) : 0.0f;
    ny = (ny == ny) ? clampf(ny, -1.0f, 1.0f) : 0.0f;
    fvr_blink(rig);
    fvr_pop(rig);
    start_look(rig, nx * m->wander_x, ny * m->wander_y);
    rig->look_burst = 0;
    rig->look_next = rig->now_ms + 900u;
    if (fabsf(nx) > 0.15f) {
        fvr_play(rig, FVR_CLIP_GLANCE, nx);
    }
}

fvr_mood_t fvr_mood(const fvr_rig_t *rig)
{
    return (fvr_mood_t)rig->mood;
}

void fvr_set_reduced_motion(fvr_rig_t *rig, bool on)
{
    rig->reduced = on;
    if (on) {
        rig->popping = false;
    }
}

void fvr_set_energy(fvr_rig_t *rig, float level)
{
    rig->energy_in = clampf(level, 0.0f, 1.0f);
    rig->energy_at = rig->now_ms;
    rig->energy_seen = true;
}

void fvr_pop(fvr_rig_t *rig)
{
    if (rig->reduced) {
        return;
    }
    rig->popping = true;
    rig->pop_start = rig->now_ms;
}

void fvr_blink(fvr_rig_t *rig)
{
    if (rig->blinking) {
        return;
    }
    rig->blinking = true;
    rig->blink_start = rig->now_ms;
}

float fvr_work_amount(const fvr_rig_t *rig)
{
    return clampf(rig->work_x, 0.0f, 1.0f);
}

void fvr_set_working(fvr_rig_t *rig, bool on)
{
    if (rig->working == on) {
        return;
    }
    if (on && rig->work_x < 0.004f) {
        /* A fresh start restarts the loop clock, as the site does. */
        rig->dots_ms = 0.0f;
    }
    rig->working = on;
    if (rig->reduced) {
        rig->work_x = on ? 1.0f : 0.0f;
        rig->work_v = 0.0f;
    }
}

/* The site's spring step: semi-implicit Euler, damping ratio 1. */
static void work_spring(fvr_rig_t *rig, int dt_ms)
{
    float target = rig->working ? 1.0f : 0.0f;
    const float h = 1.0f / 120.0f;
    float dt = (float)dt_ms / 1000.0f;
    int n;
    int i;
    float step;
    if (rig->reduced) {
        rig->work_x = target;
        rig->work_v = 0.0f;
        return;
    }
    if (dt > 0.1f) {
        dt = 0.1f;
    }
    if (dt <= 0.0f) {
        return;
    }
    n = (int)ceilf(dt / h - 1e-6f);
    if (n < 1) {
        n = 1;
    }
    step = dt / (float)n;
    for (i = 0; i < n; i++) {
        rig->work_v += (-2.0f * FVR_WORK_OMEGA * rig->work_v -
                        FVR_WORK_OMEGA * FVR_WORK_OMEGA * (rig->work_x - target)) * step;
        rig->work_x += rig->work_v * step;
    }
    if (!(rig->work_x == rig->work_x) || !(rig->work_v == rig->work_v)) {
        rig->work_x = target;
        rig->work_v = 0.0f;
    }
}

float fvr_dot_pulse(int dot, float phase_ms)
{
    float ph;
    float l;
    float a;
    if (dot < 0 || dot >= FVR_DOTS || !(phase_ms == phase_ms)) {
        return 0.0f;
    }
    ph = phase_ms / (float)FVR_WORK_PERIOD_MS + FVR_WORK_PHASE;
    ph -= floorf(ph);
    l = fabsf(ph - (float)dot / 3.0f);
    a = l < 1.0f - l ? l : 1.0f - l;
    return expf(-(a * a) / FVR_WORK_SIGMA2);
}

static float dot_open(int dot, float amount)
{
    float lag = dot == 2 ? 0.12f : 0.0f;
    if (!(amount == amount)) {
        return 0.0f;
    }
    return clampf((amount - lag) / (1.0f - lag), 0.0f, 1.0f);
}

float fvr_dot_reveal(int dot, float amount)
{
    float t = 1.0f - dot_open(dot, amount);
    return 1.0f - t * t * t;
}

float fvr_dot_spread(int dot, float amount)
{
    float t = dot_open(dot, amount) - 1.0f;
    return 1.0f + 2.70158f * t * t * t + 1.70158f * t * t;
}

static float wrap_ms(float v, float period)
{
    if (period <= 0.0f || !(v == v)) {
        return 0.0f;
    }
    if (v >= period) {
        v = fmodf(v, period);
    }
    return v < 0.0f ? 0.0f : v;
}

static void clip_target(const fvr_rig_t *rig, float *out)
{
    fvr_key_t k;
    float dir = rig->clip_dir;
    fvr_clip_sample((fvr_clip_t)rig->clip, (float)since(rig, rig->clip_start), &k);
    if (rig->clip == FVR_CLIP_FLIP) {
        out[0] = 0.0f;
        out[1] = k.pitch * (dir < 0.0f ? -1.0f : 1.0f);
        out[2] = 0.0f;
    } else if (rig->clip == FVR_CLIP_SPIN) {
        out[0] = k.yaw * (dir < 0.0f ? -1.0f : 1.0f);
        out[1] = k.pitch;
        out[2] = 0.0f;
    } else {
        out[0] = k.yaw * dir;
        out[1] = k.pitch;
        out[2] = k.roll * dir;
    }
    out[3] = k.lift;
}

static void clip_step(fvr_rig_t *rig, int dt_ms)
{
    float target[FVR_CHANNELS];
    const float h = 1.0f / 120.0f;
    float dt = (float)dt_ms / 1000.0f;
    int n;
    int i;
    int c;
    float step;
    clip_target(rig, target);
    if (rig->clip != FVR_CLIP_NONE && !k_clips[rig->clip].hold &&
        since(rig, rig->clip_start) >= (uint32_t)fvr_clip_length_ms((fvr_clip_t)rig->clip)) {
        for (c = 0; c < 2; c++) {
            float turns = roundf(target[c] / 360.0f) * 360.0f;
            rig->sp_x[c] -= turns;
        }
        clip_begin(rig, mood_clip(rig->mood), rig->clip_dir, rig->now_ms - 100000u);
        if (rig->clip == FVR_CLIP_HOP) {
            rig->clip = FVR_CLIP_NONE;
        }
        clip_target(rig, target);
    }
    if (dt > 0.1f) {
        dt = 0.1f;
    }
    if (dt <= 0.0f) {
        return;
    }
    n = (int)ceilf(dt / h - 1e-6f);
    n = n < 1 ? 1 : n;
    step = dt / (float)n;
    for (c = 0; c < FVR_CHANNELS; c++) {
        float x = rig->sp_x[c];
        float v = rig->sp_v[c];
        if (x == target[c] && v == 0.0f) {
            continue;
        }
        for (i = 0; i < n; i++) {
            v += (-2.0f * FVR_SPRING_ZETA * FVR_SPRING_OMEGA * v -
                  FVR_SPRING_OMEGA * FVR_SPRING_OMEGA * (x - target[c])) * step;
            x += v * step;
        }
        if (!(x == x) || !(v == v) || x > 1e5f || x < -1e5f) {
            x = target[c];
            v = 0.0f;
        }
        if (fabsf(x - target[c]) < 1e-3f && fabsf(v) < 1e-2f) {
            x = target[c];
            v = 0.0f;
        }
        rig->sp_x[c] = x;
        rig->sp_v[c] = v;
    }
}

static void idle_play(fvr_rig_t *rig)
{
    int pick;
    int len = 0;
    float dir;
    if (rig->mood != FVR_MOOD_IDLE || rig->flash_then >= 0 || (int32_t)(rig->now_ms - rig->play_next) < 0) {
        return;
    }
    if (rig->clip != FVR_CLIP_NONE) {
        rig->play_next = rig->now_ms + 500u;
        return;
    }
    pick = rng_range(rig, 0, 99);
    dir = (rng_next(rig) & 1u) != 0u ? 1.0f : -1.0f;
    if (rig->reduced && pick >= 66) {
        pick = 0;
    }
    if (pick < 30) {
        rig->look_burst = 3;
        rig->look_next = rig->now_ms;
        len = 1500;
    } else if (pick < 48) {
        if (!rig->blinking && since(rig, rig->mood_at) >= 1400u) {
            fvr_double_blink(rig);
        }
        len = 600;
    } else if (pick < 66) {
        fvr_play(rig, FVR_CLIP_TILT, dir);
        len = fvr_clip_length_ms(FVR_CLIP_TILT);
    } else if (pick < 80) {
        fvr_play(rig, FVR_CLIP_GLANCE, dir);
        start_look(rig, dir * k_motion[FVR_MOOD_IDLE].wander_x * 0.7f, 0.0f);
        rig->look_next = rig->now_ms + 900u;
        len = fvr_clip_length_ms(FVR_CLIP_GLANCE);
    } else if (pick < 90) {
        fvr_play(rig, FVR_CLIP_TURN, dir);
        len = fvr_clip_length_ms(FVR_CLIP_TURN);
    } else if (pick < 95) {
        fvr_play(rig, FVR_CLIP_SPIN, dir);
        len = fvr_clip_length_ms(FVR_CLIP_SPIN);
    } else {
        fvr_play(rig, FVR_CLIP_FLIP, dir);
        len = fvr_clip_length_ms(FVR_CLIP_FLIP);
    }
    rig->play_next = rig->now_ms + (uint32_t)len + (uint32_t)k_motion[FVR_MOOD_IDLE].period_ms +
                     (uint32_t)rng_range(rig, 0, 2500);
}

void fvr_step(fvr_rig_t *rig, int dt_ms)
{
    const fvr_motion_t *m;
    float target;
    float k;
    if (dt_ms < 0) {
        dt_ms = 0;
    }
    if (dt_ms > 250) {
        dt_ms = 250;
    }
    rig->now_ms += (uint32_t)dt_ms;
    rig->frames++;
    m = &k_motion[rig->mood];

    /* Reduced motion eases in over about 300 ms instead of snapping. */
    target = rig->reduced ? FVR_REDUCED_MOTION : 1.0f;
    k = clampf((float)dt_ms / 300.0f, 0.0f, 1.0f);
    rig->motion += (target - rig->motion) * k;
    if (fabsf(target - rig->motion) < 1e-3f) {
        rig->motion = target;
    }

    rig->breath_ms = wrap_ms(rig->breath_ms + (float)dt_ms, (float)m->period_ms);
    rig->speak_ms = wrap_ms(rig->speak_ms + (float)dt_ms, 12700.0f);
    rig->dots_ms = wrap_ms(rig->dots_ms + (float)dt_ms, (float)FVR_WORK_PERIOD_MS);
    work_spring(rig, dt_ms);
    rig->sway_ms = wrap_ms(rig->sway_ms + (float)dt_ms, 5000.0f);

    /* Speech level: quick attack, slower release. */
    {
        float in = rig->energy_in;
        float rate = in > rig->energy ? (float)dt_ms / 60.0f : (float)dt_ms / 180.0f;
        rig->energy += (in - rig->energy) * clampf(rate, 0.0f, 1.0f);
        rig->energy = clampf(rig->energy, 0.0f, 1.0f);
    }

    /* Blink: scheduled, 0.26 s (0.52 s when sleepy). */
    if (rig->blinking) {
        uint32_t len = rig->mood == FVR_MOOD_SLEEPY ? 2u * FVR_BLINK_MS : FVR_BLINK_MS;
        if (since(rig, rig->blink_start) >= len) {
            rig->blinking = false;
            schedule_blink(rig, false);
            if (rig->blink_double) {
                rig->blink_double = false;
                rig->blink_next = rig->now_ms + 70u;
            }
        }
    } else if (m->blink_min > 0 && (int32_t)(rig->now_ms - rig->blink_next) >= 0 &&
               since(rig, rig->mood_at) >= 1400u) {
        rig->blinking = true;
        rig->blink_start = rig->now_ms;
    } else if (m->blink_min <= 0) {
        schedule_blink(rig, false);
    }

    /* Gaze wander. */
    if ((int32_t)(rig->now_ms - rig->look_next) >= 0 && rig->look_burst > 0) {
        const fvr_motion_t *w = &k_motion[FVR_MOOD_IDLE];
        rig->look_burst--;
        if (rig->look_burst == 0) {
            start_look(rig, 0.0f, 0.0f);
            schedule_look(rig);
        } else {
            start_look(rig, w->wander_x * rng_unit(rig), w->wander_y * rng_unit(rig));
            rig->look_next = rig->now_ms + (uint32_t)rng_range(rig, 300, 650);
        }
    } else if ((int32_t)(rig->now_ms - rig->look_next) >= 0) {
        if (m->wander_x > 0.0f || m->wander_y > 0.0f) {
            float x = m->wander_x * rng_unit(rig);
            float y = m->wander_y * rng_unit(rig);
            /* Come back to the middle about one look in three. */
            if (rng_range(rig, 0, 2) == 0) {
                x = 0.0f;
                y = 0.0f;
            }
            start_look(rig, x, y);
        }
        schedule_look(rig);
    }

    if (rig->popping && since(rig, rig->pop_start) >= FVR_POP_MS) {
        rig->popping = false;
    }

    clip_step(rig, dt_ms);
    idle_play(rig);
    {
        float lin = (rig->mood == FVR_MOOD_LISTENING && since(rig, rig->listen_at) < 500u) ? rig->listen_in : 0.0f;
        float lrate = lin > rig->listen ? (float)dt_ms / 50.0f : (float)dt_ms / 150.0f;
        float atarget = (rig->attentive && rig->mood == FVR_MOOD_LISTENING) ? 1.0f : 0.0f;
        rig->listen += (lin - rig->listen) * clampf(lrate, 0.0f, 1.0f);
        rig->listen = clampf(rig->listen, 0.0f, 1.0f);
        rig->attend += (atarget - rig->attend) * clampf((float)dt_ms / (float)FVR_ATTEND_MS, 0.0f, 1.0f);
        if (fabsf(atarget - rig->attend) < 1e-3f) {
            rig->attend = atarget;
        }
        if (rig->listen < 1e-3f && lin == 0.0f) {
            rig->listen = 0.0f;
        }
    }

    if (rig->flash_then >= 0 && (int32_t)(rig->now_ms - rig->flash_ms) >= 0) {
        int then = rig->flash_then;
        rig->flash_then = -1;
        fvr_set_mood(rig, (fvr_mood_t)then);
        return;
    }
    /* Waking surprise and the finished squash hand back to idle. */
    if (rig->mood == FVR_MOOD_SURPRISED && since(rig, rig->mood_at) >= FVR_WAKE_SURPRISE_MS) {
        fvr_set_mood(rig, FVR_MOOD_IDLE);
    } else if (rig->mood == FVR_MOOD_HAPPY && since(rig, rig->mood_at) >= FVR_HAPPY_MS) {
        fvr_set_mood(rig, FVR_MOOD_IDLE);
    }
}

/* Idle_B breathing shape: 0 at the ends, 1 at 40% (1.605 s of 4 s), back
 * to 0 at 96% (3.842 s), ease [.42, 0, .58, 1] each way. */
static float breath_curve(float phase)
{
    const float t1 = 1.605f / 4.0f;
    const float t2 = 3.842f / 4.0f;
    if (phase <= 0.0f || phase >= t2) {
        return 0.0f;
    }
    if (phase <= t1) {
        return ease_std(phase / t1);
    }
    return 1.0f - ease_std((phase - t1) / (t2 - t1));
}

float fvr_breath_scale(fvr_mood_t mood, float phase_ms)
{
    const fvr_motion_t *m;
    if ((int)mood < 0 || mood >= FVR_MOOD_COUNT) {
        mood = FVR_MOOD_IDLE;
    }
    m = &k_motion[mood];
    if (m->period_ms <= 0 || !(phase_ms == phase_ms)) {
        return 1.0f;
    }
    return 1.0f + m->amp * breath_curve(wrap_ms(phase_ms < 0.0f ? 0.0f : phase_ms, (float)m->period_ms) /
                                        (float)m->period_ms);
}

static float blink_curve(float local)
{
    const float peak = 0.117f / 0.26f;
    local = clampf(local, 0.0f, 1.0f);
    if (local <= peak) {
        return ease_std(local / peak);
    }
    return ease_std((1.0f - local) / (1.0f - peak));
}

static void done_squash(float t_s, float *sx, float *sy)
{
    int i;
    *sx = 1.0f;
    *sy = 1.0f;
    if (t_s <= 0.0f || t_s >= k_done_keys[DONE_KEYS - 1][0]) {
        return;
    }
    for (i = 1; i < DONE_KEYS; i++) {
        if (t_s <= k_done_keys[i][0]) {
            float span = k_done_keys[i][0] - k_done_keys[i - 1][0];
            float u = ease_std((t_s - k_done_keys[i - 1][0]) / span);
            *sx = lerpf(k_done_keys[i - 1][1], k_done_keys[i][1], u);
            *sy = lerpf(k_done_keys[i - 1][2], k_done_keys[i][2], u);
            return;
        }
    }
}

/* Blocked_A: scale 0.6 -> 0.5 at 1.149 s -> 0.6 at 1.9 s. */
static float blocked_dip(float t_s)
{
    const float lo = 0.5f / 0.6f;
    if (t_s <= 0.0f || t_s >= 1.9f) {
        return 1.0f;
    }
    if (t_s <= 1.149f) {
        return lerpf(1.0f, lo, ease_std(t_s / 1.149f));
    }
    return lerpf(lo, 1.0f, ease_std((t_s - 1.149f) / (1.9f - 1.149f)));
}

static float pop_scale(const fvr_rig_t *rig)
{
    uint32_t el;
    float t;
    if (!rig->popping || rig->reduced) {
        return 1.0f;
    }
    el = since(rig, rig->pop_start);
    if (el >= FVR_POP_MS) {
        return 1.0f;
    }
    if (el <= FVR_POP_PEAK_MS) {
        t = (float)el / (float)FVR_POP_PEAK_MS;
        /* ease-out rise */
        t = 1.0f - (1.0f - t) * (1.0f - t);
        return 1.0f + (FVR_POP_PEAK - 1.0f) * t;
    }
    t = (float)(el - FVR_POP_PEAK_MS) / (float)(FVR_POP_MS - FVR_POP_PEAK_MS);
    return FVR_POP_PEAK - (FVR_POP_PEAK - 1.0f) * ease_std(t);
}

static float speak_level(const fvr_rig_t *rig)
{
    /* A real level when one arrived in the last 600 ms, else a pulse. */
    if (rig->energy_seen && since(rig, rig->energy_at) < 600u && rig->energy > 0.02f) {
        return rig->energy;
    }
    {
        float t = rig->speak_ms / 1000.0f;
        float a = sinf(FVR_TWO_PI * t / 0.31f);
        float b = sinf(FVR_TWO_PI * t / 1.27f);
        return clampf(0.5f + 0.45f * a * (0.6f + 0.4f * b), 0.0f, 1.0f);
    }
}

void fvr_pose_neutral(fvr_pose_t *pose)
{
    int i;
    memset(pose, 0, sizeof(*pose));
    pose->scale = 1.0f;
    pose->sx = 1.0f;
    pose->sy = 1.0f;
    pose->eye_scale = 1.0f;
    pose->eye_sy = 1.0f;
    for (i = 0; i < FVR_DOTS; i++) {
        pose->dot_alpha[i] = 1.0f;
        pose->dot_r[i] = FVR_DOT_R_MIN;
    }
}

void fvr_pose(const fvr_rig_t *rig, fvr_pose_t *pose)
{
    fvr_expr_t ex;
    float mo = rig->motion;
    float el_s = (float)since(rig, rig->mood_at) / 1000.0f;
    float breath;
    float sx = 1.0f;
    float sy = 1.0f;
    float lx;
    float ly;
    int i;

    fvr_pose_neutral(pose);
    expr_now(rig, &ex);

    breath = 1.0f + (fvr_breath_scale((fvr_mood_t)rig->mood, rig->breath_ms) - 1.0f) * mo;
    pose->scale = FVR_REST_SCALE * ex.scale * breath * pop_scale(rig);

    if (rig->mood == FVR_MOOD_HAPPY) {
        done_squash(el_s, &sx, &sy);
    } else if (rig->mood == FVR_MOOD_BLOCKED) {
        float dip = blocked_dip(el_s);
        pose->scale *= 1.0f + (dip - 1.0f) * mo;
    } else if (rig->mood == FVR_MOOD_SPEAKING) {
        float e = speak_level(rig);
        sx = 1.0f - 0.035f * e;
        sy = 1.0f + 0.05f * e;
        pose->dy -= 4.0f * e * mo;
        ex.eye_sy *= 1.0f - 0.12f * e;
    }
    pose->sx = 1.0f + (sx - 1.0f) * mo;
    pose->sy = 1.0f + (sy - 1.0f) * mo;

    look_now(rig, &lx, &ly);
    pose->look_x = ex.look_x + lx * mo;
    pose->look_y = ex.look_y + ly * mo;
    /* Subtle parallax: the body follows a quarter of the gaze. */
    pose->dx += pose->look_x * 0.25f;
    pose->dy += pose->look_y * 0.25f;

    pose->roll = ex.roll;
    if (rig->mood == FVR_MOOD_BLOCKED) {
        pose->roll += 0.03f * mo * sinf(FVR_TWO_PI * rig->sway_ms / 5000.0f);
    }

    pose->eye_scale = ex.eye_scale;
    pose->eye_sy = ex.eye_sy;
    for (i = 0; i < 2; i++) {
        pose->lid_top[i] = clampf(ex.lid_top[i], 0.0f, 1.0f);
        pose->lid_bottom[i] = clampf(ex.lid_bottom[i], 0.0f, 1.0f);
    }

    if (rig->blinking) {
        float len = rig->mood == FVR_MOOD_SLEEPY ? 2.0f * FVR_BLINK_MS : (float)FVR_BLINK_MS;
        pose->blink = blink_curve((float)since(rig, rig->blink_start) / len);
    }

    {
        float amount = fvr_work_amount(rig);
        pose->dots = clampf(amount + ex.dots, 0.0f, 1.0f);
        for (i = 0; i < FVR_DOTS; i++) {
            /* The site pulse: one Gaussian value per dot drives opacity,
             * size and rise. Reduced motion is the site's: steady dots. */
            if (rig->reduced) {
                pose->dot_alpha[i] = 1.0f;
                pose->dot_r[i] = FVR_DOT_R_STEADY;
                pose->dot_dy[i] = 0.0f;
            } else {
                float o = fvr_dot_pulse(i, rig->dots_ms);
                pose->dot_alpha[i] = FVR_DOT_ALPHA_MIN + (1.0f - FVR_DOT_ALPHA_MIN) * o;
                pose->dot_r[i] = FVR_DOT_R_MIN + (FVR_DOT_R_MAX - FVR_DOT_R_MIN) * o;
                pose->dot_dy[i] = -FVR_DOT_RISE * o * pose->dots;
            }
        }
    }

    {
        float big = clampf((mo - FVR_REDUCED_MOTION) / (1.0f - FVR_REDUCED_MOTION), 0.0f, 1.0f);
        float yaw = rig->sp_x[0] * big;
        float pitch = rig->sp_x[1] * big;
        float roll = rig->sp_x[2] * mo;
        float lift = rig->sp_x[3] * mo;
        float lv = rig->listen;
        float at = rig->attend;
        if (lv > 0.0f || at > 0.0f) {
            pose->eye_scale *= 1.0f + 0.08f * lv + 0.05f * at;
            pose->eye_sy *= 1.0f + 0.05f * lv + 0.03f * at;
            lift -= 6.0f * lv * mo;
            pitch += (5.0f * at - 4.0f * lv) * big;
            roll += 4.0f * at * mo;
            yaw += 5.0f * at * big * sinf(FVR_TWO_PI * rig->sway_ms / 5000.0f);
        }
        pose->yaw = wrap_deg(yaw) * FVR_DEG;
        pose->pitch = wrap_deg(pitch) * FVR_DEG;
        pose->roll = clampf(pose->roll + roll * FVR_DEG, -0.29f, 0.29f);
        pose->dy = clampf(pose->dy + lift, -56.0f, 56.0f);
    }
}

bool fvr_pose_valid(const fvr_pose_t *p)
{
    const float *f = (const float *)p;
    size_t n = sizeof(*p) / sizeof(float);
    size_t i;
    for (i = 0; i < n; i++) {
        if (!(f[i] == f[i]) || f[i] > 1e6f || f[i] < -1e6f) {
            return false;
        }
    }
    if (p->scale < 0.5f || p->scale > 1.5f || p->sx < 0.7f || p->sx > 1.3f || p->sy < 0.7f || p->sy > 1.3f) {
        return false;
    }
    if (fabsf(p->dx) > 60.0f || fabsf(p->dy) > 60.0f || fabsf(p->roll) > 0.3f) {
        return false;
    }
    if (fabsf(p->look_x) > 40.0f || fabsf(p->look_y) > 40.0f) {
        return false;
    }
    if (fabsf(p->yaw) > FVR_PI + 1e-3f || fabsf(p->pitch) > FVR_PI + 1e-3f) {
        return false;
    }
    if (p->eye_scale < 0.5f || p->eye_scale > 1.6f || p->eye_sy < 0.5f || p->eye_sy > 1.5f) {
        return false;
    }
    for (i = 0; i < 2; i++) {
        if (p->lid_top[i] < 0.0f || p->lid_top[i] > 1.0f || p->lid_bottom[i] < 0.0f || p->lid_bottom[i] > 1.0f) {
            return false;
        }
    }
    if (p->blink < 0.0f || p->blink > 1.0f || p->dots < 0.0f || p->dots > 1.0f) {
        return false;
    }
    for (i = 0; i < FVR_DOTS; i++) {
        if (p->dot_alpha[i] < 0.0f || p->dot_alpha[i] > 1.0f || fabsf(p->dot_dy[i]) > 20.0f ||
            p->dot_r[i] < 10.0f || p->dot_r[i] > 60.0f) {
            return false;
        }
    }
    return true;
}

const char *fvr_mood_name(fvr_mood_t mood)
{
    if ((int)mood < 0 || mood >= FVR_MOOD_COUNT) {
        return "idle";
    }
    return k_mood_names[mood];
}

static int lower_eq_prefix(const char *s, const char *prefix)
{
    while (*prefix != '\0') {
        char c = *s;
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        if (c != *prefix) {
            return 0;
        }
        s++;
        prefix++;
    }
    return 1;
}

int fvr_mood_from_name(const char *name)
{
    static const struct {
        const char *prefix;
        int mood;
    } k_map[] = {
        {"idle", FVR_MOOD_IDLE},         {"listening", FVR_MOOD_LISTENING},
        {"thinking", FVR_MOOD_THINKING}, {"working", FVR_MOOD_THINKING},
        {"speaking", FVR_MOOD_SPEAKING}, {"streaming", FVR_MOOD_SPEAKING},
        {"happy", FVR_MOOD_HAPPY},       {"done", FVR_MOOD_HAPPY},
        {"finished", FVR_MOOD_HAPPY},    {"expr_happy", FVR_MOOD_HAPPY},
        {"sleepy", FVR_MOOD_SLEEPY},     {"expr_sleepy", FVR_MOOD_SLEEPY},
        {"blocked", FVR_MOOD_BLOCKED},   {"error", FVR_MOOD_BLOCKED},
        {"expr_confused", FVR_MOOD_BLOCKED},
        {"surprised", FVR_MOOD_SURPRISED}, {"expr_surprised", FVR_MOOD_SURPRISED},
        {"waking", FVR_MOOD_SURPRISED},
    };
    size_t i;
    const char *slash;
    if (name == NULL || name[0] == '\0') {
        return -1;
    }
    /* Shape-qualified pack names ("teardrop/done_b") map by their base. */
    slash = strchr(name, '/');
    if (slash != NULL) {
        name = slash + 1;
    }
    for (i = 0; i < sizeof(k_map) / sizeof(k_map[0]); i++) {
        if (lower_eq_prefix(name, k_map[i].prefix)) {
            return k_map[i].mood;
        }
    }
    return -1;
}

size_t face_vec_rig_footprint_bytes(void)
{
    return sizeof(k_expr) + sizeof(k_motion) + sizeof(k_mood_names) + sizeof(k_done_keys) + sizeof(k_clips) +
           sizeof(k_key_glance) + sizeof(k_key_tilt) + sizeof(k_key_turn) + sizeof(k_key_spin) + sizeof(k_key_flip) +
           sizeof(k_key_lean) + sizeof(k_key_ponder) + sizeof(k_key_hop);
}
