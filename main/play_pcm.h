#pragma once

#include <stddef.h>
#include <stdint.h>

/* Interleaved PCM16 to mono. A trailing odd byte is ignored so the next
 * chunk stays aligned. channels <= 0 is treated as 1. Returns the number
 * of mono samples written, at most dst_cap. */
size_t play_pcm_mono(const uint8_t *data, size_t len, int channels, int16_t *dst, size_t dst_cap);

typedef struct {
    int16_t prev;
    int has_prev;
    uint32_t clipped;
    int max_jump;
    uint32_t samples;
} play_jump_t;

void play_jump_update(play_jump_t *state, const int16_t *mono, size_t n);
void play_jump_window_reset(play_jump_t *state);

/* One binary websocket message may arrive in odd-length pieces. A leftover
 * byte is joined to the next piece of the same message. A new message, or
 * fin with a byte left over, drops that byte instead of shifting the next
 * message. out_cap must be at least len + 1. Returns an even byte count. */
typedef struct {
    uint8_t carry;
    int has_carry;
    uint32_t odd_pieces;
    uint32_t joins;
    uint32_t leftover_drops;
} ws_pcm_carry_t;

void ws_pcm_carry_reset(ws_pcm_carry_t *state);
size_t ws_pcm_feed(ws_pcm_carry_t *state, const uint8_t *data, size_t len,
                   int message_start, int fin, uint8_t *out, size_t out_cap);
