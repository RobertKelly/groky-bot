#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Polar-radii silhouettes for the 25 face shapes (pure C, host-testable).
 *
 * Each body is a radius table r(theta) around its own centre, and each
 * eye cut-out is a smaller table around the eye centre. The tables are
 * stored in face_vec_shape_data.h.
 *
 * Angles: theta = 0 along +x, increasing toward +y (down the panel).
 * Units: panel pixels at face scale 1.0 (the SVG idle pose on 720x720). */

#define FVS_SHAPE_COUNT 25
#define FVS_SAMPLES 256
#define FVS_EYE_SAMPLES 64
#define FVS_EYES 2
/* Swipe up/down shape morph. 250..300 ms, cubic ease-in-out. */
#define FVS_MORPH_MS 280
#define FVS_MORPH_MIN_MS 250
#define FVS_MORPH_MAX_MS 300
#define FVS_SHAPE_FULL FVS_SHAPE_COUNT
#define FVS_FULL_BODY_R 560.0f
#define FVS_FULL_EYE_SCALE 1.5f

typedef struct {
    int16_t x_q4; /* eye centre minus body centre */
    int16_t y_q4;
    uint16_t r_q4; /* largest eye radius */
} fvs_eye_rec_t;

typedef struct {
    int16_t cx_q4; /* body centre minus panel centre */
    int16_t cy_q4;
    uint16_t r_q4;        /* largest body radius (table value 65535) */
    uint16_t aspect_milli; /* width / height of the source outline */
    uint8_t symmetric;     /* 1 when mirrored exactly about the vertical axis */
    fvs_eye_rec_t eye[FVS_EYES]; /* left eye first */
} fvs_shape_rec_t;

/* Everything the rasterizer needs for one silhouette, resolved to floats.
 * A morph lerps two of these. About 1.6 KB; lives on the caller's side. */
typedef struct {
    float cx; /* body centre minus panel centre, px */
    float cy;
    float body[FVS_SAMPLES]; /* radius, px */
    float eye_x[FVS_EYES];   /* eye centre minus body centre, px */
    float eye_y[FVS_EYES];
    float eye[FVS_EYES][FVS_EYE_SAMPLES]; /* eye radius, px */
} fvs_geom_t;

typedef struct {
    int from;        /* shape the morph started from (-1: mid-morph snapshot) */
    int to;          /* target shape */
    int elapsed_ms;
    int duration_ms; /* 0 when idle */
    fvs_geom_t start; /* geometry at the morph start */
    fvs_geom_t target;
} fvs_morph_t;

int fvs_shape_count(void);
const char *fvs_shape_name(int shape); /* matches face_shape_name() */
const fvs_shape_rec_t *fvs_shape_rec(int shape);
/* Radius tables (raw uint16 fractions of r_q4). */
const uint16_t *fvs_body_table(int shape);
const uint16_t *fvs_eye_table(int shape, int eye);

/* Interpolated radius, px at scale 1.0. Periodic in theta. */
float fvs_radius(int shape, float theta);
float fvs_eye_radius(int shape, int eye, float theta);

/* Resolve one shape, or lerp two resolved geometries (t in 0..1). */
void fvs_shape_geom(int shape, fvs_geom_t *out);
void fvs_geom_lerp(const fvs_geom_t *a, const fvs_geom_t *b, float t, fvs_geom_t *out);

void fvs_full_geom(fvs_geom_t *out);
bool fvs_is_full(int shape);

/* True when the shape's tables are sane: positive, bounded radii, centre
 * and eyes inside the body, periodic continuity at 0/360 degrees. */
bool fvs_shape_valid(int shape);

/* Cubic ease-in-out, monotonic, 0 -> 0 and 1 -> 1. */
float fvs_ease_in_out(float t);

/* Shape morph. start() snapshots the geometry on screen now, so a swipe in
 * the middle of a morph continues from where the face is (no jump). */
void fvs_morph_init(fvs_morph_t *m, int shape);
void fvs_morph_start(fvs_morph_t *m, int shape, int duration_ms);
void fvs_morph_jump(fvs_morph_t *m, int shape);
void fvs_morph_step(fvs_morph_t *m, int dt_ms);
bool fvs_morph_active(const fvs_morph_t *m);
int fvs_morph_target(const fvs_morph_t *m);
/* Eased progress 0..1 (1 when idle). */
float fvs_morph_progress(const fvs_morph_t *m);
void fvs_morph_geom(const fvs_morph_t *m, fvs_geom_t *out);

/* Bytes of static tables in this module (radius tables and records). */
size_t face_vec_shape_footprint_bytes(void);
