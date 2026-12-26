#include "afe_pcm.h"

const int16_t *afe_pcm_frame(const int16_t *data, const int16_t *raw_data, int trigger_channel_id, int samples)
{
    if (raw_data != NULL && trigger_channel_id > 0 && samples > 0) {
        return raw_data;
    }
    return data;
}
