#include "uplink_gain.h"

#include <math.h>

#define UPLINK_BLOCK 160
#define UPLINK_ATTACK 0.75f
#define UPLINK_RELEASE 0.20f

void uplink_gain_reset(uplink_gain_t *gain)
{
    if (gain != NULL) {
        gain->gain_db = 0.0f;
    }
}

float uplink_gain_db(const uplink_gain_t *gain)
{
    if (gain == NULL) {
        return 0.0f;
    }
    return gain->gain_db;
}

int uplink_gain_db_x10(const uplink_gain_t *gain)
{
    float db = uplink_gain_db(gain);
    if (db >= 0.0f) {
        return (int)(db * 10.0f + 0.5f);
    }
    return (int)(db * 10.0f - 0.5f);
}

static int16_t saturate(float sample)
{
    if (sample >= 32767.0f) {
        return 32767;
    }
    if (sample <= -32768.0f) {
        return -32768;
    }
    return (int16_t)lrintf(sample);
}

static void apply_lin(int16_t *pcm, size_t n, float lin)
{
    size_t i;
    for (i = 0; i < n; i++) {
        pcm[i] = saturate((float)pcm[i] * lin);
    }
}

static void process_block(uplink_gain_t *gain, int16_t *pcm, size_t n)
{
    size_t i;
    double sum = 0.0;
    float rms;
    float lin;
    for (i = 0; i < n; i++) {
        double s = (double)pcm[i];
        sum += s * s;
    }
    rms = (float)sqrt(sum / (double)n);
    if (rms < UPLINK_GATE_RMS) {
        apply_lin(pcm, n, 1.0f);
        gain->gain_db *= UPLINK_GATE_DECAY;
        if (gain->gain_db < 0.05f) {
            gain->gain_db = 0.0f;
        }
        return;
    }
    lin = powf(10.0f, gain->gain_db / 20.0f);
    apply_lin(pcm, n, lin);
    {
        float dbfs = 20.0f * log10f(rms / 32768.0f);
        float desired = UPLINK_TARGET_DBFS - dbfs;
        float step;
        if (desired < UPLINK_MIN_GAIN_DB) {
            desired = UPLINK_MIN_GAIN_DB;
        }
        if (desired > UPLINK_MAX_GAIN_DB) {
            desired = UPLINK_MAX_GAIN_DB;
        }
        step = desired < gain->gain_db ? UPLINK_ATTACK : UPLINK_RELEASE;
        gain->gain_db += (desired - gain->gain_db) * step;
    }
}

void uplink_gain_process(uplink_gain_t *gain, int16_t *pcm, size_t n)
{
    if (gain == NULL || pcm == NULL || n == 0) {
        return;
    }
    while (n > 0) {
        size_t chunk = n < UPLINK_BLOCK ? n : UPLINK_BLOCK;
        process_block(gain, pcm, chunk);
        pcm += chunk;
        n -= chunk;
    }
}

void uplink_gain_hold(uplink_gain_t *gain, int16_t *pcm, size_t n)
{
    (void)pcm;
    (void)n;
    if (gain == NULL) {
        return;
    }
}

int uplink_level_dbfs_x10(uint64_t sum_sq, uint32_t n, bool *valid)
{
    double rms;
    double db;
    if (n == 0 || sum_sq == 0) {
        if (valid != NULL) {
            *valid = false;
        }
        return 0;
    }
    rms = sqrt((double)sum_sq / (double)n);
    db = 20.0 * log10(rms / 32768.0);
    if (valid != NULL) {
        *valid = true;
    }
    if (db >= 0.0) {
        return (int)(db * 10.0 + 0.5);
    }
    return (int)(db * 10.0 - 0.5);
}

float uplink_rms_dbfs(const int16_t *pcm, size_t n)
{
    size_t i;
    double sum = 0.0;
    double rms;
    if (pcm == NULL || n == 0) {
        return -120.0f;
    }
    for (i = 0; i < n; i++) {
        double s = (double)pcm[i];
        sum += s * s;
    }
    rms = sqrt(sum / (double)n);
    if (rms < 1.0) {
        return -120.0f;
    }
    return (float)(20.0 * log10(rms / 32768.0));
}
