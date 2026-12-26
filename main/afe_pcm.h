#pragma once

#include <stddef.h>
#include <stdint.h>

const int16_t *afe_pcm_frame(const int16_t *data, const int16_t *raw_data, int raw_channels, int trigger_channel_id,
                             int samples, int16_t *mono, int mono_cap);
