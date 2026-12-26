#include "face_vec_raster.h"

#include <math.h>
#include <string.h>

#define FVX_TWO_PI 6.28318530717958647692f
#define FVX_PI 3.14159265358979323846f

#define FVX_SPAN_ROWS 32

typedef struct {
    int begin;
    int count;
    float weight; /* +1 fills, -1 cuts; fractions fade */
    float ymin;
    float ymax;
} fvx_contour_t;

size_t fvx_scratch_bytes(int width, int strip_rows)
{
    if (width <= 0 || strip_rows <= 0) {
        return 0;
    }
    return ((size_t)(width + 2) * (size_t)strip_rows + 2u * FVX_MAX_POINTS) * sizeof(float);
}

void fvx_scratch_bind(fvx_scratch_t *scratch, void *mem, int width, int strip_rows)
{
    float *f = (float *)mem;
    scratch->acc = f;
    scratch->acc_stride = width + 2;
    scratch->strip_rows = strip_rows;
    f += (size_t)(width + 2) * (size_t)strip_rows;
    scratch->px = f;
    f += FVX_MAX_POINTS;
    scratch->py = f;
}

fvx_rect_t fvx_rect_union(fvx_rect_t a, fvx_rect_t b)
{
    fvx_rect_t r;
    if (a.x1 <= a.x0 || a.y1 <= a.y0) {
        return b;
    }
    if (b.x1 <= b.x0 || b.y1 <= b.y0) {
        return a;
    }
    r.x0 = a.x0 < b.x0 ? a.x0 : b.x0;
    r.y0 = a.y0 < b.y0 ? a.y0 : b.y0;
    r.x1 = a.x1 > b.x1 ? a.x1 : b.x1;
    r.y1 = a.y1 > b.y1 ? a.y1 : b.y1;
    return r;
}

