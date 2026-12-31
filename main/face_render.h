#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void face_render_note(int render_ms, int64_t now_ms);
void face_render_note_inv(int inv, int idle, int64_t now_ms);
void face_render_stats(int *render_ms, int *fps);
int face_render_idle_inv(int64_t now_ms);

#ifdef __cplusplus
}
#endif
