#pragma once

#include <stddef.h>
#include <stdint.h>

#define FACE_LEVEL_FLOOR 90
#define FACE_LEVEL_FULL 2600

int face_level_from_mean(int mean_abs);
void face_level_mic_feed(const int16_t *pcm, size_t samples);
int face_level_mic_permille(void);
unsigned face_level_mic_seq(void);
