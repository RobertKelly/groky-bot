#include "audio_pipeline.h"

#include <stdatomic.h>
#include <string.h>

#include "bsp/esp-bsp.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "driver/i2s_tdm.h"
#include "esp_afe_config.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "es7210_adc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "model_path.h"
#include "sdkconfig.h"

#include "groky.h"
#include "event_bus.h"
#include "voice_timing.h"
#include "barge.h"
#include "aec_ref.h"
#include "convo.h"
#include "play_ring.h"
#include "ui_eyes.h"
#include "audio_prof.h"
#include "flash_prof.h"
#include "cpu_watch.h"
#include "cpu_watch_esp.h"
#include "face.h"
#include "ota_quiet.h"
#include "state_machine.h"

static const char *TAG = "audio";

static int16_t *s_play;
static play_ring_t s_ring;
static SemaphoreHandle_t s_lock;
static bool s_voice_gate;
/* Bumped by a flush so a writer waiting for room gives up. */
static volatile uint32_t s_flush_gen;
static uint32_t s_i2s_timeouts;
static volatile uint32_t s_i2s_tx_ovf;
static uint32_t s_loop_max_us;
static uint32_t s_fill_to_write_us;
static uint32_t s_i2s_fails;
/* audio loop stall split: written by the audio task, read under s_lock. */
static audio_prof_t s_prof;
static int64_t s_prev_end_us;
static flash_prof_snap_t s_prof_f0;
static int64_t s_prof_t[7];
/* audio loop stall split: post sub-stages. q[0] mic read end, q[1] packed,
 * q[2] diagnostic log done, q[3] AFE feed done, q[4] loop end. */
static int64_t s_prof_q[5];
static uint32_t s_prof_post_seq0;
static uint32_t s_prof_post_seq1;
static uintptr_t s_audio_task_id;
static cpu_watch_t s_prof_cpu;
/* audio loop stall split: playback_begin() asks for a reset instead of
 * clearing s_prof under s_lock, so only the audio task writes s_prof. */
static atomic_bool s_prof_reset_req;

static esp_codec_dev_handle_t s_spk;
static esp_codec_dev_handle_t s_mic;
static atomic_bool s_codec_ready;
static int s_volume = CONFIG_GROKY_DEFAULT_VOLUME;
static atomic_bool s_muted;
static atomic_bool s_mic_muted;
static atomic_bool s_ota_hold;
static atomic_bool s_ota_park;
static bool s_ota_saved_muted;
static bool s_ota_saved_mic;

static const esp_afe_sr_iface_t *s_afe;
static esp_afe_sr_data_t *s_afe_data;
static atomic_bool s_afe_ready;
static atomic_bool s_afe_failed;
/* Wake capture, follow-up and barge-in */
/* RMS of the frame just sent to the speaker: the AEC reference level. */
static atomic_int s_ref_rms;
/* The speaker reference, delayed to when the speaker plays it. */
static aec_ref_t s_aec_ref;
/* barge-stop: the person talks over the reply. s_hush is what the wake
 * task asks for; s_hush_state (under s_lock) keeps the DAC muted and the
 * ring paused until the TX DMA holds only silence. s_ramp_gain lets a
 * resumed reply ramp up from 0 (audio task only). s_played counts reply
 * samples taken from the ring since playback_begin, for the truncate. */
static atomic_bool s_hush;
static barge_hush_t s_hush_state;
static bool s_hush_ref_clear;
static int s_ramp_gain = BARGE_GAIN_FULL_Q15;
static atomic_uint s_played;

#if CONFIG_GROKY_AUDIO_DIAG
typedef struct {
    uint64_t sum_sq[4];
    int peak[4];
    uint32_t n;
    uint32_t words[8];
    uint64_t feed_ref_sq;
    int feed_ref_peak;
    bool mic_muted;
    bool spk_muted;
} audio_diag_snap_t;

static audio_diag_snap_t s_diag_snap;
static atomic_uint s_diag_seq;
static TaskHandle_t s_diag_task;

static void diag_publish(const audio_diag_snap_t *snap)
{
    atomic_fetch_add_explicit(&s_diag_seq, 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    s_diag_snap = *snap;
    atomic_fetch_add_explicit(&s_diag_seq, 1u, memory_order_release);
    if (s_diag_task != NULL) {
        xTaskNotifyGive(s_diag_task);
    }
}

static bool diag_read(audio_diag_snap_t *out)
{
    for (int tries = 0; tries < 4; tries++) {
        unsigned s1 = atomic_load_explicit(&s_diag_seq, memory_order_acquire);
        if (s1 & 1u) {
            vTaskDelay(1);
            continue;
        }
        *out = s_diag_snap;
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&s_diag_seq, memory_order_relaxed) == s1) {
            return true;
        }
    }
    return false;
}

static uint32_t diag_isqrt(uint64_t v)
{
    uint32_t x = v > 0xffffffffu ? 0xffffffffu : (uint32_t)v;
    uint32_t guess = x;
    if (guess > 0) {
        uint32_t next = (guess + x / guess) / 2;
        while (next < guess) {
            guess = next;
            next = (guess + x / guess) / 2;
        }
    }
    return guess;
}

static void audio_diag_task(void *arg)
{
    (void)arg;
    audio_diag_snap_t snap;
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (!diag_read(&snap) || snap.n == 0) {
            continue;
        }
        uint32_t rms[4];
        for (int ch = 0; ch < 4; ch++) {
            rms[ch] = diag_isqrt(snap.sum_sq[ch] / snap.n);
        }
#if CONFIG_GROKY_MIC_SLOT_SCAN
        ESP_LOGI(TAG, "slot0 rms %u peak %d, slot1 rms %u peak %d, slot2 rms %u peak %d, slot3 rms %u peak %d, mute %d spk_mute %d",
                 (unsigned)rms[0], snap.peak[0], (unsigned)rms[1], snap.peak[1], (unsigned)rms[2], snap.peak[2],
                 (unsigned)rms[3], snap.peak[3], snap.mic_muted ? 1 : 0, snap.spk_muted ? 1 : 0);
        ESP_LOGI(TAG, "afe feed ref rms %u peak %d", (unsigned)diag_isqrt(snap.n > 0 ? snap.feed_ref_sq / snap.n : 0),
                 snap.feed_ref_peak);
        ESP_LOGI(TAG, "words %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx",
                 (unsigned long)snap.words[0], (unsigned long)snap.words[1], (unsigned long)snap.words[2],
                 (unsigned long)snap.words[3], (unsigned long)snap.words[4], (unsigned long)snap.words[5],
                 (unsigned long)snap.words[6], (unsigned long)snap.words[7]);
#else
        ESP_LOGI(TAG, "raw mic1 rms %u peak %d, mic2 rms %u peak %d, ref rms %u peak %d, mute %d spk_mute %d",
                 (unsigned)rms[0], snap.peak[0], (unsigned)rms[1], snap.peak[1], (unsigned)rms[2], snap.peak[2],
                 snap.mic_muted ? 1 : 0, snap.spk_muted ? 1 : 0);
        ESP_LOGI(TAG, "afe feed ref rms %u peak %d", (unsigned)diag_isqrt(snap.n > 0 ? snap.feed_ref_sq / snap.n : 0),
                 snap.feed_ref_peak);
#endif
    }
}
#endif

