#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#include "rim_cue.h"

void face_rim_init(lv_obj_t *screen);
void face_rim_paint(const face_rim_view_t *view);
