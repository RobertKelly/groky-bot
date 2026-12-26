#include "uplink_gain.h"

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

/* Constant amplitude is the RMS. 41 is about -58 dBFS. */
static void fill_rms(int16_t *pcm, size_t n, int amp)
{
    size_t i;
    for (i = 0; i < n; i++) {
        pcm[i] = (i & 1) ? (int16_t)(-amp) : (int16_t)amp;
    }
}

static float rms_of(const int16_t *pcm, size_t n)
{
    size_t i;
    double sum = 0.0;
    for (i = 0; i < n; i++) {
        double s = (double)pcm[i];
        sum += s * s;
    }
    return (float)sqrt(sum / (double)n);
}

static void test_quiet_speech_reaches_target(void)
{
    enum { N = 16000 };
    int16_t *pcm = malloc(N * sizeof(int16_t));
    uplink_gain_t gain;
    float tail;
    float db;
    expect("buffer", pcm != NULL);
    if (pcm == NULL) {
        return;
    }
    fill_rms(pcm, N, 41);
    uplink_gain_reset(&gain);
    uplink_gain_process(&gain, pcm, N);
    tail = uplink_rms_dbfs(pcm + N - 3200, 3200);
    db = uplink_rms_dbfs(pcm, N);
    printf("quiet speech tail %.1f dBFS whole %.1f dBFS gain %.1f dB\n",
           tail, db, uplink_gain_db(&gain));
    expect("tail between -32 and -20 dBFS", tail > -32.0f && tail < -20.0f);
    expect("whole utterance between -32 and -20 dBFS", db > -32.0f && db < -20.0f);
    expect("gain stays within 0 to 30 dB",
           uplink_gain_db(&gain) >= UPLINK_MIN_GAIN_DB - 0.1f &&
               uplink_gain_db(&gain) <= UPLINK_MAX_GAIN_DB + 0.1f);
    free(pcm);
}

static void test_idle_hiss_stays_under_gate(void)
{
    enum { N = 8000 };
    int16_t *pcm = malloc(N * sizeof(int16_t));
    uplink_gain_t gain;
    float out_rms;
    expect("idle buffer", pcm != NULL);
    if (pcm == NULL) {
        return;
    }
    fill_rms(pcm, N, 41);
    uplink_gain_reset(&gain);
    uplink_gain_process(&gain, pcm, N);
    fill_rms(pcm, N, 4);
    uplink_gain_process(&gain, pcm, N);
    out_rms = rms_of(pcm, N);
    printf("idle after speech rms %.2f gate %.1f\n", out_rms, UPLINK_GATE_RMS);
    expect("idle rms 4 is not boosted above the gate", out_rms < UPLINK_GATE_RMS);
    expect("idle stays near rms 4", out_rms < 8.0f);
    free(pcm);
}

static void test_full_scale_does_not_wrap(void)
{
    enum { N = 16000, HOT = 320 };
    int16_t *pcm = malloc(N * sizeof(int16_t));
    int16_t hot[HOT];
    uplink_gain_t gain;
    size_t i;
    int wrapped = 0;
    expect("hot buffer", pcm != NULL);
    if (pcm == NULL) {
        return;
    }
    fill_rms(pcm, N, 41);
    uplink_gain_reset(&gain);
    uplink_gain_process(&gain, pcm, N);
    for (i = 0; i < HOT; i++) {
        if (i == 0) {
            hot[i] = 20000;
        } else if (i & 1) {
            hot[i] = -32768;
        } else {
            hot[i] = 32767;
        }
    }
    uplink_gain_process(&gain, hot, HOT);
    if (hot[0] != 32767) {
        wrapped = 1;
    }
    for (i = 1; i < HOT; i++) {
        int16_t want = (i & 1) ? (int16_t)-32768 : (int16_t)32767;
        if (hot[i] != want) {
            wrapped = 1;
        }
    }
    expect("full-scale input saturates instead of wrapping", !wrapped);
    free(pcm);
}

static void test_quiet_desk_speech_keeps_gain(void)
{
    enum { SYL = 3200, GAP = 2400, BLOCK = 160 };
    int16_t syl[SYL];
    int16_t gap[GAP];
    int16_t first[BLOCK];
    uplink_gain_t gain;
    int cycle;
    float gap_end_db = 0.0f;
    expect("gate is 10", UPLINK_GATE_RMS == 10.0f);
    expect("gate sits well above the rms 2-4 idle floor", UPLINK_GATE_RMS >= 2.0f * 4.0f);
    expect("gate sits below rms 18 desk speech", UPLINK_GATE_RMS < 18.0f);
    expect("below-gate decay is 0.95", UPLINK_GATE_DECAY == 0.95f);
    uplink_gain_reset(&gain);
    for (cycle = 0; cycle < 6; cycle++) {
        fill_rms(syl, SYL, 24);
        uplink_gain_process(&gain, syl, SYL);
        fill_rms(gap, GAP, 3);
        uplink_gain_process(&gain, gap, GAP);
        gap_end_db = uplink_gain_db(&gain);
    }
    printf("desk speech gain after a 150 ms gap %.1f dB\n", gap_end_db);
    expect("gain does not collapse to 0 dB between syllables", gap_end_db > 10.0f);
    fill_rms(first, BLOCK, 24);
    uplink_gain_process(&gain, first, BLOCK);
    expect("next syllable starts with makeup gain", rms_of(first, BLOCK) > 24.0f * 3.0f);
    fill_rms(gap, GAP, 3);
    uplink_gain_process(&gain, gap, GAP);
    expect("idle gap is never boosted", rms_of(gap, GAP) <= 3.0f);
}

static void test_hold_does_not_boost_playback_echo(void)
{
    enum { N = 3200 };
    int16_t pcm[N];
    int16_t held[N];
    uplink_gain_t gain;
    fill_rms(pcm, N, 41);
    uplink_gain_reset(&gain);
    uplink_gain_process(&gain, pcm, N);
    expect("speech built makeup gain", uplink_gain_db(&gain) > 10.0f);
    fill_rms(held, N, 900);
    uplink_gain_hold(&gain, held, N);
    expect("hold leaves playback echo unboosted", rms_of(held, N) > 890.0f && rms_of(held, N) < 910.0f);
    expect("hold keeps the stored makeup gain", uplink_gain_db(&gain) > 10.0f);
    fill_rms(pcm, N, 41);
    uplink_gain_process(&gain, pcm, N);
    expect("listening after hold still boosts quiet speech", rms_of(pcm + N - 1600, 1600) > 41.0f * 2.0f);
}

static void test_rms_12_speech_is_boosted(void)
{
    enum { N = 16000 };
    int16_t *pcm = malloc(N * sizeof(int16_t));
    uplink_gain_t gain;
    expect("rms 12 buffer", pcm != NULL);
    if (pcm == NULL) {
        return;
    }
    fill_rms(pcm, N, 12);
    uplink_gain_reset(&gain);
    uplink_gain_process(&gain, pcm, N);
    expect("rms 12 speech gets makeup gain", uplink_gain_db(&gain) > 20.0f && rms_of(pcm + N - 3200, 3200) > 12.0f * 10.0f);
    free(pcm);
}

int main(void)
{
    test_quiet_speech_reaches_target();
    test_quiet_desk_speech_keeps_gain();
    test_hold_does_not_boost_playback_echo();
    test_rms_12_speech_is_boosted();
    test_idle_hiss_stays_under_gate();
    test_full_scale_does_not_wrap();
    if (g_failed) {
        fprintf(stderr, "%d uplink gain checks failed\n", g_failed);
        return 1;
    }
    printf("uplink gain checks passed\n");
    return 0;
}
