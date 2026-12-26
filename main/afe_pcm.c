#include "afe_pcm.h"

const int16_t *afe_pcm_frame(const int16_t *data, const int16_t *raw_data, int raw_channels, int trigger_channel_id,
                             int samples, int16_t *mono, int mono_cap)
{
    if (raw_data != NULL && raw_channels > 1 && trigger_channel_id > 0 && samples > 0 && mono != NULL &&
        samples <= mono_cap) {
        for (int i = 0; i < samples; i++) {
            mono[i] = raw_data[i * raw_channels];
        }
        return mono;
    }
    return data;
}
