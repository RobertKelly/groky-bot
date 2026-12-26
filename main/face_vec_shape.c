#include "face_vec_shape.h"

#include <math.h>
#include <string.h>

#include "face_vec_shape_data.h"

#define FVS_TWO_PI 6.28318530717958647692f

static const char *const k_names[FVS_SHAPE_COUNT] = {
    /* The first 8 keep their indices; the rest follow the site picker. */
    "round", "squircle", "teardrop", "dome", "tablet", "clover", "cylinder", "pebble",
    "bean", "egg", "capsule", "hex", "gem", "crystal", "wedge", "shield", "arch",
    "cloud", "leaf", "square", "sparkle", "flower", "heart", "house", "star",
};

static int clamp_shape(int shape)
{
    return (shape < 0 || shape >= FVS_SHAPE_COUNT) ? 0 : shape;
}

int fvs_shape_count(void)
{
    return FVS_SHAPE_COUNT;
}

const char *fvs_shape_name(int shape)
{
    return k_names[clamp_shape(shape)];
}

const fvs_shape_rec_t *fvs_shape_rec(int shape)
{
    return &k_fvs_rec[clamp_shape(shape)];
}

const uint16_t *fvs_body_table(int shape)
{
    return k_fvs_body[clamp_shape(shape)];
}

const uint16_t *fvs_eye_table(int shape, int eye)
{
    if (eye < 0 || eye >= FVS_EYES) {
        eye = 0;
    }
    return k_fvs_eye[clamp_shape(shape)][eye];
}

/* Map theta to a table position: index i0, its neighbour and the fraction. */
static void table_pos(float theta, int n, int *i0, int *i1, float *frac)
{
    float u;
    int i;
    if (!(theta == theta) || theta > 1e6f || theta < -1e6f) {
        theta = 0.0f; /* NaN or absurd input: never index out of range */
    }
    u = theta / FVS_TWO_PI;
    u -= floorf(u);
    u *= (float)n;
    i = (int)u;
    if (i < 0) {
        i = 0;
    }
    if (i >= n) {
        i = n - 1;
    }
    *frac = u - (float)i;
    if (*frac < 0.0f) {
        *frac = 0.0f;
    }
    if (*frac > 1.0f) {
        *frac = 1.0f;
    }
    *i0 = i;
    *i1 = (i + 1) % n;
}

static float lerp_u16(const uint16_t *tab, int n, float theta)
{
    int i0;
    int i1;
    float f;
    table_pos(theta, n, &i0, &i1, &f);
    return ((float)tab[i0] + ((float)tab[i1] - (float)tab[i0]) * f) * (1.0f / 65535.0f);
}

float fvs_radius(int shape, float theta)
{
    const fvs_shape_rec_t *rec = fvs_shape_rec(shape);
    return lerp_u16(fvs_body_table(shape), FVS_SAMPLES, theta) * (float)rec->r_q4 / 16.0f;
}

float fvs_eye_radius(int shape, int eye, float theta)
{
    const fvs_shape_rec_t *rec = fvs_shape_rec(shape);
    if (eye < 0 || eye >= FVS_EYES) {
        eye = 0;
    }
    return lerp_u16(fvs_eye_table(shape, eye), FVS_EYE_SAMPLES, theta) * (float)rec->eye[eye].r_q4 / 16.0f;
}

void fvs_shape_geom(int shape, fvs_geom_t *out)
{
    const fvs_shape_rec_t *rec;
    const uint16_t *tab;
    float scale;
    int i;
    int e;
    shape = clamp_shape(shape);
    rec = &k_fvs_rec[shape];
    out->cx = (float)rec->cx_q4 / 16.0f;
    out->cy = (float)rec->cy_q4 / 16.0f;
    tab = k_fvs_body[shape];
    scale = (float)rec->r_q4 / (16.0f * 65535.0f);
    for (i = 0; i < FVS_SAMPLES; i++) {
        out->body[i] = (float)tab[i] * scale;
    }
    for (e = 0; e < FVS_EYES; e++) {
        out->eye_x[e] = (float)rec->eye[e].x_q4 / 16.0f;
        out->eye_y[e] = (float)rec->eye[e].y_q4 / 16.0f;
        tab = k_fvs_eye[shape][e];
        scale = (float)rec->eye[e].r_q4 / (16.0f * 65535.0f);
        for (i = 0; i < FVS_EYE_SAMPLES; i++) {
            out->eye[e][i] = (float)tab[i] * scale;
        }
    }
}

