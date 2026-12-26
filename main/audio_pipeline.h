#pragma once

#include <stdbool.h>
#include "audio_prof.h"
#include <stddef.h>
#include <stdint.h>

#include "esp_afe_sr_iface.h"
#include "esp_err.h"

void audio_pipeline_start(void);
bool audio_pipeline_ready(void);

void audio_pipeline_set_volume(int volume);
int audio_pipeline_get_volume(void);
void audio_pipeline_adjust_volume(int delta);
void audio_pipeline_set_muted(bool muted);
bool audio_pipeline_is_muted(void);

/* Drops microphone samples before the AFE. The codec stays open because
 * it shares the I2S port with the speaker. */
void audio_pipeline_set_mic_muted(bool muted);
bool audio_pipeline_is_mic_muted(void);

/* Mono PCM16 at GROKY_SAMPLE_RATE_HZ. Copies into the playback ring. */
esp_err_t audio_pipeline_write(const int16_t *mono, size_t samples, uint32_t timeout_ms);

typedef struct {
    uint32_t underruns;
    uint32_t high_samples;
    uint32_t low_samples;
    uint32_t i2s_timeouts;
    uint32_t i2s_fails;
    uint32_t i2s_tx_ovf;
    uint32_t loop_max_us;
    uint32_t fill_to_write_us;
    audio_prof_t prof;
} audio_playback_stats_t;

/* Voice responses wait until about 400 ms is buffered. A dry ring outputs
 * silence and waits for about 200 ms again. Other sounds play immediately.
 * begin() drops whatever is already in the ring. */
void audio_pipeline_playback_begin(void);
void audio_pipeline_playback_release(void);
void audio_pipeline_playback_flush(void);
void audio_pipeline_wait_idle(uint32_t timeout_ms);
void audio_pipeline_ota_hold(void);
void audio_pipeline_flush_i2s(void);
void audio_pipeline_set_amp(int level);
void audio_pipeline_ota_park(int parked);
void audio_pipeline_ota_release(void);
bool audio_pipeline_ota_parked(void);
void audio_pipeline_prepare_restart(void);
void audio_pipeline_playback_stats(audio_playback_stats_t *out);
/* audio loop stall split: logs the worst loop's parts since playback began. */
void audio_pipeline_log_prof(void);

bool audio_pipeline_afe_ready(void);
bool audio_pipeline_afe_failed(void);

/* Valid only when audio_pipeline_afe_ready() is true. */
const esp_afe_sr_iface_t *audio_pipeline_afe(void);
esp_afe_sr_data_t *audio_pipeline_afe_data(void);

/* RMS of the last frame sent to the speaker (0 when muted). Barge-in
 * compares the AEC output against it. */
int audio_pipeline_ref_rms(void);
/* A voice reply is still queued or playing. */
bool audio_pipeline_playback_busy(void);
/* wake-duplex-barge */
/* Reply audio has arrived and is playing (busy is also true from
 * response.created on, while the speaker still plays silence). */
bool audio_pipeline_playback_audible(void);
/* barge-stop */
/* Hush the reply while the person talks over it: the DAC mutes at once,
 * the ring pauses where it is and the AEC reference goes silent. Lifting
 * it resumes from the same sample once the TX DMA holds only silence.
 * A flush (the confirmed stop) lifts it and drops the reply. */
void audio_pipeline_set_hush(bool hush);
/* Reply audio that reached the speaker since playback_begin, in ms (taken
 * from the ring, less what the TX DMA still held). */
int audio_pipeline_played_ms(void);

/* Reply audio still to play once the reply has finished arriving (ring
 * plus TX DMA), in ms; -1 while it is still arriving or nothing plays. */
int audio_pipeline_playback_drain_ms(void);
