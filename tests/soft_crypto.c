/* Small portable AES-256-GCM and SHA-256 for host tests only.
 * Straight from FIPS 197, NIST SP 800-38D and FIPS 180-4; written for
 * clarity, not speed or side-channel resistance. Public domain. */
#include "soft_crypto.h"

#include <string.h>

/* ---- SHA-256 ---------------------------------------------------------- */

static const uint32_t K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_block(uint32_t h[8], const uint8_t b[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)b[4 * i] << 24) | ((uint32_t)b[4 * i + 1] << 16) |
               ((uint32_t)b[4 * i + 2] << 8) | b[4 * i + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], bb = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = hh + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & bb) ^ (a & c) ^ (bb & c));
        hh = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = bb;
        bb = a;
        a = t1 + t2;
    }
    h[0] += a;
    h[1] += bb;
    h[2] += c;
    h[3] += d;
    h[4] += e;
    h[5] += f;
    h[6] += g;
    h[7] += hh;
}

void soft_sha256(const uint8_t *in, size_t len, uint8_t out[32])
{
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    size_t full = len / 64;
    for (size_t i = 0; i < full; i++) {
        sha256_block(h, in + 64 * i);
    }
    uint8_t tail[128];
    size_t rest = len - 64 * full;
    memset(tail, 0, sizeof(tail));
    if (rest) {
        memcpy(tail, in + 64 * full, rest);
    }
    tail[rest] = 0x80;
    size_t tl = rest + 1 + 8 <= 64 ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) {
        tail[tl - 1 - i] = (uint8_t)(bits >> (8 * i));
    }
    sha256_block(h, tail);
    if (tl == 128) {
        sha256_block(h, tail + 64);
    }
    for (int i = 0; i < 8; i++) {
        out[4 * i] = (uint8_t)(h[i] >> 24);
        out[4 * i + 1] = (uint8_t)(h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(h[i] >> 8);
        out[4 * i + 3] = (uint8_t)h[i];
    }
}

/* ---- AES-256 (encrypt only; GCM never needs the inverse) -------------- */

static uint8_t SBOX[256];

static uint8_t xt(uint8_t x)
{
    return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0));
}

static void sbox_init(void)
{
    if (SBOX[0] == 0x63) {
        return;
    }
    /* p walks GF(2^8)* by 3, q by 1/3; affine map of the inverse. */
    uint8_t p = 1, q = 1;
    do {
        p = (uint8_t)(p ^ (p << 1) ^ ((p & 0x80) ? 0x1b : 0));
        q ^= (uint8_t)(q << 1);
        q ^= (uint8_t)(q << 2);
        q ^= (uint8_t)(q << 4);
        if (q & 0x80) {
            q ^= 0x09;
        }
        uint8_t x = (uint8_t)(q ^ ((q << 1) | (q >> 7)) ^ ((q << 2) | (q >> 6)) ^
                              ((q << 3) | (q >> 5)) ^ ((q << 4) | (q >> 4)));
        SBOX[p] = x ^ 0x63;
    } while (p != 1);
    SBOX[0] = 0x63;
}

static void aes256_expand(const uint8_t key[32], uint8_t rk[240])
{
    sbox_init();
    memcpy(rk, key, 32);
    uint8_t rcon = 1;
    for (int i = 8; i < 60; i++) {
        uint8_t t[4];
        memcpy(t, rk + 4 * (i - 1), 4);
        if (i % 8 == 0) {
            uint8_t u = t[0];
            t[0] = (uint8_t)(SBOX[t[1]] ^ rcon);
            t[1] = SBOX[t[2]];
            t[2] = SBOX[t[3]];
            t[3] = SBOX[u];
            rcon = xt(rcon);
        } else if (i % 8 == 4) {
            for (int j = 0; j < 4; j++) {
                t[j] = SBOX[t[j]];
            }
        }
        for (int j = 0; j < 4; j++) {
            rk[4 * i + j] = rk[4 * (i - 8) + j] ^ t[j];
        }
    }
}