static void play_reset_stats_locked(void)
{
    s_i2s_timeouts = 0;
    s_i2s_fails = 0;
    s_i2s_tx_ovf = 0;
    s_loop_max_us = 0;
    s_fill_to_write_us = 0;
    atomic_store(&s_prof_reset_req, true);
}

void audio_pipeline_playback_begin(void)
{
    if (s_lock == NULL || xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) {
        return;
    }
    play_ring_reset(&s_ring);
    s_voice_gate = true;
    /* barge-stop: a hush stays on: a reply that starts while the person
     * is talking waits for them like the one it follows. */
    atomic_store(&s_played, 0);
    play_reset_stats_locked();
    xSemaphoreGive(s_lock);
}

void audio_pipeline_playback_release(void)
{
    if (s_lock == NULL || xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) {
        return;
    }
    s_ring.release = 1;
    xSemaphoreGive(s_lock);
}

void audio_pipeline_playback_flush(void)
{
    if (s_lock == NULL || xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) {
        return;
    }
    play_ring_reset(&s_ring);
    s_flush_gen++;
    /* barge-stop: the hushed reply is gone; the DAC unmutes once the TX
     * DMA holds only silence (hush_step). */
    atomic_store(&s_hush, false);
    s_voice_gate = false;
    xSemaphoreGive(s_lock);
}

void audio_pipeline_wait_idle(uint32_t timeout_ms)
{
    TickType_t start = xTaskGetTickCount();
    TickType_t limit = pdMS_TO_TICKS(timeout_ms);
    if (s_lock == NULL) {
        return;
    }
    while ((xTaskGetTickCount() - start) < limit) {
        size_t left = 0;
        if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
            left = s_ring.count;
            xSemaphoreGive(s_lock);
        }
        if (left == 0) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    vTaskDelay(pdMS_TO_TICKS(OTA_I2S_ZERO_MS));
}

void audio_pipeline_set_amp(int level)
{
    gpio_set_direction(BSP_POWER_AMP_IO, GPIO_MODE_OUTPUT);
    gpio_set_level(BSP_POWER_AMP_IO, level ? 1 : 0);
}

void audio_pipeline_ota_hold(void)
{
    s_ota_saved_muted = atomic_load(&s_muted);
    s_ota_saved_mic = atomic_load(&s_mic_muted);
    atomic_store(&s_ota_hold, true);
    audio_pipeline_set_muted(true);
    audio_pipeline_set_mic_muted(true);
    audio_pipeline_playback_flush();
}

void audio_pipeline_flush_i2s(void)
{
    TickType_t start = xTaskGetTickCount();
    while ((xTaskGetTickCount() - start) < pdMS_TO_TICKS(OTA_I2S_ZERO_MS)) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void audio_pipeline_ota_park(int parked)
{
    atomic_store(&s_ota_park, parked != 0);
}

bool audio_pipeline_ota_parked(void)
{
    return atomic_load(&s_ota_park);
}

void audio_pipeline_ota_release(void)
{
    atomic_store(&s_ota_park, false);
    atomic_store(&s_ota_hold, false);
    audio_pipeline_set_amp(1);
    audio_pipeline_set_mic_muted(s_ota_saved_mic);
    audio_pipeline_set_muted(s_ota_saved_muted);
}

void audio_pipeline_playback_stats(audio_playback_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (s_lock == NULL || xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) {
        return;
    }
    out->underruns = s_ring.underruns;
    out->high_samples = s_ring.high_samples;
    out->low_samples = s_ring.have_low ? s_ring.low_samples : 0;
    out->i2s_timeouts = s_i2s_timeouts;
    out->i2s_fails = s_i2s_fails;
    out->i2s_tx_ovf = s_i2s_tx_ovf;
    out->loop_max_us = s_loop_max_us;
    out->fill_to_write_us = s_fill_to_write_us;
    out->prof = s_prof;
    xSemaphoreGive(s_lock);
}

esp_err_t audio_pipeline_write(const int16_t *mono, size_t samples, uint32_t timeout_ms)
{
    if (mono == NULL || samples == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_play == NULL || s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (atomic_load(&s_ota_hold)) {
        return ESP_ERR_INVALID_STATE;
    }
    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
    size_t off = 0;
    const uint32_t gen = s_flush_gen;
    while (off < samples) {
        if (gen != s_flush_gen) {
            return ESP_ERR_INVALID_STATE;
        }
        if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) != pdTRUE) {
            return ESP_ERR_TIMEOUT;
        }
        size_t n = play_ring_write(&s_ring, mono + off, samples - off);
        xSemaphoreGive(s_lock);
        off += n;
        if (off >= samples) {
            return ESP_OK;
        }
        if ((int32_t)(deadline - xTaskGetTickCount()) <= 0) {
            return ESP_ERR_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return ESP_OK;
}

void audio_pipeline_set_volume(int volume)
{
    int prev = s_volume;
    if (volume < 0) {
        volume = 0;
    }
    if (volume > 100) {
        volume = 100;
    }
    if (prev == volume) {
        return;
    }
    s_volume = volume;
    ESP_LOGI(TAG, "volume %d -> %d", prev, volume);
    if (atomic_load(&s_codec_ready) && s_spk != NULL && !atomic_load(&s_muted)) {
        esp_codec_dev_set_out_vol(s_spk, volume);
    }
}

int audio_pipeline_get_volume(void)
{
    return s_volume;
}

void audio_pipeline_adjust_volume(int delta)
{
    audio_pipeline_set_volume(s_volume + delta);
}

void audio_pipeline_set_muted(bool muted)
{
    atomic_store(&s_muted, muted);
    if (atomic_load(&s_codec_ready) && s_spk != NULL) {
        esp_codec_dev_set_out_mute(s_spk, muted);
        if (!muted) {
            esp_codec_dev_set_out_vol(s_spk, s_volume);
        }
    }
    ESP_LOGI(TAG, "mute %s", muted ? "on" : "off");
}

bool audio_pipeline_is_muted(void)
{
    return atomic_load(&s_muted);
}

void audio_pipeline_set_mic_muted(bool muted)
{
    atomic_store(&s_mic_muted, muted);
    ESP_LOGI(TAG, "mic %s", muted ? "muted" : "open");
}

bool audio_pipeline_is_mic_muted(void)
{
    return atomic_load(&s_mic_muted);
}

bool audio_pipeline_ready(void)
{
    return atomic_load(&s_codec_ready);
}

bool audio_pipeline_afe_ready(void)
{
    return atomic_load(&s_afe_ready);
}

bool audio_pipeline_afe_failed(void)
{
    return atomic_load(&s_afe_failed);
}

const esp_afe_sr_iface_t *audio_pipeline_afe(void)
{
    return s_afe;
}

esp_afe_sr_data_t *audio_pipeline_afe_data(void)
{
    return s_afe_data;
}

static i2s_chan_handle_t s_i2s_tx;

static bool IRAM_ATTR i2s_tx_underflow(i2s_chan_handle_t handle, i2s_event_data_t *event, void *user)
{
    (void)handle;
    (void)event;
    (void)user;
    s_i2s_tx_ovf++;
    return false;
}

static void note_audio_loop(int64_t start_us)
{
    uint32_t us = (uint32_t)(esp_timer_get_time() - start_us);
    if (us > s_loop_max_us) {
        s_loop_max_us = us;
    }
}
static i2s_chan_handle_t s_i2s_rx;

static esp_err_t codec_i2c_write(uint8_t addr8, uint8_t reg, uint8_t val)
{
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = (uint16_t)(addr8 >> 1),
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev = NULL;
    uint8_t buf[2] = {reg, val};
    esp_err_t err;

    if (bus == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    err = i2c_master_bus_add_device(bus, &cfg, &dev);
    if (err != ESP_OK) {
        return err;
    }
    err = i2c_master_transmit(dev, buf, sizeof(buf), 100);
    (void)i2c_master_bus_rm_device(dev);
    return err;
}

static esp_err_t codec_write_reg(esp_codec_dev_handle_t dev, uint8_t addr8, uint8_t reg, uint8_t val)
{
    if (dev != NULL && esp_codec_dev_write_reg(dev, reg, val) == ESP_CODEC_DEV_OK) {
        return ESP_OK;
    }
    return codec_i2c_write(addr8, reg, val);
}

static esp_err_t codec_soft_reset(void)
{
    esp_err_t err = codec_write_reg(s_mic, ES7210_CODEC_DEFAULT_ADDR, 0x00, 0xff);
    if (err != ESP_OK) {
        return err;
    }
    err = codec_write_reg(s_mic, ES7210_CODEC_DEFAULT_ADDR, 0x00, 0x41);
    if (err != ESP_OK) {
        return err;
    }
    err = codec_write_reg(s_spk, ES8311_CODEC_DEFAULT_ADDR, 0x00, 0x00);
    if (err != ESP_OK) {
        return err;
    }
    err = codec_write_reg(s_spk, ES8311_CODEC_DEFAULT_ADDR, 0x00, 0x1f);
    if (err != ESP_OK) {
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
    return ESP_OK;
}

static void codec_i2s_stop(void)
{
    if (s_i2s_tx != NULL) {
        esp_err_t err = i2s_channel_disable(s_i2s_tx);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "i2s tx stop: %s", esp_err_to_name(err));
        }
    }
    if (s_i2s_rx != NULL) {
        esp_err_t err = i2s_channel_disable(s_i2s_rx);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "i2s rx stop: %s", esp_err_to_name(err));
        }
    }
}

