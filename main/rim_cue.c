#include "rim_cue.h"

#include <stddef.h>

static int norm(int deg)
{
    return ((deg % 360) + 360) % 360;
}

static int tri(int64_t now_ms, int period_ms)
{
    if (period_ms <= 0) {
        return 0;
    }
    int64_t ph = now_ms % period_ms;
    if (ph < 0) {
        ph += period_ms;
    }
    int half = period_ms / 2;
    if (ph < half) {
        return (int)(ph * 1000 / half);
    }
    return (int)((period_ms - ph) * 1000 / (period_ms - half));
}

rim_arc_t rim_cue_volume(int volume)
{
    rim_arc_t arc;
    if (volume < 0) {
        volume = 0;
    }
    if (volume > 100) {
        volume = 100;
    }
    int span = RIM_VOL_SPAN_DEG * volume / 100;
    arc.end = RIM_VOL_BOTTOM_DEG;
    arc.start = norm(RIM_VOL_BOTTOM_DEG - span);
    return arc;
}

rim_arc_t rim_cue_volume_track(void)
{
    rim_arc_t arc = {norm(RIM_VOL_BOTTOM_DEG - RIM_VOL_SPAN_DEG), RIM_VOL_BOTTOM_DEG};
    return arc;
}

rim_arc_t rim_cue_fill(int permille)
{
    rim_arc_t arc;
    if (permille < 0) {
        permille = 0;
    }
    if (permille > 1000) {
        permille = 1000;
    }
    arc.start = RIM_TOP_DEG;
    arc.end = RIM_TOP_DEG + 360 * permille / 1000;
    if (permille >= 1000) {
        arc.end = RIM_TOP_DEG + 359;
    }
    arc.end = norm(arc.end);
    return arc;
}

int rim_cue_ring_opa(int64_t now_ms, bool reduced_motion)
{
    if (reduced_motion) {
        return 200;
    }
    int opa = 60 + tri(now_ms, RIM_RING_PULSE_MS) * 190 / 1000;
    return opa & ~7;
}

int rim_cue_ring_opa_paced(int64_t now_ms, bool reduced_motion)
{
    if (reduced_motion) {
        return 200;
    }
    int64_t step = now_ms / RIM_RING_STEP_MS;
    if (now_ms < 0 && now_ms % RIM_RING_STEP_MS != 0) {
        step--;
    }
    return rim_cue_ring_opa(step * RIM_RING_STEP_MS, false);
}

void rim_cue_shown(const face_rim_view_t *view, rim_cue_shown_t *out)
{
    if (out == NULL) {
        return;
    }
    out->volume = false;
    out->hold = false;
    out->ring = false;
    out->ota = false;
    out->clock = false;
    if (view == NULL) {
        return;
    }
    out->volume = view->volume_alpha > 0;
    out->hold = view->hold_permille > 0;
    out->ring = view->ringing;
    out->ota = view->ota_permille >= 0;
    out->clock = view->clock_mode != RIM_CLOCK_HIDDEN;
}

bool rim_cue_shown_any(const rim_cue_shown_t *shown)
{
    if (shown == NULL) {
        return false;
    }
    return shown->volume || shown->hold || shown->ring || shown->ota || shown->clock;
}
