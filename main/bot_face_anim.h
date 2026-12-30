#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BOT_FACE_ANIM_MS 33
#define BOT_FACE_CROSSFADE_MS 160
#define BOT_FACE_RIM_MAX_PX 12
#define BOT_FACE_THINK_SPAN 72

typedef struct {
    int x;
    int y;
    int w;
    int h;
} bot_face_band_t;

bool bot_face_anim_due(int64_t now_ms, int64_t last_ms);
int bot_face_rim_width(int voice_state, unsigned level);
int bot_face_rim_opa(int voice_state, unsigned level, int64_t now_ms);
int bot_face_think_deg(int64_t now_ms);
uint32_t bot_face_level_listen(unsigned mic_permille);
uint32_t bot_face_level_speak(int rms);
uint32_t bot_face_scaled_frame_cost(int face_px, int panel_px);
uint32_t bot_face_rim_frame_cost(int panel_px, int rim_px);
int bot_face_rim_bands(int panel_px, int rim_px, bot_face_band_t out[4]);
int bot_face_rim_build(uint8_t *cov, uint8_t *inset, uint16_t *deg, uint32_t *idx, int cap, int size, int width);
void bot_face_rim_paint(uint8_t *dst, const uint32_t *idx, const uint8_t *cov, const uint8_t *inset,
                        const uint16_t *deg, int n, int width, int opa, int think_deg);

#ifdef __cplusplus
}
#endif