/* A 32-bit I2S slot holds the codec sample in the upper bits. Asking the
 * DMA for 16-bit data kept the low, padded half: with the PGA at 37.5 dB
 * speech peaked around 20. Both codecs stay in 32-bit mode on the shared
 * clock, and the pipeline shifts the upper 16 bits down to int16. */
#if !CONFIG_GROKY_MIC_SLOT_SCAN
static int16_t slot_upper16(int32_t word)
{
    return (int16_t)(word >> 16);
}
#endif

#if CONFIG_GROKY_MIC_SLOT_SCAN
/* Same clocks on TX and RX. Four 16-bit slots is the ESP-IDF ES7210 TDM
 * example: Philips, every slot enabled, MCLK 256x like Waveshare's
 * 10_Mic_Record. open() rewrites the slots, so this is applied again after. */
static esp_err_t apply_tdm_scan_clock(void)
{
    const i2s_tdm_slot_mask_t mask =
        I2S_TDM_SLOT0 | I2S_TDM_SLOT1 | I2S_TDM_SLOT2 | I2S_TDM_SLOT3;
    i2s_tdm_slot_config_t slot = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(
        I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, mask);
    slot.total_slot = 4;
    slot.slot_bit_width = I2S_SLOT_BIT_WIDTH_16BIT;

    i2s_tdm_clk_config_t clk = I2S_TDM_CLK_DEFAULT_CONFIG(GROKY_SAMPLE_RATE_HZ);
    clk.mclk_multiple = I2S_MCLK_MULTIPLE_256;

    esp_err_t err = i2s_channel_disable(s_i2s_tx);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    err = i2s_channel_disable(s_i2s_rx);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    ESP_ERROR_CHECK(i2s_channel_reconfig_tdm_slot(s_i2s_tx, &slot));
    ESP_ERROR_CHECK(i2s_channel_reconfig_tdm_clock(s_i2s_tx, &clk));
    ESP_ERROR_CHECK(i2s_channel_reconfig_tdm_slot(s_i2s_rx, &slot));
    err = i2s_channel_reconfig_tdm_clock(s_i2s_rx, &clk);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    ESP_ERROR_CHECK(i2s_channel_enable(s_i2s_tx));
    ESP_ERROR_CHECK(i2s_channel_enable(s_i2s_rx));
    return ESP_OK;
}
#endif

static esp_err_t open_codecs(void)
{
    esp_err_t err = bsp_i2c_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C init failed: %s", esp_err_to_name(err));
        return err;
    }

    audio_pipeline_set_amp(0);
    err = codec_soft_reset();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "codec reset failed: %s", esp_err_to_name(err));
        return err;
    }

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(CONFIG_BSP_I2S_NUM, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    /* Pinned: the AEC reference delay is worked out from this queue. */
    chan_cfg.dma_desc_num = AEC_TX_DMA_DESC;
    chan_cfg.dma_frame_num = AEC_TX_DMA_FRAMES;
    err = i2s_new_channel(&chan_cfg, &s_i2s_tx, &s_i2s_rx);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2s channel alloc failed: %s", esp_err_to_name(err));
        return err;
    }

