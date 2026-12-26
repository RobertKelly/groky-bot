#pragma once

#include <stddef.h>
#include <stdint.h>

const int16_t *afe_pcm_frame(const int16_t *data, const int16_t *raw_data, int trigger_channel_id, int samples);
