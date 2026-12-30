#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

uint16_t bot_avatar_rgb565(unsigned r, unsigned g, unsigned b);
size_t bot_avatar_bytes(int px);
bool bot_avatar_decode(const uint8_t *src, size_t src_len, uint8_t *dst, int dst_px);
void bot_avatar_placeholder(uint8_t *dst, int dst_px, char letter);
uint16_t bot_avatar_ink(char letter);

#ifdef __cplusplus
}
#endif
