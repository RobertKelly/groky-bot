#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OTA_QUIET_AMP_GPIO 53
#define OTA_WRITE_CHUNK 4096
#define OTA_PROGRESS_STEP 10
#define OTA_SOUND_WAIT_MS 4000
#define OTA_I2S_ZERO_MS 120

typedef enum {
    OTA_QUIET_IDLE = 0,
    OTA_QUIET_SOUND,
    OTA_QUIET_HELD,
} ota_quiet_phase_t;

typedef struct {
    void (*play_updating)(void);
    void (*wait_playback)(void);
    void (*stop_audio)(void);
    void (*flush_i2s)(void);
    void (*set_amp)(int level);
    void (*pause_heavy)(int paused);
    void (*restore_audio)(void);
} ota_quiet_io_t;

typedef struct {
    ota_quiet_phase_t phase;
    int amp_level;
    int audio_running;
    int heavy_running;
    int muted;
    int i2s_flushed;
} ota_quiet_t;

void ota_quiet_init(ota_quiet_t *q);
void ota_quiet_bind(const ota_quiet_io_t *io);
void ota_quiet_begin(ota_quiet_t *q);
void ota_quiet_abort(ota_quiet_t *q);
bool ota_quiet_held(const ota_quiet_t *q);
int ota_quiet_shown_progress(int permille, int last_shown);
size_t ota_quiet_write_chunk(size_t remaining);
bool ota_quiet_audio_allowed(const ota_quiet_t *q);

void ota_quiet_hw_begin(void);
void ota_quiet_hw_abort(void);
bool ota_quiet_hw_held(void);