void fvs_geom_lerp(const fvs_geom_t *a, const fvs_geom_t *b, float t, fvs_geom_t *out)
{
    int i;
    int e;
    if (!(t == t)) {
        t = 1.0f;
    }
    if (t <= 0.0f) {
        if (out != a) {
            memcpy(out, a, sizeof(*out));
        }
        return;
    }
    if (t >= 1.0f) {
        if (out != b) {
            memcpy(out, b, sizeof(*out));
        }
        return;
    }
    out->cx = a->cx + (b->cx - a->cx) * t;
    out->cy = a->cy + (b->cy - a->cy) * t;
    for (i = 0; i < FVS_SAMPLES; i++) {
        out->body[i] = a->body[i] + (b->body[i] - a->body[i]) * t;
    }
    for (e = 0; e < FVS_EYES; e++) {
        out->eye_x[e] = a->eye_x[e] + (b->eye_x[e] - a->eye_x[e]) * t;
        out->eye_y[e] = a->eye_y[e] + (b->eye_y[e] - a->eye_y[e]) * t;
        for (i = 0; i < FVS_EYE_SAMPLES; i++) {
            out->eye[e][i] = a->eye[e][i] + (b->eye[e][i] - a->eye[e][i]) * t;
        }
    }
}

void fvs_full_geom(fvs_geom_t *out)
{
    fvs_geom_t round;
    float mid;
    float half;
    int i;
    int e;
    fvs_shape_geom(0, &round);
    mid = 0.5f * (round.eye_y[0] + round.eye_y[1]);
    half = 0.5f * (round.eye_x[1] - round.eye_x[0]);
    out->cx = 0.0f;
    out->cy = 0.0f;
    for (i = 0; i < FVS_SAMPLES; i++) {
        out->body[i] = FVS_FULL_BODY_R;
    }
    for (e = 0; e < FVS_EYES; e++) {
        out->eye_x[e] = (e == 0 ? -half : half) * FVS_FULL_EYE_SCALE;
        out->eye_y[e] = (round.eye_y[e] - mid) * FVS_FULL_EYE_SCALE;
        for (i = 0; i < FVS_EYE_SAMPLES; i++) {
            out->eye[e][i] = round.eye[e][i] * FVS_FULL_EYE_SCALE;
        }
    }
}

bool fvs_is_full(int shape)
{
    return shape == FVS_SHAPE_FULL;
}

static int clamp_morph(int shape)
{
    return shape == FVS_SHAPE_FULL ? shape : clamp_shape(shape);
}

static void morph_geom_of(int shape, fvs_geom_t *out)
{
    if (shape == FVS_SHAPE_FULL) {
        fvs_full_geom(out);
    } else {
        fvs_shape_geom(shape, out);
    }
}

