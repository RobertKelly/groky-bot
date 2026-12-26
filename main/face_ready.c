#include "face_ready.h"

#include <string.h>

bool face_ready_online(bool wifi_connected, bool link_up)
{
    return wifi_connected && link_up;
}

void face_ready_init(face_ready_t *r)
{
    memset(r, 0, sizeof(*r));
}

bool face_ready_step(face_ready_t *r, bool wifi_connected, bool link_up, int64_t now_ms)
{
    int64_t dt = 0;
    if (r->timed) {
        dt = now_ms - r->last_ms;
        if (dt < 0) {
            dt = 0;
        }
        if (dt > FACE_READY_FADE_MS) {
            dt = FACE_READY_FADE_MS;
        }
    }
    r->timed = true;
    r->last_ms = now_ms;

    if (face_ready_online(wifi_connected, link_up)) {
        r->online = true;
        r->dropping = false;
    } else if (r->online) {
        if (!r->dropping) {
            r->dropping = true;
            r->drop_ms = now_ms;
        }
        if (now_ms - r->drop_ms >= FACE_READY_DROP_HOLD_MS) {
            r->online = false;
            r->dropping = false;
        }
    }

    int before = r->mix;
    int delta = (int)(dt * FACE_READY_FULL / FACE_READY_FADE_MS);
    if (r->online) {
        r->mix = r->mix + delta > FACE_READY_FULL ? FACE_READY_FULL : r->mix + delta;
    } else {
        r->mix = r->mix - delta < 0 ? 0 : r->mix - delta;
    }
    return r->mix != before;
}

bool face_ready_is_online(const face_ready_t *r)
{
    return r->online;
}

int face_ready_mix(const face_ready_t *r)
{
    return r->mix;
}

static int luma(uint32_t rgb)
{
    int red = (int)((rgb >> 16) & 0xFF);
    int green = (int)((rgb >> 8) & 0xFF);
    int blue = (int)(rgb & 0xFF);
    return (299 * red + 587 * green + 114 * blue + 500) / 1000;
}

uint32_t face_ready_dim_rgb(uint32_t rgb, uint32_t bg)
{
    int b = luma(bg);
    int g = luma(rgb);
    if (b < 128) {
        int lo = b + FACE_READY_DIM_CONTRAST > 255 ? 255 : b + FACE_READY_DIM_CONTRAST;
        g = g < lo ? lo : g;
    } else {
        int hi = b - FACE_READY_DIM_CONTRAST < 0 ? 0 : b - FACE_READY_DIM_CONTRAST;
        g = g > hi ? hi : g;
    }
    int v = b + (g - b) * FACE_READY_DIM_KEEP_PCT / 100;
    return ((uint32_t)v << 16) | ((uint32_t)v << 8) | (uint32_t)v;
}

uint32_t face_ready_rgb(uint32_t rgb, uint32_t bg, int mix)
{
    if (mix >= FACE_READY_FULL) {
        return rgb;
    }
    uint32_t dim = face_ready_dim_rgb(rgb, bg);
    if (mix <= 0) {
        return dim;
    }
    /* Smoothstep in permille: eases in and out of the fade. */
    int64_t t = mix;
    int ease = (int)(t * t * (3 * FACE_READY_FULL - 2 * t) / ((int64_t)FACE_READY_FULL * FACE_READY_FULL));
    uint32_t out = 0;
    for (int shift = 16; shift >= 0; shift -= 8) {
        int from = (int)((dim >> shift) & 0xFF);
        int to = (int)((rgb >> shift) & 0xFF);
        int c = from + (to - from) * ease / FACE_READY_FULL;
        out |= (uint32_t)c << shift;
    }
    return out;
}