#if CONFIG_GROKY_MIC_SLOT_SCAN
    const i2s_tdm_slot_mask_t scan_mask =
        I2S_TDM_SLOT0 | I2S_TDM_SLOT1 | I2S_TDM_SLOT2 | I2S_TDM_SLOT3;
    i2s_tdm_config_t i2s_cfg = {
        .clk_cfg = I2S_TDM_CLK_DEFAULT_CONFIG(GROKY_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, scan_mask),
        .gpio_cfg = {
            .mclk = BSP_I2S_MCLK,
            .bclk = BSP_I2S_SCLK,
            .ws = BSP_I2S_LCLK,
            .dout = BSP_I2S_DOUT,
            .din = BSP_I2S_DSIN,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    i2s_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    i2s_cfg.slot_cfg.total_slot = 4;
    err = i2s_channel_init_tdm_mode(s_i2s_tx, &i2s_cfg);
    if (err == ESP_OK) {
        err = i2s_channel_init_tdm_mode(s_i2s_rx, &i2s_cfg);
    }
#else
    i2s_std_config_t i2s_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(GROKY_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BSP_I2S_MCLK,
            .bclk = BSP_I2S_SCLK,
            .ws = BSP_I2S_LCLK,
            .dout = BSP_I2S_DOUT,
            .din = BSP_I2S_DSIN,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    i2s_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_384;
    i2s_cfg.slot_cfg.data_bit_width = I2S_DATA_BIT_WIDTH_32BIT;
    i2s_cfg.slot_cfg.slot_bit_width = I2S_SLOT_BIT_WIDTH_32BIT;
    i2s_cfg.slot_cfg.ws_width = 32;

    err = i2s_channel_init_std_mode(s_i2s_tx, &i2s_cfg);
    if (err == ESP_OK) {
        err = i2s_channel_init_std_mode(s_i2s_rx, &i2s_cfg);
    }
#endif
    if (err == ESP_OK) {
        i2s_event_callbacks_t cbs = {
            .on_send_q_ovf = i2s_tx_underflow,
        };
        esp_err_t cb = i2s_channel_register_event_callback(s_i2s_tx, &cbs, NULL);
        if (cb != ESP_OK) {
            ESP_LOGW(TAG, "i2s tx underflow callback: %s", esp_err_to_name(cb));
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2s init failed: %s", esp_err_to_name(err));
        return err;
    }

    audio_codec_i2s_cfg_t data_cfg = {
        .port = CONFIG_BSP_I2S_NUM,
        .rx_handle = s_i2s_rx,
        .tx_handle = s_i2s_tx,
    };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&data_cfg);
    if (data_if == NULL) {
        return ESP_FAIL;
    }

    i2c_master_bus_handle_t i2c = bsp_i2c_get_handle();
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    audio_codec_i2c_cfg_t dac_i2c = {
        .port = BSP_I2C_NUM,
        .addr = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = i2c,
    };
    const audio_codec_ctrl_if_t *dac_ctrl = audio_codec_new_i2c_ctrl(&dac_i2c);
    es8311_codec_cfg_t es8311_cfg = {
        .ctrl_if = dac_ctrl,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = BSP_POWER_AMP_IO,
        .pa_reverted = false,
        .master_mode = false,
        .use_mclk = true,
        .digital_mic = false,
        .invert_mclk = false,
        .invert_sclk = false,
        .hw_gain = {
            .pa_voltage = 5.0,
            .codec_dac_voltage = 3.3,
        },
    };
    const audio_codec_if_t *dac = es8311_codec_new(&es8311_cfg);
    esp_codec_dev_cfg_t dac_dev = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = dac,
        .data_if = data_if,
    };
    s_spk = esp_codec_dev_new(&dac_dev);

    audio_codec_i2c_cfg_t adc_i2c = {
        .port = BSP_I2C_NUM,
        .addr = ES7210_CODEC_DEFAULT_ADDR,
        .bus_handle = i2c,
    };
    const audio_codec_ctrl_if_t *adc_ctrl = audio_codec_new_i2c_ctrl(&adc_i2c);
    es7210_codec_cfg_t es7210_cfg = {
        .ctrl_if = adc_ctrl,
#if CONFIG_GROKY_MIC_SLOT_SCAN
        .mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2 | ES7210_SEL_MIC3 | ES7210_SEL_MIC4,
#else
        .mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2,
#endif
        .master_mode = false,
    };
    const audio_codec_if_t *adc = es7210_codec_new(&es7210_cfg);
    esp_codec_dev_cfg_t adc_dev = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .codec_if = adc,
        .data_if = data_if,
    };
    s_mic = esp_codec_dev_new(&adc_dev);
    if (s_spk == NULL || s_mic == NULL) {
        ESP_LOGE(TAG, "codec init failed (spk=%p mic=%p)", s_spk, s_mic);
        return ESP_FAIL;
    }

#if CONFIG_GROKY_MIC_SLOT_SCAN
    esp_codec_dev_sample_info_t spk_fs = {
        .bits_per_sample = 16,
        .channel = 2,
        .channel_mask = 0,
        .sample_rate = GROKY_SAMPLE_RATE_HZ,
        .mclk_multiple = I2S_MCLK_MULTIPLE_256,
    };
    esp_codec_dev_sample_info_t mic_fs = {
        .bits_per_sample = 16,
        .channel = 4,
        .channel_mask = ES7210_SEL_MIC1 | ES7210_SEL_MIC2 | ES7210_SEL_MIC3 | ES7210_SEL_MIC4,
        .sample_rate = GROKY_SAMPLE_RATE_HZ,
        .mclk_multiple = I2S_MCLK_MULTIPLE_256,
    };
#else
    esp_codec_dev_sample_info_t spk_fs = {
        .bits_per_sample = 32,
        .channel = 2,
        .channel_mask = 0,
        .sample_rate = GROKY_SAMPLE_RATE_HZ,
        .mclk_multiple = I2S_MCLK_MULTIPLE_384,
    };
    esp_codec_dev_sample_info_t mic_fs = spk_fs;
#endif
    if (esp_codec_dev_open(s_spk, &spk_fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "speaker open failed");
        return ESP_FAIL;
    }
    if (esp_codec_dev_open(s_mic, &mic_fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "microphone open failed");
        return ESP_FAIL;
    }
#if CONFIG_GROKY_MIC_SLOT_SCAN
    err = apply_tdm_scan_clock();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "TDM scan clock failed: %s", esp_err_to_name(err));
        return err;
    }
#endif
    esp_codec_dev_set_out_vol(s_spk, s_volume);
    /* Register values, each checked against a named source:
     * 0x43 on reg 0x40: ES7210 datasheet Rev 21, PDN_ANA (bit 7) = 0 is
     * normal and VX2OFF (bit 6) = 1 is the 3.3 V setting. VMIDSEL = 11
     * matches esp_codec_dev es7210_start(). Waveshare 10_Mic_Record
     * writes 0xC3, which sets PDN_ANA and powers the analog block down.
     * 0x70 on 0x41/0x42: datasheet LVL_MICBIAS = 111 is 2.87 V. Same
     * value in es7210_open() and in 10_Mic_Record.
     * 0x00 on 0x47-0x4A: datasheet low-power bits, 0 = normal. 10_Mic_Record
     * es7210_start() writes 0x00. es7210_start() in esp_codec_dev writes
     * 0x08, which is LP_PGA = 1.
     * 0x00 on 0x4B/0x4C: datasheet power-down bits, 0 = normal. Both
     * es7210_mic_select() implementations write 0x00 when a mic is on.
     * 0x1E on 0x43-0x46: datasheet SELMICn = 1 and gain code 14 = 37.5 dB.
     * Code 15 is not in that table. 10_Mic_Record uses GAIN_37_5DB, which
     * is the same code. */
    float mic_db = (float)CONFIG_GROKY_MIC_GAIN_DB;
    if (mic_db > 37.0f) {
        mic_db = 37.5f;
    }
    const int pga_37_5 = 0x10 | 0x0e;
#if CONFIG_GROKY_MIC_SLOT_SCAN
    const int pga_0db = 0x10;
    const int pga_want[4] = {pga_37_5, pga_37_5, pga_0db, pga_37_5};
    const uint16_t mic_mask = ES7210_SEL_MIC1 | ES7210_SEL_MIC2 | ES7210_SEL_MIC3 | ES7210_SEL_MIC4;
#else
    const int pga_want[4] = {pga_37_5, pga_37_5, pga_37_5, pga_37_5};
    const uint16_t mic_mask =
        ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0) | ESP_CODEC_DEV_MAKE_CHANNEL_MASK(1);
#endif
    esp_codec_dev_write_reg(s_mic, 0x40, 0x43);
    esp_codec_dev_write_reg(s_mic, 0x41, 0x70);
    esp_codec_dev_write_reg(s_mic, 0x42, 0x70);
    for (int reg = 0x47; reg <= 0x4c; reg++) {
        esp_codec_dev_write_reg(s_mic, reg, 0x00);
    }
    esp_codec_dev_set_in_gain(s_mic, mic_db);
    esp_codec_dev_set_in_channel_gain(s_mic, mic_mask, mic_db);
    int gain_reg[4] = {0, 0, 0, 0};
    int sdp2 = 0;
    int analog = 0;
    int bias12 = 0;
    int bias34 = 0;
    int mic_pwr[6] = {0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 4; i++) {
        esp_codec_dev_read_reg(s_mic, 0x43 + i, &gain_reg[i]);
        if ((gain_reg[i] & 0x1f) != pga_want[i] && (mic_mask & (1u << i))) {
            esp_codec_dev_write_reg(s_mic, 0x43 + i, pga_want[i]);
            esp_codec_dev_read_reg(s_mic, 0x43 + i, &gain_reg[i]);
        }
    }
    esp_codec_dev_read_reg(s_mic, 0x12, &sdp2);
    esp_codec_dev_read_reg(s_mic, 0x40, &analog);
    esp_codec_dev_read_reg(s_mic, 0x41, &bias12);
    esp_codec_dev_read_reg(s_mic, 0x42, &bias34);
    for (int i = 0; i < 6; i++) {
        esp_codec_dev_read_reg(s_mic, 0x47 + i, &mic_pwr[i]);
    }