bool fvs_shape_valid(int shape)
{
    const fvs_shape_rec_t *rec;
    const uint16_t *tab;
    int i;
    int e;
    int peak = 0;
    if (shape < 0 || shape >= FVS_SHAPE_COUNT) {
        return false;
    }
    rec = &k_fvs_rec[shape];
    /* The body fits the 720 panel at 1.0 with its centre near the middle
     * (wedge, the site's triangle, has its area centroid 41 px low; the
     * panel reach itself is checked by the host tests). */
    if (rec->r_q4 < 16 * 100 || rec->r_q4 > 16 * 340) {
        return false;
    }
    if (rec->cx_q4 < -16 * 60 || rec->cx_q4 > 16 * 60 || rec->cy_q4 < -16 * 60 || rec->cy_q4 > 16 * 60) {
        return false;
    }
    tab = k_fvs_body[shape];
    for (i = 0; i < FVS_SAMPLES; i++) {
        int a = tab[i];
        int b = tab[(i + 1) % FVS_SAMPLES];
        int d = a > b ? a - b : b - a;
        /* Positive and smooth, including the wrap from 359 to 0 degrees:
         * neighbours never differ by more than 6% of the largest radius. */
        if (a < 65535 / 4 || d > 65535 * 6 / 100) {
            return false;
        }
        if (a > peak) {
            peak = a;
        }
    }
    if (peak != 65535) {
        return false;
    }
    for (e = 0; e < FVS_EYES; e++) {
        float ex = (float)rec->eye[e].x_q4 / 16.0f;
        float ey = (float)rec->eye[e].y_q4 / 16.0f;
        float er = (float)rec->eye[e].r_q4 / 16.0f;
        float dist = sqrtf(ex * ex + ey * ey);
        float theta = atan2f(ey, ex);
        if (er < 8.0f || er > 120.0f) {
            return false;
        }
        /* The eye sits inside the body along its own ray. */
        if (dist + er * 0.5f >= fvs_radius(shape, theta)) {
            return false;
        }
        tab = k_fvs_eye[shape][e];
        for (i = 0; i < FVS_EYE_SAMPLES; i++) {
            if (tab[i] < 65535 / 8) {
                return false;
            }
        }
    }
    return true;
}

float fvs_ease_in_out(float t)
{
    if (!(t == t) || t <= 0.0f) {
        return 0.0f;
    }
    if (t >= 1.0f) {
        return 1.0f;
    }
    if (t < 0.5f) {
        return 4.0f * t * t * t;
    }
    {
        float u = -2.0f * t + 2.0f;
        return 1.0f - u * u * u * 0.5f;
    }
}

void fvs_morph_init(fvs_morph_t *m, int shape)
{
    shape = clamp_morph(shape);
    m->from = shape;
    m->to = shape;
    m->elapsed_ms = 0;
    m->duration_ms = 0;
    morph_geom_of(shape, &m->target);
    memcpy(&m->start, &m->target, sizeof(m->start));
}

void fvs_morph_jump(fvs_morph_t *m, int shape)
{
    fvs_morph_init(m, shape);
}

void fvs_morph_start(fvs_morph_t *m, int shape, int duration_ms)
{
    fvs_geom_t now;
    shape = clamp_morph(shape);
    if (shape == m->to && !fvs_morph_active(m)) {
        return;
    }
    if (duration_ms < FVS_MORPH_MIN_MS) {
        duration_ms = FVS_MORPH_MIN_MS;
    }
    if (duration_ms > FVS_MORPH_MAX_MS) {
        duration_ms = FVS_MORPH_MAX_MS;
    }
    fvs_morph_geom(m, &now);
    m->from = fvs_morph_active(m) ? -1 : m->to;
    memcpy(&m->start, &now, sizeof(m->start));
    m->to = shape;
    morph_geom_of(shape, &m->target);
    m->elapsed_ms = 0;
    m->duration_ms = duration_ms;
}

void fvs_morph_step(fvs_morph_t *m, int dt_ms)
{
    if (m->duration_ms <= 0 || dt_ms <= 0) {
        return;
    }
    if (dt_ms > m->duration_ms) {
        dt_ms = m->duration_ms;
    }
    m->elapsed_ms += dt_ms;
    if (m->elapsed_ms >= m->duration_ms) {
        m->elapsed_ms = 0;
        m->duration_ms = 0;
        m->from = m->to;
        memcpy(&m->start, &m->target, sizeof(m->start));
    }
}

bool fvs_morph_active(const fvs_morph_t *m)
{
    return m->duration_ms > 0;
}

int fvs_morph_target(const fvs_morph_t *m)
{
    return m->to;
}

float fvs_morph_progress(const fvs_morph_t *m)
{
    if (m->duration_ms <= 0) {
        return 1.0f;
    }
    return fvs_ease_in_out((float)m->elapsed_ms / (float)m->duration_ms);
}

void fvs_morph_geom(const fvs_morph_t *m, fvs_geom_t *out)
{
    fvs_geom_lerp(&m->start, &m->target, fvs_morph_progress(m), out);
}

size_t face_vec_shape_footprint_bytes(void)
{
    return sizeof(k_fvs_rec) + sizeof(k_fvs_body) + sizeof(k_fvs_eye) + sizeof(k_names);
}
