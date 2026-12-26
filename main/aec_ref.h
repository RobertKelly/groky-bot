#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* AEC reference alignment. Pure C so the host tests compile it.
 *
 * The AFE reference is the mono frame just written to the ES8311 (the
 * reference slot is -1). That write lands at the back of the I2S TX DMA
 * queue, AEC_TX_DMA_DESC x AEC_TX_DMA_FRAMES samples (90 ms at 16 kHz),
 * while the mic frame read in the same loop is already captured. So the
 * echo reached the AFE about 90-105 ms after its reference, past what the
 * low-cost AEC filter spans (filter_length 4), leaving only about 10% echo
 * reduction. Delaying the reference by the TX queue less
 * AEC_REF_MARGIN_MS puts the echo a little after its reference, inside
 * the filter, and never before it (the AEC cannot cancel what it has not
 * seen yet). */

/* Pinned on the TX channel in audio_pipeline.c, so the delay tracks them.
 * These are ESP-IDF's I2S_CHANNEL_DEFAULT_CONFIG values. */
#define AEC_TX_DMA_DESC 8
#define AEC_TX_DMA_FRAMES 240
#define AEC_REF_MARGIN_MS 24
/* Longest delay the line supports (the buffer is sized for it). */
#define AEC_REF_MAX_MS 150

typedef struct {
    int16_t *buf;
    size_t delay;
    size_t pos;
} aec_ref_t;

/* TX queue in ms less the margin, clamped to [0, AEC_REF_MAX_MS]. */
int aec_ref_delay_ms(int desc_num, int frame_num, int rate_hz, int margin_ms);
/* buf holds at least delay samples. Returns false (and passes audio
 * through) when it cannot hold them. */
bool aec_ref_init(aec_ref_t *d, int16_t *buf, size_t cap, size_t delay);
/* In place: each sample comes out delay samples later. */
void aec_ref_run(aec_ref_t *d, int16_t *pcm, size_t n);
/* barge-stop: the speaker was muted at the DAC. What the line still holds
 * will never play, so the reference goes silent with the speaker. */
void aec_ref_clear(aec_ref_t *d);
int aec_ref_hw_slot(int ref_slot, int rx_slots);
