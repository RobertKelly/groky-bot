#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "rim_clock.h"

#define RIM_VOL_BOTTOM_DEG 60
#define RIM_VOL_SPAN_DEG 120
#define RIM_TOP_DEG 270
#define RIM_RING_PULSE_MS 500
#define RIM_RING_STEP_MS 132

typedef struct {
    int start;
    int end;
} rim_arc_t;

typedef struct {
    int64_t now_ms;
    uint32_t accent_rgb;
    bool reduced_motion;
    int volume;
    int volume_alpha;
    int hold_permille;
    bool ringing;
    int ota_permille;
    rim_clock_mode_t clock_mode;
    int hour, minute, second;
} face_rim_view_t;

typedef struct {
    bool volume;
    bool hold;
    bool ring;
    bool ota;
    bool clock;
} rim_cue_shown_t;

rim_arc_t rim_cue_volume(int volume);
rim_arc_t rim_cue_volume_track(void);
rim_arc_t rim_cue_fill(int permille);
int rim_cue_ring_opa(int64_t now_ms, bool reduced_motion);
int rim_cue_ring_opa_paced(int64_t now_ms, bool reduced_motion);
void rim_cue_shown(const face_rim_view_t *view, rim_cue_shown_t *out);
bool rim_cue_shown_any(const rim_cue_shown_t *shown);