#if CONFIG_GROKY_MIC_SLOT_SCAN
    ESP_LOGI(TAG,
             "ES7210 TDM scan, %d Hz, 16-bit x 4, PGA 0x%02x (37.5 dB is 0x1e), MIC3 loopback PGA 0x%02x (0 dB), reg43 %02x reg44 %02x reg45 %02x reg46 %02x, reg12 %02x",
             GROKY_SAMPLE_RATE_HZ, pga_37_5, pga_want[2], gain_reg[0] & 0xff, gain_reg[1] & 0xff, gain_reg[2] & 0xff,
             gain_reg[3] & 0xff, sdp2 & 0xff);
    ESP_LOGI(TAG, "ES7210 power reg40 %02x bias %02x %02x, pwr %02x %02x %02x %02x %02x %02x",
             analog & 0xff, bias12 & 0xff, bias34 & 0xff, mic_pwr[0] & 0xff, mic_pwr[1] & 0xff,
             mic_pwr[2] & 0xff, mic_pwr[3] & 0xff, mic_pwr[4] & 0xff, mic_pwr[5] & 0xff);
    ESP_LOGI(TAG, "AFE mics TDM slot %d and %d, ref %d (-1 is playback)",
             CONFIG_GROKY_AFE_MIC_SLOT_A, CONFIG_GROKY_AFE_MIC_SLOT_B,
             CONFIG_GROKY_AFE_REF_SLOT);
#else
    ESP_LOGI(TAG,
             "ES8311 + ES7210, %d Hz, PGA 0x%02x, reg43 %02x reg44 %02x, reg12 %02x, reg40 %02x",
             GROKY_SAMPLE_RATE_HZ, pga_37_5, gain_reg[0] & 0xff, gain_reg[1] & 0xff, sdp2 & 0xff,
             analog & 0xff);
    (void)bias12;
    (void)bias34;
    (void)mic_pwr;
#endif
    atomic_store(&s_codec_ready, true);
    return ESP_OK;
}

static void init_afe(void)
{
    srmodel_list_t *models = esp_srmodel_init("model");
    if (models == NULL) {
        ESP_LOGE(TAG, "esp_srmodel_init failed (model partition missing or empty)");
        atomic_store(&s_afe_failed, true);
        return;
    }
    afe_config_t *cfg = afe_config_init(CONFIG_GROKY_AFE_INPUT_FORMAT, models, AFE_TYPE_SR, AFE_MODE_HIGH_PERF);
    if (cfg == NULL) {
        ESP_LOGE(TAG, "afe_config_init failed for format %s", CONFIG_GROKY_AFE_INPUT_FORMAT);
        atomic_store(&s_afe_failed, true);
        return;
    }
    cfg->aec_init = true;
    cfg->aec_mode = AEC_MODE_SR_HIGH_PERF;
    cfg->aec_filter_length = 4;
    cfg->se_init = false;
    cfg->ns_init = false;
    cfg->agc_init = false;
    cfg->aec_nlp_level = AEC_NLP_LEVEL_NORMAL;
#if CONFIG_GROKY_AEC_NLP_VERYAGGR
    /* Off by default: stronger echo suppression also eats barge-in speech. */
    cfg->aec_nlp_level = AEC_NLP_LEVEL_VERYAGGR;
#endif
    cfg->vad_init = true;
    cfg->vad_mode = VAD_MODE_0;
    /* wake-duplex-barge: barge-in needs the VAD while Groky talks. esp-sr
     * can mute VAD during playback; pin it off so a default change cannot
     * make Groky deaf to the person talking over it. */
    cfg->vad_mute_playback = false;
    /* The AFE consumes the feed ring on this task. It has to stay ahead
     * of the feed task, on the other core, or the ring stays full and
     * fetch keeps returning the same near-zero frame. */
    cfg->afe_perferred_core = 1;
    cfg->afe_perferred_priority = 5;
    cfg->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;
    cfg->wakenet_init = false;
    cfg->fixed_first_channel = false;
    cfg->fixed_output_channel = false;
    afe_config_check(cfg);
    afe_config_print(cfg);

    s_afe = esp_afe_handle_from_config(cfg);
    if (s_afe == NULL || s_afe->create_from_config == NULL) {
        ESP_LOGE(TAG, "AFE handle missing");
        afe_config_free(cfg);
        atomic_store(&s_afe_failed, true);
        return;
    }
    s_afe_data = s_afe->create_from_config(cfg);
    int mic_num = cfg->pcm_config.mic_num;
    int ref_num = cfg->pcm_config.ref_num;
    afe_config_free(cfg);
    if (s_afe_data == NULL) {
        ESP_LOGE(TAG, "AFE create_from_config failed");
        atomic_store(&s_afe_failed, true);
        return;
    }
    if (s_afe->enable_aec == NULL) {
        ESP_LOGE(TAG, "AFE enable_aec missing");
        atomic_store(&s_afe_failed, true);
        return;
    }
    int aec_on = s_afe->enable_aec(s_afe_data);
    ESP_LOGI(TAG, "AFE enable_aec returned %d", aec_on);
    if (aec_on != 1) {
        ESP_LOGE(TAG, "AFE AEC did not enable");
        atomic_store(&s_afe_failed, true);
        return;
    }
    atomic_store(&s_afe_ready, true);
    if (s_afe->print_pipeline != NULL) {
        s_afe->print_pipeline(s_afe_data);
    }
    ESP_LOGI(TAG,
             "AFE ready, format %s, feed %d x %d, fetch %d, mics %d refs %d, speech-recognition high-perf AEC NLP off, VAD_MODE_0",
             CONFIG_GROKY_AFE_INPUT_FORMAT,
             s_afe->get_feed_chunksize(s_afe_data),
             s_afe->get_feed_channel_num(s_afe_data),
             s_afe->get_fetch_chunksize(s_afe_data),
             mic_num, ref_num);
}

/* barge-stop: once per playback frame on the audio task. Returns the
 * BARGE_HUSH_* bits for this frame. The DAC was muted by
 * audio_pipeline_set_hush; it is unmuted only once the hush is lifted
 * and the ~90 ms queued in the TX DMA before it has been replaced by
 * silence, so nothing of the interrupted reply can play after. */
static int hush_step(size_t n)
{
    if (!atomic_load(&s_hush) && !s_hush_state.on) {
        return BARGE_HUSH_PLAY;
    }
    if (s_lock == NULL || xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        s_ramp_gain = 0;
        return BARGE_HUSH_SILENT;
    }
    int out = barge_hush_frame(&s_hush_state, atomic_load(&s_hush), n,
                               (size_t)AEC_TX_DMA_DESC * AEC_TX_DMA_FRAMES);
    if ((out & BARGE_HUSH_START) && atomic_load(&s_codec_ready) && s_spk != NULL) {
        esp_codec_dev_set_out_mute(s_spk, true);
    }
    bool clear_ref = (out & BARGE_HUSH_START) || s_hush_ref_clear;
    s_hush_ref_clear = false;
    if ((out & BARGE_HUSH_END) && !atomic_load(&s_muted) && atomic_load(&s_codec_ready) && s_spk != NULL) {
        esp_codec_dev_set_out_mute(s_spk, false);
    }
    xSemaphoreGive(s_lock);
    if (clear_ref) {
        /* The DAC is muted: the reference goes silent with the speaker. */
        aec_ref_clear(&s_aec_ref);
    }
    if (out & BARGE_HUSH_SILENT) {
        s_ramp_gain = 0;
    }
    return out;
}

