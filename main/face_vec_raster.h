#pragma once

#include <stddef.h>
#include <stdint.h>

#include "face_vec_rig.h"
#include "face_vec_shape.h"

/* Anti-aliased polar vector rasterizer for the face (pure C, host-testable).
 *
 * It draws one rig pose of a (possibly morphing) polar silhouette into an
 * A8 alpha mask: the body and two eye cut-outs with lids. Coverage is
 * exact signed area per pixel, accumulated per row strip and prefix-summed,
 * so edges get smooth 1 px anti-aliasing in both directions, the body interior is exactly 255 and eye interiors are
 * exactly 0. No zlib, no per-frame malloc, no static edge tables: all
 * scratch memory is the caller's (internal RAM or PSRAM, its choice). */

/* Working (pose dots / dot_* from the rig) is not drawn: the face keeps
 * its normal size and place and no dots appear under it. */

/* Polygon points across all contours of one frame. */
#define FVX_MAX_POINTS 640
#define FVX_MAX_CONTOURS 8

typedef struct {
    float *acc;      /* (width + 2) * strip_rows accumulators */
    int acc_stride;  /* width + 2 */
    int strip_rows;
    float *px;       /* FVX_MAX_POINTS each */
    float *py;
} fvx_scratch_t;

/* Half-open pixel rectangle. Empty when x1 <= x0 or y1 <= y0. */
typedef struct {
    int x0;
    int y0;
    int x1;
    int y1;
} fvx_rect_t;

typedef struct {
    float face_scale; /* 1.25 by default (GROKY_FACE_SCALE_MILLI) */
    float center_x;   /* panel centre in destination pixels */
    float center_y;
    int eyes_only;
} fvx_view_t;

typedef struct {
    int contours;
    int points;
    int edges;
    int rows;
    int pixels; /* pixels written inside the bounding box */
} fvx_stats_t;

size_t fvx_scratch_bytes(int width, int strip_rows);
/* mem must hold fvx_scratch_bytes(width, strip_rows) bytes, 4-byte aligned. */
void fvx_scratch_bind(fvx_scratch_t *scratch, void *mem, int width, int strip_rows);

/* Render into dst (w x h, stride bytes per row). Pixels outside the new
 * bounding box are cleared only inside prev (the last frame's box in this
 * buffer); pass NULL to clear the whole buffer. drawn gets the new box.
 * Returns 0 on success, -1 on bad arguments (dst is then untouched). */
int fvx_render(const fvs_geom_t *geom, const fvr_pose_t *pose, const fvx_view_t *view, uint8_t *dst, int w,
               int h, int stride, const fvx_rect_t *prev, fvx_rect_t *drawn, fvx_scratch_t *scratch,
               fvx_stats_t *stats);

/* Union of two rectangles (either may be empty). */
fvx_rect_t fvx_rect_union(fvx_rect_t a, fvx_rect_t b);

/* Software composite helper for targets without LVGL's A8 recolour:
 * dst = bg blended toward fg by the mask, RGB565. */
void fvx_blit_a8_rgb565(const uint8_t *a8, int w, int h, int a8_stride, uint16_t *dst, int dst_stride,
                        uint16_t fg, uint16_t bg);

typedef struct {
    float cx;
    float cy;
    float sx;
    float sy;
    float ux;
    float uy;
    float squash;
    float vis;
} fvx_eye_proj_t;

float fvx_sphere_radius(const fvs_geom_t *geom);
void fvx_project_eye(float x, float y, float radius, float yaw, float pitch, fvx_eye_proj_t *out);

size_t face_vec_raster_footprint_bytes(void);
