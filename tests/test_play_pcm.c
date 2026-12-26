#include "play_pcm.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

static void put_s16(uint8_t *dst, int16_t sample)
{
    dst[0] = (uint8_t)(sample & 0xff);
    dst[1] = (uint8_t)((sample >> 8) & 0xff);
}

static void test_split_odd_chunks_stay_in_order(void)
{
    uint8_t first[5];
    uint8_t second[4];
    int16_t out[8];
    size_t n;
    put_s16(first, 1);
    put_s16(first + 2, 2);
    first[4] = 0xff;
    put_s16(second, 3);
    put_s16(second + 2, 4);
    n = play_pcm_mono(first, sizeof(first), 1, out, 8);
    expect("odd chunk yields two samples", n == 2);
    n += play_pcm_mono(second, sizeof(second), 1, out + n, 8 - n);
    expect("four samples in order", n == 4 && out[0] == 1 && out[1] == 2 && out[2] == 3 && out[3] == 4);
}

static void test_stereo_keeps_the_first_channel(void)
{
    uint8_t raw[8];
    int16_t out[4];
    size_t n;
    put_s16(raw, 10);
    put_s16(raw + 2, 99);
    put_s16(raw + 4, 11);
    put_s16(raw + 6, 98);
    n = play_pcm_mono(raw, sizeof(raw), 2, out, 4);
    expect("stereo is left channel in order", n == 2 && out[0] == 10 && out[1] == 11);
}

static void test_jump_across_chunks(void)
{
    int16_t a[] = {0, 100};
    int16_t b[] = {32767, -32768};
    play_jump_t jump;
    memset(&jump, 0, sizeof(jump));
    play_jump_update(&jump, a, 2);
    play_jump_update(&jump, b, 2);
    expect("two samples are clipped", jump.clipped == 2);
    expect("largest jump crosses the chunks", jump.max_jump == 65535);
}

static int max_jump(const int16_t *pcm, size_t n)
{
    size_t i;
    int best = 0;
    for (i = 1; i < n; i++) {
        int jump = (int)pcm[i] - (int)pcm[i - 1];
        if (jump < 0) {
            jump = -jump;
        }
        if (jump > best) {
            best = jump;
        }
    }
    return best;
}

static void test_odd_pieces_reassemble(void)
{
    enum { N = 37000 };
    uint8_t *src = malloc(N);
    uint8_t *out = malloc(N + 8);
    int16_t *got = malloc((N / 2) * sizeof(int16_t));
    int16_t *expect_pcm = malloc((N / 2) * sizeof(int16_t));
    ws_pcm_carry_t carry;
    size_t off = 0;
    size_t produced = 0;
    size_t i;
    int source_jump;
    static const size_t cuts[] = {1, 4095, 4097, 3, 100, 4096, 2, 4095, 7};
    expect("buffers", src && out && got && expect_pcm);
    if (src == NULL || out == NULL || got == NULL || expect_pcm == NULL) {
        free(src);
        free(out);
        free(got);
        free(expect_pcm);
        return;
    }
    for (i = 0; i < N / 2; i++) {
        int16_t sample = (int16_t)(sin(i * 0.07) * 12000.0 + (int)(i % 400) - 200);
        src[i * 2] = (uint8_t)(sample & 0xff);
        src[i * 2 + 1] = (uint8_t)((sample >> 8) & 0xff);
        expect_pcm[i] = sample;
    }
    source_jump = max_jump(expect_pcm, N / 2);
    memset(&carry, 0, sizeof(carry));
    i = 0;
    while (off < N) {
        size_t n = cuts[i % (sizeof(cuts) / sizeof(cuts[0]))];
        size_t chunk;
        int start;
        int fin;
        if (n > N - off) {
            n = N - off;
        }
        start = off == 0;
        fin = off + n >= N;
        chunk = ws_pcm_feed(&carry, src + off, n, start, fin, out + produced, (N + 8) - produced);
        produced += chunk;
        off += n;
        i++;
    }
    expect("odd pieces were seen", carry.odd_pieces > 0);
    expect("carry joins happened", carry.joins > 0);
    expect("no leftover on an even message", carry.leftover_drops == 0 && carry.has_carry == 0);
    expect("every byte came back", produced == N);
    expect("samples match", produced == N && memcmp(out, src, N) == 0);
    for (i = 0; i < produced / 2; i++) {
        got[i] = (int16_t)(out[i * 2] | (out[i * 2 + 1] << 8));
    }
    expect("assembled jump stays within the source",
           produced == N && max_jump(got, produced / 2) <= source_jump);
    free(src);
    free(out);
    free(got);
    free(expect_pcm);
}

static void test_carry_does_not_leak(void)
{
    uint8_t first[] = {0x01, 0x00, 0x02};
    uint8_t second[] = {0x03, 0x00, 0x04, 0x00};
    uint8_t out[8];
    ws_pcm_carry_t carry;
    size_t n;
    memset(&carry, 0, sizeof(carry));
    n = ws_pcm_feed(&carry, first, sizeof(first), 1, 1, out, sizeof(out));
    expect("odd message plays the whole samples", n == 2 && out[0] == 0x01 && out[1] == 0x00);
    expect("fin drops the leftover byte", carry.leftover_drops == 1 && carry.has_carry == 0);
    n = ws_pcm_feed(&carry, second, sizeof(second), 1, 1, out, sizeof(out));
    expect("next message is not shifted", n == 4 && out[0] == 0x03 && out[1] == 0x00 &&
                                              out[2] == 0x04 && out[3] == 0x00);
}

int main(void)
{
    test_split_odd_chunks_stay_in_order();
    test_stereo_keeps_the_first_channel();
    test_jump_across_chunks();
    test_odd_pieces_reassemble();
    test_carry_does_not_leak();
    if (g_failed) {
        fprintf(stderr, "%d play pcm checks failed\n", g_failed);
        return 1;
    }
    printf("play pcm checks passed\n");
    return 0;
}