/* audio loop stall split: post ended before packing (mic read failed or
 * the AFE is not ready). Count the rest of post as rest. */
static void prof_post_skipped(void)
{
    s_prof_q[1] = s_prof_q[0];
    s_prof_q[2] = s_prof_q[0];
    s_prof_q[3] = s_prof_q[0];
    s_prof_post_seq1 = cpu_watch_seq();
}

/* audio loop stall split: close this iteration and record its parts. */
static void prof_note_loop(void)
{
    flash_prof_snap_t f1;
    s_prof_t[6] = esp_timer_get_time();
    flash_prof_snapshot(&f1);
    uint32_t reads = f1.reads - s_prof_f0.reads;
    uint32_t writes = f1.writes - s_prof_f0.writes;
    if (reads == 0 && s_prof_f0.busy) {
        reads = 1; /* a flash operation was already running at loop start */
    }
    audio_prof_post_t post = {0};
    cpu_watch_span_t span;
    s_prof_q[4] = s_prof_t[6];
    audio_prof_split_post(s_prof_q, &post);
    cpu_watch_copy(&s_prof_cpu);
    cpu_watch_span_count(&s_prof_cpu, s_prof_post_seq0, s_prof_post_seq1, s_audio_task_id, &span);
    post.post_samples = (uint16_t)(span.samples > 0xffffu ? 0xffffu : span.samples);
    post.post_other = (uint16_t)(span.other > 0xffffu ? 0xffffu : span.other);
    post.post_other_id = span.other_id;
    audio_prof_note(&s_prof, s_prof_t, (uint8_t)state_machine_state(), (uint8_t)face_timer_view(), reads, writes,
                    f1.busy_us - s_prof_f0.busy_us, &post);
    s_prev_end_us = s_prof_t[6];
}

