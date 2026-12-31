#include "bot_face_anim.h"

#include "groky.h"

#include <math.h>
#include <stddef.h>

bool bot_face_anim_due(int64_t now_ms, int64_t last_ms)
{
    if (last_ms <= 0) {
        return true;
    }
    return now_ms - last_ms >= BOT_FACE_ANIM_MS;
}

uint32_t bot_face_level_listen(unsigned mic_permille)
{
    uint32_t bucket = mic_permille / 125u;
    if (bucket > 6u) {
        bucket = 6u;
    }
    return bucket;
}

uint32_t bot_face_level_speak(int rms)
{
    int bucket = rms / 400;
    if (bucket < 0) {
        bucket = 0;
    }
    if (bucket > 6) {
        bucket = 6;
    }
    return (uint32_t)bucket;
}

int bot_face_rim_width(int voice_state, unsigned level)
{
    int width = 6;
    if (level > 6u) {
        level = 6u;
    }
    if (voice_state == GROKY_STATE_LISTENING || voice_state == GROKY_STATE_SPEAKING) {
        width = 6 + (int)level;
    } else if (voice_state == GROKY_STATE_THINKING) {
        width = 8;
    }
    if (width > BOT_FACE_RIM_MAX_PX) {
        width = BOT_FACE_RIM_MAX_PX;
    }
    return width;
}

int bot_face_rim_opa(int voice_state, unsigned level, int64_t now_ms)
{
    int opa = 70;
    if (level > 6u) {
        level = 6u;
    }
    if (voice_state == GROKY_STATE_LISTENING) {
        opa = 90 + (int)level * 20;
    } else if (voice_state == GROKY_STATE_SPEAKING) {
        opa = 80 + (int)level * 24;
    } else if (voice_state == GROKY_STATE_THINKING) {
        opa = 180;
    } else {
        int phase = (int)((now_ms / 80) % 100);
        int tri = phase < 50 ? phase : 100 - phase;
        opa = 56 + tri;
    }
    if (opa > 255) {
        opa = 255;
    }
    return opa;
}

int bot_face_think_deg(int64_t now_ms)
{
    int deg = (int)((now_ms / BOT_FACE_ANIM_MS) * 6);
    deg %= 360;
    if (deg < 0) {
        deg += 360;
    }
    return deg;
}

uint32_t bot_face_scaled_frame_cost(int face_px, int panel_px)
{
    uint32_t face;
    uint32_t panel;
    if (face_px < 1) {
        face_px = 1;
    }
    if (panel_px < 1) {
        panel_px = 1;
    }
    face = (uint32_t)face_px * (uint32_t)face_px;
    panel = (uint32_t)panel_px * (uint32_t)panel_px;
    return face * 3u + panel;
}

uint32_t bot_face_rim_frame_cost(int panel_px, int rim_px)
{
    uint32_t bands;
    uint32_t ring;
    if (panel_px < 1) {
        panel_px = 1;
    }
    if (rim_px < 1) {
        rim_px = 1;
    }
    bands = (uint32_t)panel_px * (uint32_t)rim_px * 4u;
    ring = (uint32_t)panel_px * 4u * (uint32_t)rim_px;
    return bands + ring;
}

int bot_face_rim_bands(int panel_px, int rim_px, bot_face_band_t out[4])
{
    if (out == NULL || panel_px <= 0 || rim_px <= 0) {
        return -1;
    }
    if (rim_px * 2 > panel_px) {
        rim_px = panel_px / 2;
    }
    out[0].x = 0;
    out[0].y = 0;
    out[0].w = panel_px;
    out[0].h = rim_px;
    out[1].x = 0;
    out[1].y = panel_px - rim_px;
    out[1].w = panel_px;
    out[1].h = rim_px;
    out[2].x = 0;
    out[2].y = rim_px;
    out[2].w = rim_px;
    out[2].h = panel_px - rim_px * 2;
    out[3].x = panel_px - rim_px;
    out[3].y = rim_px;
    out[3].w = rim_px;
    out[3].h = panel_px - rim_px * 2;
    return 4;
}

int bot_face_rim_build(uint8_t *cov, uint8_t *inset, uint16_t *deg, uint32_t *idx, int cap, int size, int width)
{
    int n = 0;
    float c;
    float outer;
    if (cov == NULL || inset == NULL || deg == NULL || idx == NULL || cap < 0 || size <= 0 || width <= 0) {
        return -1;
    }
    c = (float)size * 0.5f;
    outer = c;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float dx = (float)x + 0.5f - c;
            float dy = (float)y + 0.5f - c;
            float d = sqrtf(dx * dx + dy * dy);
            float edge = outer + 0.5f - d;
            float inner = d - (outer - (float)width) + 0.5f;
            int v;
            int i = y * size + x;
            if (edge < 0.0f) {
                edge = 0.0f;
            }
            if (edge > 1.0f) {
                edge = 1.0f;
            }
            if (inner < 0.0f) {
                inner = 0.0f;
            }
            if (inner > 1.0f) {
                inner = 1.0f;
            }
            v = (int)(edge * inner * 255.0f + 0.5f);
            cov[i] = (uint8_t)v;
            if (v <= 0) {
                continue;
            }
            if (n >= cap) {
                return -1;
            }
            idx[n] = (uint32_t)i;
            inset[n] = (uint8_t)(outer - d);
            {
                float ang = atan2f(dx, -dy) * 57.2957795f;
                int a = (int)(ang + 0.5f);
                if (a < 0) {
                    a += 360;
                }
                if (a >= 360) {
                    a -= 360;
                }
                deg[n] = (uint16_t)a;
            }
            n++;
        }
    }
    return n;
}

void bot_face_rim_paint(uint8_t *dst, const uint32_t *idx, const uint8_t *cov, const uint8_t *inset,
                        const uint16_t *deg, int n, int width, int opa, int think_deg)
{
    if (dst == NULL || idx == NULL || cov == NULL || inset == NULL || deg == NULL || n <= 0) {
        return;
    }
    if (opa < 0) {
        opa = 0;
    }
    if (opa > 255) {
        opa = 255;
    }
    if (width < 1) {
        width = 1;
    }
    for (int k = 0; k < n; k++) {
        uint32_t i = idx[k];
        int v = cov[i];
        if (inset[k] >= (uint8_t)width) {
            dst[i] = 0;
            continue;
        }
        if (think_deg >= 0) {
            int delta = (int)deg[k] - think_deg;
            if (delta < 0) {
                delta += 360;
            }
            if (delta > BOT_FACE_THINK_SPAN) {
                v = v / 5;
            }
        }
        dst[i] = (uint8_t)((v * opa + 127) / 255);
    }
}
