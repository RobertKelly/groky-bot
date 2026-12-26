#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "face_vec_raster.h"

bool face_ppa_init(int w, int h);
bool face_ppa_ready(void);
bool face_ppa_blend(void *fb, size_t fb_bytes, const uint8_t *a8, fvx_rect_t region, uint32_t fg_rgb,
                    uint32_t bg_rgb);