static float clampf(float v, float lo, float hi)
{
    if (!(v == v)) {
        return lo;
    }
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Transform from body-local pixels (scale 1.0, origin at the body centre)
 * to destination pixels. */
typedef struct {
    float sx;
    float sy;
    float anchor; /* squash pivot: the body bottom */
    float cr;
    float sr;
    float scale;
    float ox;
    float oy;
    float maxx;
    float maxy;
} fvx_xform_t;

static void xform(const fvx_xform_t *t, float x, float y, float *ox, float *oy)
{
    float x1 = x * t->sx;
    float y1 = t->anchor + (y - t->anchor) * t->sy;
    float x2 = x1 * t->cr - y1 * t->sr;
    float y2 = x1 * t->sr + y1 * t->cr;
    *ox = clampf(t->ox + x2 * t->scale, 0.0f, t->maxx);
    *oy = clampf(t->oy + y2 * t->scale, 0.0f, t->maxy);
}

float fvx_sphere_radius(const fvs_geom_t *g)
{
    float sum = 0.0f;
    float reach = 0.0f;
    float r;
    int i;
    int e;
    for (i = 0; i < FVS_SAMPLES; i++) {
        sum += g->body[i];
    }
    for (e = 0; e < FVS_EYES; e++) {
        float er = 0.0f;
        float d = sqrtf(g->eye_x[e] * g->eye_x[e] + g->eye_y[e] * g->eye_y[e]);
        for (i = 0; i < FVS_EYE_SAMPLES; i++) {
            er = g->eye[e][i] > er ? g->eye[e][i] : er;
        }
        reach = d + er > reach ? d + er : reach;
    }
    r = 0.8f * sum / (float)FVS_SAMPLES;
    if (reach > 1.0f && r > 2.2f * reach) {
        r = 2.2f * reach;
    }
    return clampf(r, 40.0f, 1200.0f);
}

void fvx_project_eye(float x, float y, float radius, float yaw, float pitch, fvx_eye_proj_t *out)
{
    float r = radius > 1.0f ? radius : 1.0f;
    float d2 = x * x + y * y;
    float z0 = r * r - d2;
    float len;
    float nz0;
    float cyw = cosf(yaw);
    float syw = sinf(yaw);
    float cp = cosf(pitch);
    float sp = sinf(pitch);
    float x1;
    float z1;
    float y2;
    float z2;
    float nx;
    float ny;
    float nz;
    float nl;
    float f;
    z0 = sqrtf(z0 > 0.25f * r * r ? z0 : 0.25f * r * r);
    len = sqrtf(d2 + z0 * z0);
    nz0 = z0 / len;
    x1 = x * cyw + z0 * syw;
    z1 = z0 * cyw - x * syw;
    y2 = y * cp + z1 * sp;
    z2 = z1 * cp - y * sp;
    nx = x1 / len;
    ny = y2 / len;
    nz = z2 / len;
    out->cx = x1;
    out->cy = y2;
    nl = sqrtf(nx * nx + ny * ny);
    if (nl > 1e-4f) {
        out->ux = nx / nl;
        out->uy = ny / nl;
    } else {
        out->ux = 1.0f;
        out->uy = 0.0f;
    }
    f = nz0 > 1e-3f ? nz / nz0 : 1.0f;
    out->squash = 1.0f - clampf(f, 0.0f, 1.0f);
    out->sx = 1.0f;
    out->sy = 1.0f;
    {
        float v = clampf(nz / 0.3f, 0.0f, 1.0f);
        out->vis = v * v * (3.0f - 2.0f * v);
    }
}

/* One row piece of an edge: exact signed area to the right of the segment
 * goes into its cell, the rest carries to the next cell, so the row's
 * prefix sum is the pixel coverage. */
static void cell_span(float *row, float xa, float xb, float d, int *lo, int *hi)
{
    float xl = xa < xb ? xa : xb;
    float xr = xa < xb ? xb : xa;
    int il = (int)xl;
    int ir = (int)xr;
    int i;
    float inv;
    if (il < *lo) {
        *lo = il;
    }
    if (il == ir || xr - xl < 1e-6f) {
        float xm = 0.5f * (xl + xr) - (float)il;
        row[il] += d * (1.0f - xm);
        row[il + 1] += d * xm;
        if (il + 1 > *hi) {
            *hi = il + 1;
        }
        return;
    }
    if (ir + 1 > *hi) {
        *hi = ir + 1;
    }
    inv = d / (xr - xl);
    for (i = il; i <= ir; i++) {
        float cs = i == il ? xl : (float)i;
        float ce = i == ir ? xr : (float)(i + 1);
        float dd;
        float xm;
        if (ce <= cs) {
            continue;
        }
        dd = (ce - cs) * inv;
        xm = 0.5f * (cs + ce) - (float)i;
        row[i] += dd * (1.0f - xm);
        row[i + 1] += dd * xm;
    }
}

static void edge_strip(const fvx_scratch_t *s, int sy0, int sn, float x0, float y0, float x1, float y1,
                       float weight, int *lo, int *hi)
{
    float dir;
    float ys;
    float ye;
    float dxdy;
    int r;
    int r0;
    int r1;
    if (y0 == y1) {
        return;
    }
    /* Contours run with theta increasing (clockwise on the panel); that
     * orientation counts as +weight. */
    dir = -weight;
    if (y0 > y1) {
        float t = x0;
        x0 = x1;
        x1 = t;
        t = y0;
        y0 = y1;
        y1 = t;
        dir = weight;
    }
    ys = y0 > (float)sy0 ? y0 : (float)sy0;
    ye = y1 < (float)(sy0 + sn) ? y1 : (float)(sy0 + sn);
    if (ye <= ys) {
        return;
    }
    dxdy = (x1 - x0) / (y1 - y0);
    r0 = (int)floorf(ys);
    r1 = (int)ceilf(ye);
    for (r = r0; r < r1; r++) {
        float ya = ys > (float)r ? ys : (float)r;
        float yb = ye < (float)(r + 1) ? ye : (float)(r + 1);
        if (yb <= ya || r < sy0 || r >= sy0 + sn) {
            continue;
        }
        cell_span(s->acc + (size_t)(r - sy0) * (size_t)s->acc_stride, x0 + (ya - y0) * dxdy,
                  x0 + (yb - y0) * dxdy, (yb - ya) * dir, &lo[r - sy0], &hi[r - sy0]);
    }
}

/* Build every contour of the frame into scratch->px/py. */
static int build_contours(const fvs_geom_t *g, const fvr_pose_t *p, const fvx_view_t *v, int w, int h,
                          fvx_scratch_t *s, fvx_contour_t *cs)
{
    fvx_xform_t t;
    /* Working (the pose's dots / dot_* fields) is not drawn on the face, so
     * the face keeps its size and place and no dots appear below it. */
    float body_w = 1.0f;
    float fs = clampf(v->face_scale, 0.1f, 4.0f);
    float bottom = 0.0f;
    int n = 0;
    int nc = 0;
    int i;
    int e;
    int eyes_only = v->eyes_only != 0;
    int turn;
    float yaw;
    float pitch;
    float sphere = 1.0f;
    float bsx = 1.0f;
    float bsy = 1.0f;
    float bdx = 0.0f;
    float bdy = 0.0f;

    for (i = 0; i < FVS_SAMPLES; i++) {
        float th = FVX_TWO_PI * (float)i / (float)FVS_SAMPLES;
        float sn = sinf(th);
        float y = g->body[i] * sn;
        s->px[i] = cosf(th);
        s->py[i] = sn;
        if (y > bottom) {
            bottom = y;
        }
    }
    t.sx = clampf(p->sx, 0.5f, 1.5f);
    t.sy = clampf(p->sy, 0.5f, 1.5f);
    t.anchor = bottom;
    t.cr = cosf(clampf(p->roll, -0.5f, 0.5f));
    t.sr = sinf(clampf(p->roll, -0.5f, 0.5f));
    t.scale = fs * clampf(p->scale, 0.3f, 2.0f);
    t.ox = v->center_x + g->cx * t.scale + clampf(p->dx, -80.0f, 80.0f) * fs;
    t.oy = v->center_y + g->cy * t.scale + clampf(p->dy, -80.0f, 80.0f) * fs;
    t.maxx = (float)w;
    t.maxy = (float)h;

    yaw = clampf(p->yaw, -FVX_PI, FVX_PI);
    pitch = clampf(p->pitch, -FVX_PI, FVX_PI);
    turn = yaw != 0.0f || pitch != 0.0f;
    if (turn) {
        sphere = fvx_sphere_radius(g);
        bsx = 1.0f - 0.08f * fabsf(sinf(yaw));
        bsy = 1.0f - 0.06f * fabsf(sinf(pitch));
        bdx = 0.05f * sphere * sinf(yaw);
        bdy = 0.04f * sphere * sinf(pitch);
    }
    if (body_w > 0.001f) {
        if (!eyes_only) {
            cs[nc].begin = n;
            for (i = 0; i < FVS_SAMPLES; i++) {
                float c = s->px[i];
                float sn = s->py[i];
                float r = g->body[i];
                if (turn) {
                    xform(&t, r * c * bsx + bdx, r * sn * bsy + bdy, &s->px[n], &s->py[n]);
                } else {
                    xform(&t, r * c, r * sn, &s->px[n], &s->py[n]);
                }
                n++;
            }
            cs[nc].count = FVS_SAMPLES;
            cs[nc].weight = body_w;
            nc++;
        }

        for (e = 0; e < FVS_EYES; e++) {
            float es = clampf(p->eye_scale, 0.3f, 2.0f);
            float esy = clampf(p->eye_sy, 0.3f, 2.0f);
            float blink = clampf(p->blink, 0.0f, 1.0f);
            float lt = clampf(p->lid_top[e], 0.0f, 1.0f);
            float lb = clampf(p->lid_bottom[e], 0.0f, 1.0f);
            float top = 0.0f;
            float bot = 0.0f;
            float half_w = 1.0f;
            float ex = g->eye_x[e] + clampf(p->look_x, -40.0f, 40.0f);
            float ey = g->eye_y[e] + clampf(p->look_y, -40.0f, 40.0f);
            float hgt;
            float vis = 1.0f;
            fvx_eye_proj_t pr;
            if (turn) {
                fvx_project_eye(ex, ey, sphere, yaw, pitch, &pr);
                if (pr.vis <= 0.004f) {
                    continue;
                }
                ex = pr.cx;
                ey = pr.cy;
                vis = pr.vis;
            }
            for (i = 0; i < FVS_EYE_SAMPLES; i++) {
                float th = FVX_TWO_PI * (float)i / (float)FVS_EYE_SAMPLES;
                float c = cosf(th);
                float sn = sinf(th);
                float ry = g->eye[e][i] * sn * es * esy;
                float rx = fabsf(g->eye[e][i] * c * es);
                s->px[n + i] = c;
                s->py[n + i] = sn;
                top = ry < top ? ry : top;
                bot = ry > bot ? ry : bot;
                half_w = rx > half_w ? rx : half_w;
            }
            /* A blink closes the eye toward its centre line. */
            top *= 1.0f - blink;
            bot *= 1.0f - blink;
            hgt = bot - top;
            if (hgt < 0.05f) {
                continue; /* fully closed: nothing to cut */
            }
            cs[nc].begin = n;
            for (i = 0; i < FVS_EYE_SAMPLES; i++) {
                float rx = g->eye[e][i] * s->px[n] * es;
                float ry = g->eye[e][i] * s->py[n] * es * esy * (1.0f - blink);
                float xn = rx / half_w;
                float top_lim = top + lt * hgt;
                /* Happy cheeks rise most in the middle: an upturned arc. */
                float bot_lim = bot - lb * hgt * (1.0f - 0.6f * xn * xn);
                if (ry < top_lim) {
                    ry = top_lim;
                }
                if (ry > bot_lim) {
                    ry = bot_lim;
                }
                if (turn) {
                    float a = (rx * pr.ux + ry * pr.uy) * pr.squash;
                    rx -= a * pr.ux;
                    ry -= a * pr.uy;
                }
                xform(&t, ex + rx, ey + ry, &s->px[n], &s->py[n]);
                n++;
            }
            cs[nc].count = FVS_EYE_SAMPLES;
            if (eyes_only) {
                cs[nc].weight = body_w * vis;
            } else if (turn) {
                cs[nc].weight = -body_w * vis;
            } else {
                cs[nc].weight = -body_w;
            }
            nc++;
        }
    }

    return nc;
}

static void clear_span(uint8_t *row, int x0, int x1, int w)
{
    if (x0 < 0) {
        x0 = 0;
    }
    if (x1 > w) {
        x1 = w;
    }
    if (x1 > x0) {
        memset(row + x0, 0, (size_t)(x1 - x0));
    }
}

int fvx_render(const fvs_geom_t *geom, const fvr_pose_t *pose, const fvx_view_t *view, uint8_t *dst, int w,
               int h, int stride, const fvx_rect_t *prev, fvx_rect_t *drawn, fvx_scratch_t *scratch,
               fvx_stats_t *stats)
{
    fvx_contour_t cs[FVX_MAX_CONTOURS];
    fvx_rect_t box = {0, 0, 0, 0};
    float minx = 1e9f;
    float miny = 1e9f;
    float maxx = -1e9f;
    float maxy = -1e9f;
    int nc;
    int c;
    int i;
    int y;
    int edges = 0;
    int pixels = 0;
    int points = 0;

    if (geom == NULL || pose == NULL || view == NULL || dst == NULL || scratch == NULL || scratch->acc == NULL ||
        w <= 0 || h <= 0 || stride < w || scratch->acc_stride < w + 2 || scratch->strip_rows <= 0) {
        return -1;
    }
    nc = build_contours(geom, pose, view, w, h, scratch, cs);
    for (c = 0; c < nc; c++) {
        float cy0 = 1e9f;
        float cy1 = -1e9f;
        for (i = cs[c].begin; i < cs[c].begin + cs[c].count; i++) {
            minx = scratch->px[i] < minx ? scratch->px[i] : minx;
            maxx = scratch->px[i] > maxx ? scratch->px[i] : maxx;
            cy0 = scratch->py[i] < cy0 ? scratch->py[i] : cy0;
            cy1 = scratch->py[i] > cy1 ? scratch->py[i] : cy1;
        }
        cs[c].ymin = cy0;
        cs[c].ymax = cy1;
        miny = cy0 < miny ? cy0 : miny;
        maxy = cy1 > maxy ? cy1 : maxy;
        points += cs[c].count;
        edges += cs[c].count;
    }
    if (nc > 0 && maxx > minx && maxy > miny) {
        box.x0 = (int)floorf(minx);
        box.y0 = (int)floorf(miny);
        box.x1 = (int)ceilf(maxx) + 1;
        box.y1 = (int)ceilf(maxy) + 1;
        box.x0 = box.x0 < 0 ? 0 : box.x0;
        box.y0 = box.y0 < 0 ? 0 : box.y0;
        box.x1 = box.x1 > w ? w : box.x1;
        box.y1 = box.y1 > h ? h : box.y1;
    }

    /* Clear what the last frame left outside the new box. */
    if (prev == NULL) {
        for (y = 0; y < h; y++) {
            if (y < box.y0 || y >= box.y1) {
                clear_span(dst + (size_t)y * (size_t)stride, 0, w, w);
            } else {
                clear_span(dst + (size_t)y * (size_t)stride, 0, box.x0, w);
                clear_span(dst + (size_t)y * (size_t)stride, box.x1, w, w);
            }
        }
    } else {
        int py0 = prev->y0 < 0 ? 0 : prev->y0;
        int py1 = prev->y1 > h ? h : prev->y1;
        for (y = py0; y < py1; y++) {
            uint8_t *row = dst + (size_t)y * (size_t)stride;
            if (y < box.y0 || y >= box.y1) {
                clear_span(row, prev->x0, prev->x1, w);
            } else {
                clear_span(row, prev->x0, box.x0 < prev->x1 ? box.x0 : prev->x1, w);
                clear_span(row, box.x1 > prev->x0 ? box.x1 : prev->x0, prev->x1, w);
            }
        }
    }

    for (y = box.y0; y < box.y1; y += scratch->strip_rows) {
        int sn = box.y1 - y < scratch->strip_rows ? box.y1 - y : scratch->strip_rows;
        int r;
        int lo[FVX_SPAN_ROWS];
        int hi[FVX_SPAN_ROWS];
        int track = sn <= FVX_SPAN_ROWS;
        int *plo = lo;
        int *phi = hi;
        int dlo[1];
        int dhi[1];
        for (r = 0; r < sn && r < FVX_SPAN_ROWS; r++) {
            lo[r] = box.x1;
            hi[r] = box.x0 - 1;
        }
        if (!track) {
            plo = dlo;
            phi = dhi;
        }
        int span = box.x1 + 2 - box.x0;
        if (box.x0 + span > scratch->acc_stride) {
            span = scratch->acc_stride - box.x0;
        }
        for (r = 0; r < sn; r++) {
            memset(scratch->acc + (size_t)r * (size_t)scratch->acc_stride + box.x0, 0,
                   (size_t)span * sizeof(float));
        }
        for (c = 0; c < nc; c++) {
            int b = cs[c].begin;
            int n = cs[c].count;
            if (cs[c].ymax <= (float)y || cs[c].ymin >= (float)(y + sn)) {
                continue;
            }
            for (i = 0; i < n; i++) {
                int j = i + 1 < n ? i + 1 : 0;
                if (!track) {
                    dlo[0] = 0;
                    dhi[0] = 0;
                }
                edge_strip(scratch, y, sn, scratch->px[b + i], scratch->py[b + i], scratch->px[b + j],
                           scratch->py[b + j], cs[c].weight, plo, phi);
            }
        }
        for (r = 0; r < sn; r++) {
            const float *acc = scratch->acc + (size_t)r * (size_t)scratch->acc_stride;
            uint8_t *row = dst + (size_t)(y + r) * (size_t)stride;
            float sum = 0.0f;
            int x0 = track ? lo[r] : box.x0;
            int x1 = track ? hi[r] + 1 : box.x1;
            int x;
            int v = 0;
            x0 = x0 < box.x0 ? box.x0 : x0;
            x1 = x1 > box.x1 ? box.x1 : x1;
            if (x1 <= x0) {
                memset(row + box.x0, 0, (size_t)(box.x1 - box.x0));
                pixels += box.x1 - box.x0;
                continue;
            }
            if (x0 > box.x0) {
                memset(row + box.x0, 0, (size_t)(x0 - box.x0));
            }
            for (x = x0; x < x1; x++) {
                sum += acc[x];
                v = (int)(sum * 255.0f + 0.5f);
                v = v < 0 ? 0 : (v > 255 ? 255 : v);
                row[x] = (uint8_t)v;
            }
            if (x1 < box.x1) {
                memset(row + x1, v, (size_t)(box.x1 - x1));
            }
            pixels += box.x1 - box.x0;
        }
    }
    if (drawn != NULL) {
        *drawn = box;
    }
    if (stats != NULL) {
        stats->contours = nc;
        stats->points = points;
        stats->edges = edges;
        stats->rows = box.y1 > box.y0 ? box.y1 - box.y0 : 0;
        stats->pixels = pixels;
    }
    return 0;
}

void fvx_blit_a8_rgb565(const uint8_t *a8, int w, int h, int a8_stride, uint16_t *dst, int dst_stride,
                        uint16_t fg, uint16_t bg)
{
    int fr = (fg >> 11) & 31;
    int fgg = (fg >> 5) & 63;
    int fb = fg & 31;
    int br = (bg >> 11) & 31;
    int bgg = (bg >> 5) & 63;
    int bb = bg & 31;
    int x;
    int y;
    for (y = 0; y < h; y++) {
        const uint8_t *src = a8 + (size_t)y * (size_t)a8_stride;
        uint16_t *out = dst + (size_t)y * (size_t)dst_stride;
        for (x = 0; x < w; x++) {
            int a = src[x];
            int r = (br * (255 - a) + fr * a + 127) / 255;
            int g = (bgg * (255 - a) + fgg * a + 127) / 255;
            int b = (bb * (255 - a) + fb * a + 127) / 255;
            out[x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
}

size_t face_vec_raster_footprint_bytes(void)
{
    return 0; /* no static tables: all scratch is the caller's */
}
