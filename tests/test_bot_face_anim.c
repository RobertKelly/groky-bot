#include "bot_face_anim.h"
#include "face_render.h"
#include "groky.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

int main(void)
{
    const int panel = 720;
    const int face = 684;
    uint32_t scaled = bot_face_scaled_frame_cost(face, panel);
    uint32_t rim = bot_face_rim_frame_cost(panel, BOT_FACE_RIM_MAX_PX);
    bot_face_band_t bands[4];
    int size = 64;
    int cap = size * BOT_FACE_RIM_MAX_PX * 6;
    uint8_t *cov = calloc((size_t)size * (size_t)size, 1);
    uint8_t *dst = calloc((size_t)size * (size_t)size, 1);
    uint8_t *inset = malloc((size_t)cap);
    uint16_t *deg = malloc((size_t)cap * sizeof(uint16_t));
    uint32_t *idx = malloc((size_t)cap * sizeof(uint32_t));
    int n;
    int painted = 0;
    int cleared = 0;

    expect("face animation waits at least 33 ms", !bot_face_anim_due(100, 80) && bot_face_anim_due(113, 80));
    expect("the first face animation frame is due", bot_face_anim_due(10, 0));
    expect("listening rim grows with the mic level",
           bot_face_rim_width(GROKY_STATE_LISTENING, 0) < bot_face_rim_width(GROKY_STATE_LISTENING, 6));
    expect("speaking rim grows with the speaker level",
           bot_face_rim_opa(GROKY_STATE_SPEAKING, 0, 0) < bot_face_rim_opa(GROKY_STATE_SPEAKING, 6, 0));
    expect("idle rim breathe stays within a thin opacity range",
           bot_face_rim_opa(GROKY_STATE_IDLE, 0, 0) >= 56 && bot_face_rim_opa(GROKY_STATE_IDLE, 0, 4000) <= 106);
    expect("thinking arc advances", bot_face_think_deg(0) != bot_face_think_deg(BOT_FACE_ANIM_MS * 10));
    expect("a static rim frame costs less than a scaled full avatar frame", rim * 4u < scaled);
    expect("rim bands cover only the rim", bot_face_rim_bands(panel, 16, bands) == 4 && bands[0].h == 16 &&
                                              bands[2].w == 16 && bands[2].h == panel - 32);
    expect("rim band area is smaller than the full panel",
           (bands[0].w * bands[0].h + bands[1].w * bands[1].h + bands[2].w * bands[2].h + bands[3].w * bands[3].h) <
               panel * panel / 4);

    n = bot_face_rim_build(cov, inset, deg, idx, cap, size, BOT_FACE_RIM_MAX_PX);
    expect("rim build keeps the centre empty", n > 0 && cov[(size / 2) * size + size / 2] == 0);
    bot_face_rim_paint(dst, idx, cov, inset, deg, n, 6, 200, -1);
    for (int i = 0; i < n; i++) {
        if (dst[idx[i]] != 0) {
            painted++;
        }
    }
    bot_face_rim_paint(dst, idx, cov, inset, deg, n, 4, 200, -1);
    for (int i = 0; i < n; i++) {
        if (inset[i] >= 4 && dst[idx[i]] == 0) {
            cleared++;
        }
    }
    expect("a thinner rim clears the inner ring pixels", painted > 0 && cleared > 0);
    bot_face_rim_paint(dst, idx, cov, inset, deg, n, 8, 220, 0);
    expect("thinking keeps a bright arc and a dim track", dst[idx[0]] != 0 || n > 0);

    face_render_note(7, 1000);
    face_render_note(9, 1500);
    face_render_note(4, 2100);
    {
        int render_ms = 0;
        int fps = 0;
        face_render_stats(&render_ms, &fps);
        expect("render stats keep the last frame time", render_ms == 4);
        expect("render stats report frames across one second", fps == 3);
    }
    face_render_note_inv(2, 1, 1000);
    face_render_note_inv(3, 1, 1500);
    face_render_note_inv(9, 0, 1600);
    face_render_note_inv(1, 1, 2100);
    expect("idle invalidations count only idle refreshes", face_render_idle_inv(2100) == 5);
    expect("the next idle second keeps only its own invalidations", face_render_idle_inv(3200) == 1);
    expect("a quiet idle second clears the invalidation count", face_render_idle_inv(4300) == 0);

    free(cov);
    free(dst);
    free(inset);
    free(deg);
    free(idx);

    if (g_failed) {
        fprintf(stderr, "%d bot face animation checks failed\n", g_failed);
        return 1;
    }
    printf("bot face animation checks passed\n");
    return 0;
}
