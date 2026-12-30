#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

uint16_t bot_avatar_rgb565(unsigned r, unsigned g, unsigned b);
bool bot_avatar_decode(const uint8_t *src, size_t src_len, uint16_t *dst, int dst_px);
void bot_avatar_circle_mask(uint16_t *px, int n, uint16_t fill);
void bot_avatar_placeholder(uint16_t *dst, int dst_px, uint16_t fill, uint16_t ink, char letter);

#ifdef __cplusplus
}
#endif