static void aes256_block(const uint8_t rk[240], const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16];
    for (int i = 0; i < 16; i++) {
        s[i] = in[i] ^ rk[i];
    }
    for (int r = 1; r <= 14; r++) {
        uint8_t t[16];
        for (int i = 0; i < 16; i++) {
            t[i] = SBOX[s[i]];
        }
        /* ShiftRows: column-major state, row r shifts left by r. */
        for (int c = 0; c < 4; c++) {
            for (int row = 0; row < 4; row++) {
                s[4 * c + row] = t[4 * ((c + row) % 4) + row];
            }
        }
        if (r != 14) {
            for (int c = 0; c < 4; c++) {
                uint8_t *col = s + 4 * c;
                uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
                uint8_t all = a0 ^ a1 ^ a2 ^ a3;
                col[0] ^= all ^ xt(a0 ^ a1);
                col[1] ^= all ^ xt(a1 ^ a2);
                col[2] ^= all ^ xt(a2 ^ a3);
                col[3] ^= all ^ xt(a3 ^ a0);
            }
        }
        for (int i = 0; i < 16; i++) {
            s[i] ^= rk[16 * r + i];
        }
    }
    memcpy(out, s, 16);
}

/* ---- GCM -------------------------------------------------------------- */

static void gf_mul(uint8_t x[16], const uint8_t h[16])
{
    uint8_t z[16] = {0};
    uint8_t v[16];
    memcpy(v, h, 16);
    for (int i = 0; i < 128; i++) {
        if (x[i / 8] & (0x80 >> (i % 8))) {
            for (int j = 0; j < 16; j++) {
                z[j] ^= v[j];
            }
        }
        int lsb = v[15] & 1;
        for (int j = 15; j > 0; j--) {
            v[j] = (uint8_t)((v[j] >> 1) | (v[j - 1] << 7));
        }
        v[0] >>= 1;
        if (lsb) {
            v[0] ^= 0xe1;
        }
    }
    memcpy(x, z, 16);
}

static void ghash_update(uint8_t y[16], const uint8_t h[16], const uint8_t *d, size_t n)
{
    while (n > 0) {
        size_t k = n < 16 ? n : 16;
        for (size_t i = 0; i < k; i++) {
            y[i] ^= d[i];
        }
        gf_mul(y, h);
        d += k;
        n -= k;
    }
}

static void inc32(uint8_t ctr[16])
{
    for (int i = 15; i >= 12; i--) {
        if (++ctr[i] != 0) {
            break;
        }
    }
}

static void gcm_core(const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad, size_t aad_len,
                     const uint8_t *in, size_t len, uint8_t *out, bool enc, uint8_t tag[16])
{
    uint8_t rk[240];
    uint8_t h[16] = {0};
    uint8_t j0[16];
    uint8_t ctr[16];
    uint8_t y[16] = {0};
    aes256_expand(key, rk);
    aes256_block(rk, h, h);
    memcpy(j0, iv, 12);
    j0[12] = 0;
    j0[13] = 0;
    j0[14] = 0;
    j0[15] = 1;
    memcpy(ctr, j0, 16);
    ghash_update(y, h, aad, aad_len);
    if (!enc) {
        ghash_update(y, h, in, len);
    }
    for (size_t off = 0; off < len; off += 16) {
        uint8_t ks[16];
        inc32(ctr);
        aes256_block(rk, ctr, ks);
        size_t k = len - off < 16 ? len - off : 16;
        for (size_t i = 0; i < k; i++) {
            out[off + i] = in[off + i] ^ ks[i];
        }
    }
    if (enc) {
        ghash_update(y, h, out, len);
    }
    uint8_t lens[16];
    uint64_t ab = (uint64_t)aad_len * 8, cb = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) {
        lens[7 - i] = (uint8_t)(ab >> (8 * i));
        lens[15 - i] = (uint8_t)(cb >> (8 * i));
    }
    ghash_update(y, h, lens, 16);
    uint8_t ek[16];
    aes256_block(rk, j0, ek);
    for (int i = 0; i < 16; i++) {
        tag[i] = ek[i] ^ y[i];
    }
}

void soft_gcm_encrypt(const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad, size_t aad_len,
                      const uint8_t *in, size_t len, uint8_t *out, uint8_t tag[16])
{
    gcm_core(key, iv, aad, aad_len, in, len, out, true, tag);
}

int soft_gcm_decrypt(const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad, size_t aad_len,
                     const uint8_t *in, size_t len, const uint8_t tag[16], uint8_t *out)
{
    uint8_t want[16];
    gcm_core(key, iv, aad, aad_len, in, len, out, false, want);
    uint8_t diff = 0;
    for (int i = 0; i < 16; i++) {
        diff |= want[i] ^ tag[i];
    }
    return diff == 0 ? 0 : -1;
}
