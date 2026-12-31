#include "face_render.h"

#include <stddef.h>

static int s_render_ms;
static int s_fps;
static int s_frames;
static int64_t s_window_ms;
static int s_idle_inv;
static int s_idle_inv_acc;
static int64_t s_inv_window_ms;

void face_render_note(int render_ms, int64_t now_ms)
{
    if (render_ms < 0) {
        render_ms = 0;
    }
    s_render_ms = render_ms;
    if (s_window_ms == 0) {
        s_window_ms = now_ms;
        s_frames = 0;
    }
    s_frames++;
    if (now_ms - s_window_ms >= 1000) {
        s_fps = s_frames;
        s_frames = 0;
        s_window_ms = now_ms;
    }
}

void face_render_note_inv(int inv, int idle, int64_t now_ms)
{
    if (inv < 0) {
        inv = 0;
    }
    if (s_inv_window_ms == 0) {
        s_inv_window_ms = now_ms;
    }
    if (now_ms - s_inv_window_ms >= 1000) {
        s_idle_inv = s_idle_inv_acc;
        s_idle_inv_acc = 0;
        s_inv_window_ms = now_ms;
    }
    if (idle) {
        s_idle_inv_acc += inv;
    }
}

void face_render_stats(int *render_ms, int *fps)
{
    if (render_ms != NULL) {
        *render_ms = s_render_ms;
    }
    if (fps != NULL) {
        *fps = s_fps;
    }
}

int face_render_idle_inv(int64_t now_ms)
{
    if (s_inv_window_ms != 0 && now_ms - s_inv_window_ms >= 1000) {
        s_idle_inv = s_idle_inv_acc;
        s_idle_inv_acc = 0;
        s_inv_window_ms = now_ms;
    }
    return s_idle_inv;
}
