#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void face_render_note(int render_ms, int64_t now_ms);
void face_render_stats(int *render_ms, int *fps);

#ifdef __cplusplus
}
#endif
