#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Uplink AGC. Applied only to samples about to be sent to the realtime
 * API, after the rate conversion. Wake word, MultiNet, and AEC keep the
 * untouched AFE stream. */

#define UPLINK_TARGET_DBFS (-26.0f)
#define UPLINK_MAX_GAIN_DB 30.0f
#define UPLINK_MIN_GAIN_DB 0.0f
/* Idle hiss on the board is about rms 4. Speech at Groky's level is
 * about rms 40. Below this, makeup gain is not applied. */
#define UPLINK_GATE_RMS 10.0f
#define UPLINK_GATE_DECAY 0.95f

typedef struct {
    float gain_db;
} uplink_gain_t;

void uplink_gain_reset(uplink_gain_t *gain);
/* In place. Fast attack, slow release, noise gate, saturating int16. */
void uplink_gain_process(uplink_gain_t *gain, int16_t *pcm, size_t n);
void uplink_gain_hold(uplink_gain_t *gain, int16_t *pcm, size_t n);
float uplink_gain_db(const uplink_gain_t *gain);
/* Tenths of a dB, suitable for a log line without a float printf. */
int uplink_gain_db_x10(const uplink_gain_t *gain);

/* 20*log10(rms/32768), in tenths. n == 0 returns 0 and sets *valid false. */
int uplink_level_dbfs_x10(uint64_t sum_sq, uint32_t n, bool *valid);
float uplink_rms_dbfs(const int16_t *pcm, size_t n);