static void audio_task(void *arg)
{
    s_audio_task_id = (uintptr_t)xTaskGetCurrentTaskHandle();
    (void)arg;
    ui_eyes_wait_ready(30000);
    if (open_codecs() != ESP_OK) {
        event_bus_post(GROKY_EVT_ERROR, 0, "audio");
        atomic_store(&s_afe_failed, true);
        vTaskDelete(NULL);
        return;
    }
    init_afe();

    int chunk = 160;
    int channels = 3;
    if (atomic_load(&s_afe_ready)) {
        chunk = s_afe->get_feed_chunksize(s_afe_data);
        channels = s_afe->get_feed_channel_num(s_afe_data);
        if (chunk <= 0 || chunk > 2048 || channels <= 0 || channels > 8) {
            ESP_LOGE(TAG, "unexpected AFE chunk %d ch %d", chunk, channels);
            atomic_store(&s_afe_ready, false);
            atomic_store(&s_afe_failed, true);
            chunk = 160;
            channels = 3;
        }
    }

    /* The codec copies these into its own DMA buffers. Keeping the copies
     * in PSRAM leaves the internal DMA block for SDIO and AES. */
    const uint32_t scratch_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    int16_t *mono = heap_caps_malloc((size_t)chunk * sizeof(int16_t), scratch_caps);
#if CONFIG_GROKY_MIC_SLOT_SCAN
    const int rx_slots = 4;
    const int ref_slot = aec_ref_hw_slot(CONFIG_GROKY_AFE_REF_SLOT, rx_slots);
    int16_t *pcm_in = heap_caps_malloc((size_t)chunk * (size_t)rx_slots * sizeof(int16_t), scratch_caps);
    int16_t *pcm_out = heap_caps_malloc((size_t)chunk * (size_t)rx_slots * sizeof(int16_t), scratch_caps);
#else
    const int rx_slots = 2;
    const int ref_slot = -1;
    int32_t *pcm_in = heap_caps_malloc((size_t)chunk * (size_t)rx_slots * sizeof(int32_t), scratch_caps);
    int32_t *pcm_out = heap_caps_malloc((size_t)chunk * (size_t)rx_slots * sizeof(int32_t), scratch_caps);
#endif
    int16_t *feed = heap_caps_malloc((size_t)chunk * (size_t)channels * sizeof(int16_t), scratch_caps);
    if (mono == NULL || pcm_in == NULL || pcm_out == NULL || feed == NULL) {
        ESP_LOGE(TAG, "audio buffers failed");
        event_bus_post(GROKY_EVT_ERROR, 0, "audio");
        vTaskDelete(NULL);
        return;
    }

    if (ref_slot >= 0) {
        ESP_LOGI(TAG, "AEC reference is TDM slot %d, the speaker loopback, no delay line (TX DMA %d x %d)", ref_slot,
                 AEC_TX_DMA_DESC, AEC_TX_DMA_FRAMES);
    } else {
        int ms = CONFIG_GROKY_AEC_REF_DELAY_MS;
        size_t delay = (size_t)GROKY_SAMPLE_RATE_HZ * (size_t)ms / 1000u;
        int16_t *line = delay > 0 ? heap_caps_malloc(delay * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
                                  : NULL;
        bool on = aec_ref_init(&s_aec_ref, line, delay, delay);
        ESP_LOGI(TAG, "AEC reference delay %d ms (TX DMA %d x %d)", on ? ms : 0, AEC_TX_DMA_DESC,
                 AEC_TX_DMA_FRAMES);
    }

#if CONFIG_GROKY_MIC_SLOT_SCAN
    const int in_bytes = chunk * rx_slots * (int)sizeof(int16_t);
#else
    const int in_bytes = chunk * rx_slots * (int)sizeof(int32_t);
#endif
    const int out_bytes = in_bytes;

    while (true) {
        if (atomic_load(&s_ota_park)) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        int64_t loop_us = esp_timer_get_time();
        if (atomic_exchange(&s_prof_reset_req, false)) {
            audio_prof_reset(&s_prof);
        }
        flash_prof_snapshot(&s_prof_f0);
        s_prof_t[0] = s_prev_end_us;
        s_prof_t[1] = loop_us;
        bool count_i2s = false;
        /* barge-stop: a hushed reply writes silence and keeps its place in
         * the ring (hush_step). */
        if (hush_step((size_t)chunk) & BARGE_HUSH_SILENT) {
            memset(mono, 0, (size_t)chunk * sizeof(int16_t));
        } else if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
            {
                size_t filled = play_ring_fill(&s_ring, mono, (size_t)chunk, s_voice_gate);
                if (s_voice_gate && filled > 0) {
                    voice_timing_note_first_play(esp_timer_get_time());
                }
                atomic_fetch_add(&s_played, (unsigned)filled);
            }
            if (s_voice_gate && s_ring.release && !s_ring.live && s_ring.count == 0) {
                s_voice_gate = false;
                s_ring.release = 0;
            }
            count_i2s = s_voice_gate && (s_ring.live || s_ring.rebuffer);
            xSemaphoreGive(s_lock);
        } else {
            memset(mono, 0, (size_t)chunk * sizeof(int16_t));
        }

        /* barge-stop: a reply resumed after a hush ramps up from 0, before
         * the codec and the AEC reference, so both carry the same samples. */
        barge_gain_ramp(mono, (size_t)chunk, &s_ramp_gain, BARGE_GAIN_FULL_Q15);
        bool muted = atomic_load(&s_muted) || atomic_load(&s_ota_hold);
        for (int i = 0; i < chunk; i++) {
            int16_t sample = muted ? 0 : mono[i];
#if CONFIG_GROKY_MIC_SLOT_SCAN
            pcm_out[i * rx_slots] = sample;
            pcm_out[i * rx_slots + 1] = sample;
            pcm_out[i * rx_slots + 2] = 0;
            pcm_out[i * rx_slots + 3] = 0;
#else
            int32_t word = (int32_t)sample << 16;
            pcm_out[i * rx_slots] = word;
            pcm_out[i * rx_slots + 1] = word;
#endif
            if (muted) {
                mono[i] = 0;
            }
        }
        int64_t write_us = esp_timer_get_time();
        s_prof_t[2] = write_us;
        int write_rc = esp_codec_dev_write(s_spk, pcm_out, out_bytes);
        s_prof_t[3] = esp_timer_get_time();
        write_us = esp_timer_get_time() - write_us;
        if (count_i2s) {
            if (write_rc != ESP_CODEC_DEV_OK) {
                s_i2s_fails++;
                ESP_LOGW(TAG, "speaker write failed");
            } else if (write_us > 80000) {
                s_i2s_timeouts++;
            }
        } else if (write_rc != ESP_CODEC_DEV_OK) {
            ESP_LOGW(TAG, "speaker write failed");
        }
        uint32_t fill_us = (uint32_t)(esp_timer_get_time() - loop_us);
        if (fill_us > s_fill_to_write_us) {
            s_fill_to_write_us = fill_us;
        }
        /* The frame just written plays after the TX queue. Feed the AEC, and
         * barge-in, the frame the speaker is playing now. */
        if (atomic_load(&s_muted)) {
            memset(mono, 0, (size_t)chunk * sizeof(int16_t));
        }
        if (ref_slot < 0) {
            aec_ref_run(&s_aec_ref, mono, (size_t)chunk);
            atomic_store(&s_ref_rms, barge_rms(mono, (size_t)chunk));
        }
        s_prof_t[4] = esp_timer_get_time();
        int read_rc = esp_codec_dev_read(s_mic, pcm_in, in_bytes);
        s_prof_t[5] = esp_timer_get_time();
        s_prof_q[0] = s_prof_t[5];
        s_prof_post_seq0 = cpu_watch_seq();
        if (read_rc != ESP_CODEC_DEV_OK) {
            ESP_LOGW(TAG, "mic read failed");
            note_audio_loop(loop_us);
            prof_post_skipped();
            prof_note_loop();
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
#if CONFIG_GROKY_MIC_SLOT_SCAN
        if (ref_slot >= 0) {
            atomic_store(&s_ref_rms, barge_slot_rms(pcm_in, (size_t)chunk, rx_slots, ref_slot));
        }
#endif

        if (!atomic_load(&s_afe_ready) || atomic_load(&s_ota_hold)) {
            note_audio_loop(loop_us);
            prof_post_skipped();
            prof_note_loop();
            continue;
        }
        /* Waveshare example 06 clocks the codecs at 16 kHz with MCLK 384x.
         * ES7210 I2S stereo is MIC1 on the left slot and MIC2 on the right.
         * The echo reference is not an I2S slot. It is the mono samples
         * just written to the ES8311, placed last so "MR" is mic, reference.
         * MIC3/MIC4 stay off. */
        bool mic_muted = atomic_load(&s_mic_muted);
#if CONFIG_GROKY_AUDIO_DIAG
        static int64_t diag_us;
        static uint64_t sum_sq[4];
        static int peak[4];
        static uint64_t feed_ref_sq;
        static int feed_ref_peak;
        static uint32_t diag_n;
        static uint32_t raw_words[8];
#endif
        for (int i = 0; i < chunk; i++) {
#if CONFIG_GROKY_MIC_SLOT_SCAN && CONFIG_GROKY_AUDIO_DIAG
            if (i == 0) {
                const uint32_t *words = (const uint32_t *)pcm_in;
                for (int w = 0; w < 8; w++) {
                    raw_words[w] = words[w];
                }
            }
            if (!mic_muted) {
                for (int slot = 0; slot < rx_slots; slot++) {
                    int sample = pcm_in[i * rx_slots + slot];
                    int mag = sample < 0 ? -sample : sample;
                    if (mag > peak[slot]) {
                        peak[slot] = mag;
                    }
                    sum_sq[slot] += (uint64_t)sample * (uint64_t)sample;
                }
            }
#endif
            for (int ch = 0; ch < channels; ch++) {
                int16_t sample = 0;
                if (!mic_muted && ch == 0) {
#if CONFIG_GROKY_MIC_SLOT_SCAN
                    int slot = CONFIG_GROKY_AFE_MIC_SLOT_A;
                    if (slot < 0 || slot >= rx_slots) {
                        slot = 0;
                    }
                    sample = pcm_in[i * rx_slots + slot];
#else
                    sample = slot_upper16(pcm_in[i * rx_slots]);
#endif
                } else if (!mic_muted && channels > 2 && ch == 1) {
#if CONFIG_GROKY_MIC_SLOT_SCAN
                    int slot = CONFIG_GROKY_AFE_MIC_SLOT_B;
                    if (slot < 0 || slot >= rx_slots) {
                        slot = 2;
                    }
                    sample = pcm_in[i * rx_slots + slot];
#else
                    sample = slot_upper16(pcm_in[i * rx_slots + 1]);
#endif
                } else if (ch == channels - 1) {
#if CONFIG_GROKY_MIC_SLOT_SCAN
                    if (ref_slot >= 0) {
                        sample = pcm_in[i * rx_slots + ref_slot];
                    } else {
                        sample = mono[i];
                    }
#else
                    sample = mono[i];
#endif
                }
                feed[i * channels + ch] = sample;
#if CONFIG_GROKY_AUDIO_DIAG
                if (ch == channels - 1) {
                    int mag = sample < 0 ? -sample : sample;
                    feed_ref_sq += (uint64_t)mag * (uint64_t)mag;
                    if (mag > feed_ref_peak) {
                        feed_ref_peak = mag;
                    }
                }
#endif
#if CONFIG_GROKY_AUDIO_DIAG && !CONFIG_GROKY_MIC_SLOT_SCAN
                if (ch < 3) {
                    int mag = sample < 0 ? -sample : sample;
                    if (mag > peak[ch]) {
                        peak[ch] = mag;
                    }
                    sum_sq[ch] += (uint64_t)mag * (uint64_t)mag;
                }
#endif
            }
        }
        s_prof_q[1] = esp_timer_get_time();
#if CONFIG_GROKY_AUDIO_DIAG
        diag_n += (uint32_t)chunk;
        int64_t now = esp_timer_get_time();
        if (diag_us == 0) {
            diag_us = now;
        }
        if (now - diag_us >= 1000000 && diag_n > 0) {
            audio_diag_snap_t snap;
            for (int ch = 0; ch < 4; ch++) {
                snap.sum_sq[ch] = sum_sq[ch];
                snap.peak[ch] = peak[ch];
            }
            for (int w = 0; w < 8; w++) {
                snap.words[w] = raw_words[w];
            }
            snap.n = diag_n;
            snap.feed_ref_sq = feed_ref_sq;
            snap.feed_ref_peak = feed_ref_peak;
            snap.mic_muted = mic_muted;
            snap.spk_muted = atomic_load(&s_muted);
            diag_publish(&snap);
            sum_sq[0] = sum_sq[1] = sum_sq[2] = sum_sq[3] = 0;
            peak[0] = peak[1] = peak[2] = peak[3] = 0;
            feed_ref_sq = 0;
            feed_ref_peak = 0;
            diag_n = 0;
            diag_us = now;
        }
#endif
        s_prof_q[2] = esp_timer_get_time();
        s_afe->feed(s_afe_data, feed);
        s_prof_q[3] = esp_timer_get_time();
        s_prof_post_seq1 = cpu_watch_seq();
        note_audio_loop(loop_us);
        prof_note_loop();
    }
}

void audio_pipeline_log_prof(void)
{
    audio_prof_t p;
    if (s_lock == NULL || xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) {
        return;
    }
    p = s_prof;
    xSemaphoreGive(s_lock);
    static const char *const face[] = {"idle", "listening", "thinking", "speaking", "error"};
    const char *fs = p.worst_face < 5 ? face[p.worst_face] : "?";
    ESP_LOGI(TAG,
             "loop split loops %u worst_us %u gap %u pre %u write %u mid %u mic %u post %u "
             "face %s arc %u ringing %u flash_reads %u flash_writes %u flash_us %u "
             "max gap %u pre %u write %u mid %u mic %u post %u flash_reads_total %u "
             "post split pack %u diag %u afe %u rest %u samples %u other %u other_id %04lx "
             "max pack %u diag %u afe %u rest %u other_loops %u audio_id %04lx",
             (unsigned)p.loops, (unsigned)p.worst_total_us, (unsigned)p.worst_part_us[AUDIO_PROF_GAP],
             (unsigned)p.worst_part_us[AUDIO_PROF_PRE], (unsigned)p.worst_part_us[AUDIO_PROF_WRITE],
             (unsigned)p.worst_part_us[AUDIO_PROF_MID], (unsigned)p.worst_part_us[AUDIO_PROF_MIC],
             (unsigned)p.worst_part_us[AUDIO_PROF_POST], fs, (unsigned)(p.worst_timers & 1u),
             (unsigned)((p.worst_timers >> 1) & 1u), (unsigned)p.worst_flash_reads,
             (unsigned)p.worst_flash_writes, (unsigned)p.worst_flash_us,
             (unsigned)p.part_max_us[AUDIO_PROF_GAP], (unsigned)p.part_max_us[AUDIO_PROF_PRE],
             (unsigned)p.part_max_us[AUDIO_PROF_WRITE], (unsigned)p.part_max_us[AUDIO_PROF_MID],
             (unsigned)p.part_max_us[AUDIO_PROF_MIC], (unsigned)p.part_max_us[AUDIO_PROF_POST],
             (unsigned)p.flash_reads_total, (unsigned)p.worst_post.sub_us[AUDIO_PROF_PACK],
             (unsigned)p.worst_post.sub_us[AUDIO_PROF_DIAG], (unsigned)p.worst_post.sub_us[AUDIO_PROF_AFE],
             (unsigned)p.worst_post.sub_us[AUDIO_PROF_REST], (unsigned)p.worst_post.post_samples,
             (unsigned)p.worst_post.post_other, (unsigned long)(p.worst_post.post_other_id & 0xffffu),
             (unsigned)p.sub_max_us[AUDIO_PROF_PACK], (unsigned)p.sub_max_us[AUDIO_PROF_DIAG],
             (unsigned)p.sub_max_us[AUDIO_PROF_AFE], (unsigned)p.sub_max_us[AUDIO_PROF_REST],
             (unsigned)p.post_other_loops, (unsigned long)(s_audio_task_id & 0xffffu));
}

void audio_pipeline_prepare_restart(void)
{
    atomic_store(&s_ota_hold, true);
    audio_pipeline_set_muted(true);
    audio_pipeline_set_mic_muted(true);
    audio_pipeline_playback_flush();
    audio_pipeline_ota_park(1);
    vTaskDelay(pdMS_TO_TICKS(20));
    audio_pipeline_set_amp(0);
    codec_i2s_stop();
    if (bsp_i2c_init() == ESP_OK) {
        (void)codec_soft_reset();
    }
}

void audio_pipeline_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_play = heap_caps_malloc(PLAY_RING_SAMPLES * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_lock == NULL || s_play == NULL) {
        ESP_LOGE(TAG, "playback ring alloc failed");
        return;
    }
    memset(s_play, 0, PLAY_RING_SAMPLES * sizeof(int16_t));
    play_ring_init(&s_ring, s_play, PLAY_RING_SAMPLES);
    ESP_LOGI(TAG, "playback ring %u samples (%u ms) in PSRAM", (unsigned)PLAY_RING_SAMPLES,
             (unsigned)(PLAY_RING_SAMPLES * 1000u / PLAY_RATE_HZ));
#if CONFIG_GROKY_AUDIO_DIAG
    if (xTaskCreatePinnedToCoreWithCaps(audio_diag_task, "audio_diag", 4096, NULL, 1, &s_diag_task, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        s_diag_task = NULL;
        ESP_LOGW(TAG, "audio diag task create failed");
    }
#endif
    if (xTaskCreatePinnedToCore(audio_task, "audio", 12288, NULL, 7, NULL, 0) != pdPASS) {
        ESP_LOGE(TAG, "task create failed");
    }
}

/* wake-duplex-barge */
bool audio_pipeline_playback_audible(void)
{
    return play_ring_audible(&s_ring, s_voice_gate) != 0;
}

/* barge-stop */
void audio_pipeline_set_hush(bool hush)
{
    if (s_lock == NULL || xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) {
        /* hush_step mutes on its next frame instead. */
        atomic_store(&s_hush, hush);
        return;
    }
    atomic_store(&s_hush, hush);
    if (hush && !s_hush_state.on) {
        /* Silent now, at the DAC, not after the ~90 ms already queued in
         * the TX DMA. */
        s_hush_state.on = true;
        s_hush_state.quiet = 0;
        s_hush_ref_clear = true;
        if (atomic_load(&s_codec_ready) && s_spk != NULL) {
            esp_codec_dev_set_out_mute(s_spk, true);
        }
    }
    xSemaphoreGive(s_lock);
}

int audio_pipeline_played_ms(void)
{
    int dma = AEC_TX_DMA_DESC * AEC_TX_DMA_FRAMES;
    int taken = (int)atomic_load(&s_played);
    if (taken <= dma) {
        return 0;
    }
    return (int)((int64_t)(taken - dma) * 1000 / GROKY_SAMPLE_RATE_HZ);
}

int audio_pipeline_ref_rms(void)
{
    return atomic_load(&s_ref_rms);
}

bool audio_pipeline_playback_busy(void)
{
    return s_voice_gate;
}

int audio_pipeline_playback_drain_ms(void)
{
    if (!s_voice_gate || !s_ring.release) {
        return -1;
    }
    return (int)((size_t)s_ring.count * 1000u / GROKY_SAMPLE_RATE_HZ) +
           AEC_TX_DMA_DESC * AEC_TX_DMA_FRAMES * 1000 / GROKY_SAMPLE_RATE_HZ;
}
