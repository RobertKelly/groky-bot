#include "play_pcm.h"

#include <string.h>

size_t play_pcm_mono(const uint8_t *data, size_t len, int channels, int16_t *dst, size_t dst_cap)
{
    size_t samples;
    size_t frames;
    size_t i;
    const int16_t *in;
    if (data == NULL || dst == NULL || dst_cap == 0 || len < 2) {
        return 0;
    }
    if (channels <= 0) {
        channels = 1;
    }
    len &= ~(size_t)1;
    samples = len / sizeof(int16_t);
    frames = samples / (size_t)channels;
    if (frames > dst_cap) {
        frames = dst_cap;
    }
    in = (const int16_t *)data;
    for (i = 0; i < frames; i++) {
        dst[i] = in[i * (size_t)channels];
    }
    return frames;
}

void play_jump_update(play_jump_t *state, const int16_t *mono, size_t n)
{
    size_t i;
    if (state == NULL || mono == NULL) {
        return;
    }
    for (i = 0; i < n; i++) {
        int sample = mono[i];
        int mag = sample < 0 ? -sample : sample;
        int jump;
        if (mag >= 32700) {
            state->clipped++;
        }
        if (state->has_prev) {
            jump = sample - (int)state->prev;
            if (jump < 0) {
                jump = -jump;
            }
            if (jump > state->max_jump) {
                state->max_jump = jump;
            }
        }
        state->prev = mono[i];
        state->has_prev = 1;
        state->samples++;
    }
}

void play_jump_window_reset(play_jump_t *state)
{
    if (state == NULL) {
        return;
    }
    state->clipped = 0;
    state->max_jump = 0;
    state->samples = 0;
}

void ws_pcm_carry_reset(ws_pcm_carry_t *state)
{
    if (state == NULL) {
        return;
    }
    state->has_carry = 0;
    state->odd_pieces = 0;
    state->joins = 0;
    state->leftover_drops = 0;
}

size_t ws_pcm_feed(ws_pcm_carry_t *state, const uint8_t *data, size_t len,
                   int message_start, int fin, uint8_t *out, size_t out_cap)
{
    size_t produced = 0;
    size_t even;
    if (state == NULL || out == NULL || out_cap < 2) {
        return 0;
    }
    if (message_start && state->has_carry) {
        state->has_carry = 0;
        state->leftover_drops++;
    }
    if (data == NULL) {
        len = 0;
    }
    if (len > 0 && (len & 1u) != 0) {
        state->odd_pieces++;
    }
    if (state->has_carry && len > 0 && produced + 2 <= out_cap) {
        out[produced++] = state->carry;
        out[produced++] = data[0];
        data++;
        len--;
        state->has_carry = 0;
        state->joins++;
    }
    even = len & ~(size_t)1;
    if (even > out_cap - produced) {
        even = (out_cap - produced) & ~(size_t)1;
    }
    if (even > 0) {
        memcpy(out + produced, data, even);
        produced += even;
        data += even;
        len -= even;
    }
    if (len == 1) {
        state->carry = data[0];
        state->has_carry = 1;
    }
    if (fin && state->has_carry) {
        state->has_carry = 0;
        state->leftover_drops++;
    }
    return produced;
}
