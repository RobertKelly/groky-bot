#pragma once

/* Host-test-only AES-256-GCM and SHA-256 (tests/soft_crypto.c). */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void soft_sha256(const uint8_t *in, size_t len, uint8_t out[32]);
void soft_gcm_encrypt(const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad, size_t aad_len,
                      const uint8_t *in, size_t len, uint8_t *out, uint8_t tag[16]);
int soft_gcm_decrypt(const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad, size_t aad_len,
                     const uint8_t *in, size_t len, const uint8_t tag[16], uint8_t *out);
